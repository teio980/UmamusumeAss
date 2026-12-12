using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Input;
using Umamusume.UpdateCore;
using UmamusumeWpfGui.Helper;
using UmamusumeWpfGui.Models;
using UmamusumeWpfGui.Services;
using UmamusumeWpfGui.Services.Update;

namespace UmamusumeWpfGui.ViewModels;

/// <summary>Presents <see cref="UpdateSession"/> in the settings page. Holds no update state of its own.</summary>
public sealed class UpdateViewModel : INotifyPropertyChanged
{
    private readonly ISettingsService _settings;
    private readonly UpdateSession _session;
    private readonly UpdateCache _cache;
    private readonly UpdateTexts _texts;
    private readonly RelayCommand[] _commands;
    private UpdateException? _loggedError;
    private long? _cacheSize;
    private long? _freedSize;

    public UpdateViewModel(ISettingsService settings, ILocalizationService localization, UpdateServices services)
    {
        ArgumentNullException.ThrowIfNull(localization);
        ArgumentNullException.ThrowIfNull(services);
        _settings = settings;
        (_session, _cache) = services;
        _texts = new UpdateTexts(() => localization.CurrentCulture.StartsWith("en", StringComparison.OrdinalIgnoreCase));
        _commands =
        [
            // A check by hand also shows a version that was skipped before.
            new(_ => _ = _session.CheckAsync(), _ => !_session.IsBusy),
            new(_ => _ = DownloadAsync(), _ => _session.CanDownload),
            new(_ => _ = _session.InstallAsync(), _ => _session.Phase == UpdatePhase.Ready),
            new(_ => _session.Cancel(), _ => _session.CanCancel),
            new(_ => Skip(), _ => _session.Phase == UpdatePhase.Available),
            new(_ => _ = ClearCacheAsync(), _ => !_session.IsBusy && _cacheSize > 0),
        ];
        OpenReleasePageCommand = new RelayCommand(_ => OpenReleasePage(), _ => true);
        _session.Changed += OnSessionChanged;
        localization.LanguageChanged += (_, _) => Refresh();
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    public ICommand CheckForUpdatesCommand => _commands[0];
    public ICommand DownloadUpdateCommand => _commands[1];
    public ICommand InstallUpdateCommand => _commands[2];
    public ICommand CancelUpdateCommand => _commands[3];
    public ICommand SkipUpdateCommand => _commands[4];
    public ICommand ClearUpdateCacheCommand => _commands[5];
    public ICommand OpenReleasePageCommand { get; }

    public bool IsBusy => _session.IsBusy;
    public bool HasOffer => _session.Phase is UpdatePhase.Available or UpdatePhase.Downloading;
    public bool CanInstall => _session.Phase == UpdatePhase.Ready;
    public string UpdateStatus => _texts.Status(_session);
    public string OfferTitle => UpdateTexts.OfferTitle(_session);
    public string OfferHint => _texts.OfferHint(_session);
    public string ReleaseNotes => _session.Available is { } release ? UpdateTexts.ToPlainText(release.Notes) : string.Empty;
    public bool IsProgressIndeterminate => _session.Progress?.Percentage is null;
    public double ProgressValue => _session.Progress?.Percentage ?? 0;
    public string ProgressText => _texts.Progress(_session.Progress);
    public string ErrorText => _session.Error is { } error ? _texts.Describe(error, _session.CanDownload) : string.Empty;
    public bool HasError => _session.Error is not null;

    public string CacheText => (_freedSize, _cacheSize) switch
    {
        ({ } freed, _) => _texts.Pick($"已清理 {UpdateTexts.FormatSize(freed)}。", $"Removed {UpdateTexts.FormatSize(freed)}."),
        (_, null) => _texts.Pick("正在计算更新缓存…", "Calculating the update cache…"),
        (_, 0) => _texts.Pick("没有更新缓存。", "There is no update cache."),
        (_, { } size) => _texts.Pick($"更新缓存 {UpdateTexts.FormatSize(size)}，清理不影响当前版本和设置。",
            $"{UpdateTexts.FormatSize(size)} of update cache. Removing it does not affect this version or your settings."),
    };

    /// <summary>Picks up earlier downloads, removes obsolete files, and offers a new version if the user wants that.</summary>
    public async Task StartAsync()
    {
        await _session.RestoreAsync();
        await _session.CleanCacheAsync(token => _cache.CleanAsync(everything: false, token));
        await MeasureCacheAsync();

        var settings = _settings.Load();
        if (settings.StartupUpdateCheck) await _session.CheckAsync(settings.SkippedProgramVersion);
        if (!settings.StartupUpdateCheck || !_session.CanInstall) return;

        if (_session.CanDownload)
        {
            if (!Ask(_texts.Pick($"发现新版本 {_session.Available!.Version}，现在下载吗？", $"Version {_session.Available!.Version} is available. Download it now?"))) return;
            await DownloadAsync();
            if (HasError) ShowError();
        }
        if (_session.Phase == UpdatePhase.Ready
            && Ask(_texts.Pick($"新版本 {_session.Staged!.Version} 已下载。现在重启并安装吗？当前任务会先完成。",
                $"Version {_session.Staged!.Version} is downloaded. Restart and install it now? Running work is finished first."))
            && !await _session.InstallAsync() && HasError) ShowError();
    }

    /// <summary>Cancels whatever can be canceled; used when the application closes.</summary>
    public void Cancel() => _session.Cancel();

    private async Task DownloadAsync()
    {
        await _session.DownloadAsync();
        await MeasureCacheAsync();
    }

    private void Skip()
    {
        if (_session.Skip() is not { } version) return;
        var settings = _settings.Load();
        settings.SkippedProgramVersion = version;
        _settings.Save(settings);
    }

    private async Task ClearCacheAsync()
    {
        long freed = 0;
        if (!await _session.CleanCacheAsync(async token => freed = await _cache.CleanAsync(everything: true, token))) return;
        await MeasureCacheAsync();
        _freedSize = freed;
        Refresh();
    }

    private async Task MeasureCacheAsync()
    {
        _cacheSize = await _cache.MeasureAsync();
        _freedSize = null;
        Refresh();
    }

    private void OpenReleasePage()
    {
        string url = _session.Available?.PageUrl ?? GitHubReleaseClient.ReleasesPageUrl;
        try { Process.Start(new ProcessStartInfo(url) { UseShellExecute = true })?.Dispose(); }
        catch (Exception exception) when (exception is Win32Exception or IOException) { Debug.WriteLine($"Could not open {url}: {exception.Message}"); }
    }

    private void OnSessionChanged()
    {
        if (_session.IsBusy) _freedSize = null;
        if (_session.Error is { } error && error != _loggedError) Debug.WriteLine($"Update failed [{error.Kind}]: {error}");
        _loggedError = _session.Error;
        Refresh();
    }

    private void Refresh()
    {
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(string.Empty));
        foreach (var command in _commands) command.RaiseCanExecuteChanged();
    }

    private static bool Ask(string message) => MessageBox.Show(Application.Current?.MainWindow!, message, "UmamusumeAss",
        MessageBoxButton.YesNo, MessageBoxImage.Information) == MessageBoxResult.Yes;

    private void ShowError() => MessageBox.Show(Application.Current?.MainWindow!, ErrorText, "UmamusumeAss", MessageBoxButton.OK, MessageBoxImage.Error);
}
