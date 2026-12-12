using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using Umamusume.AppCore.Models;
using Umamusume.AppCore.Platform;
using Umamusume.AppCore.Services;
using Umamusume.Avalonia.Services;
using Umamusume.UpdateCore;

namespace Umamusume.Avalonia.ViewModels;

/// <summary>Presents <see cref="UpdateSession"/> in the settings page. Holds no update state of its own.</summary>
public sealed partial class UpdateViewModel : ViewModelBase
{
    private readonly ISettingsService _settings;
    private readonly ILogService _log;
    private readonly IUmaAutomationService _automation;
    private readonly UpdateServices _services;
    private readonly UpdateSession _session;
    private readonly UpdateTexts _texts;
    private UpdateException? _loggedError;
    private long? _cacheSize;
    private long? _freedSize;
    private MacUpdateOutcome? _outcome;

    [ObservableProperty] private bool _checkAtStartup;

    public UpdateViewModel(ISettingsService settings, ILogService log, ILocalizationService localization, IUmaAutomationService automation,
        string? userDataRoot = null)
        : this(settings, log, localization, automation, UpdateServices.Create(automation, userDataRoot ?? PlatformPaths.GetDefaultUserDataDirectory())) { }

    internal UpdateViewModel(ISettingsService settings, ILogService log, ILocalizationService localization, IUmaAutomationService automation,
        UpdateServices services)
    {
        (_settings, _log, _automation, _services, _session) = (settings, log, automation, services, services.Session);
        _texts = new UpdateTexts(() => UiText.IsEnglish(localization));
        _checkAtStartup = settings.Load().StartupUpdateCheck;
        _session.Changed += OnSessionChanged;
    }

    public bool IsBusy => _session.IsBusy;
    public bool CanCheck => !IsBusy;
    public bool CanDownload => _session.CanDownload;
    public bool CanInstall => _session.Phase == UpdatePhase.Ready;
    public bool CanCancel => _session.CanCancel;
    public bool CanClearCache => !IsBusy && _cacheSize > 0;
    /// <summary>Shows the new version's details; a finished download has nothing left to decide except restarting.</summary>
    public bool HasOffer => _session.Available is not null && _session.Phase is UpdatePhase.Available or UpdatePhase.Downloading;
    public bool CanSkip => HasOffer && !IsBusy;
    /// <summary>Marks the settings entry in the navigation.</summary>
    public bool NeedsAttention => _session.Phase is UpdatePhase.Available or UpdatePhase.Ready;

    public string StatusText => _texts.Status(_session);
    public string OfferTitle => UpdateTexts.OfferTitle(_session);
    /// <summary>Null when there is nothing to add, so the row does not keep room for it.</summary>
    public string? OfferHint => _texts.OfferHint(_session) is { Length: > 0 } hint ? hint : null;
    public string ReleaseNotes => _session.Available is { } release ? UpdateTexts.ToPlainText(release.Notes) : string.Empty;
    public bool HasReleaseNotes => HasOffer && ReleaseNotes.Length > 0;

    public bool IsProgressIndeterminate => _session.Progress?.Percentage is null;
    public double ProgressValue => _session.Progress?.Percentage ?? 0;
    public string ProgressText => _texts.Progress(_session.Progress);

    public string MessageText => _session.Error is { } error ? _texts.Describe(error, _session.CanDownload)
        : _outcome is { Succeeded: false } failed
            ? Text($"上次更新到 {failed.Version} 没有成功，已恢复当前版本。{failed.Error}", $"The last update to {failed.Version} failed and this version was restored. {failed.Error}")
            : string.Empty;
    public bool HasMessage => MessageText.Length > 0;

    public string CacheText => (_freedSize, _cacheSize) switch
    {
        ({ } freed, _) => Text($"已清理 {UpdateTexts.FormatSize(freed)}。", $"Removed {UpdateTexts.FormatSize(freed)}."),
        (_, null) => Text("正在计算…", "Calculating…"),
        (_, 0) => Text("没有可清理的内容。", "Nothing to remove."),
        (_, { } size) => Text($"{UpdateTexts.FormatSize(size)}：已下载的更新和旧资源副本，清理不影响当前版本和设置。",
            $"{UpdateTexts.FormatSize(size)} of downloaded updates and old resource copies. Removing them does not affect this version or your settings."),
    };

    /// <summary>Picks up earlier downloads, removes obsolete files and looks for a new version if the user wants that.</summary>
    public async Task StartAsync()
    {
        // Right after an update the install helper is still finishing its work.
        for (int seconds = 0; seconds < 120 && _services.AppPath is { } appPath && MacAppBundle.IsHelperRunning(appPath); seconds++)
            await Task.Delay(TimeSpan.FromSeconds(1));
        ReportOutcome();
        await _session.RestoreAsync();
        await CleanAsync(CacheScope.Obsolete);
        if (CheckAtStartup && await _session.CheckAsync(_settings.Load().SkippedProgramVersion) && _session.Phase == UpdatePhase.Available)
            _log.Log(StatusText, LogEntryKind.System);
        await MeasureCacheAsync();
    }

    public void RefreshTexts() => OnPropertyChanged(string.Empty);

    /// <summary>Cancels whatever can be canceled; used when the window closes.</summary>
    [RelayCommand] private void Cancel() => _session.Cancel();

    /// <summary>A check by hand also shows a version that was skipped before.</summary>
    [RelayCommand] private async Task CheckAsync() => await _session.CheckAsync();

    [RelayCommand]
    private async Task DownloadAsync()
    {
        await _session.DownloadAsync();
        await MeasureCacheAsync();
    }

    [RelayCommand] private async Task InstallAsync() => await _session.InstallAsync();

    [RelayCommand]
    private void Skip()
    {
        if (_session.Skip() is { } version) Save(settings => settings.SkippedProgramVersion = version);
    }

    [RelayCommand]
    private void OpenReleasePage()
    {
        try { DesktopActions.Open(_session.Available?.PageUrl ?? GitHubReleaseClient.ReleasesPageUrl); }
        catch (Exception exception) { _log.Log(exception.Message, LogEntryKind.Warning); }
    }

    [RelayCommand]
    private async Task ClearCacheAsync()
    {
        if (await CleanAsync(CacheScope.Everything) is not { } freed) return;
        await MeasureCacheAsync();
        _freedSize = freed;
        RefreshTexts();
    }

    private async Task<long?> CleanAsync(CacheScope scope)
    {
        long? freed = null;
        // Resource copies must not change while the native core uses them.
        await _session.CleanCacheAsync(async cancellationToken => freed = await _automation.RunMaintenanceWhenIdleAsync(
            token => _services.Cache.CleanAsync(scope, _automation.ActiveResourceWorkspace, token), cancellationToken));
        if (freed > 0) _log.Log(Text($"已清理更新缓存 {UpdateTexts.FormatSize(freed.Value)}", $"Removed {UpdateTexts.FormatSize(freed.Value)} of update cache"), LogEntryKind.System);
        return freed;
    }

    private async Task MeasureCacheAsync()
    {
        _cacheSize = await _services.Cache.MeasureAsync(_automation.ActiveResourceWorkspace);
        _freedSize = null;
        RefreshTexts();
    }

    private void ReportOutcome()
    {
        if (_services.AppPath is not { } appPath) return;
        _outcome = MacUpdateJournal.FindOutcome(_services.Store, appPath, _session.CurrentVersion);
        if (_outcome is null) return;
        _log.Log(_outcome.Succeeded ? Text($"已更新到 {_outcome.Version}", $"Updated to version {_outcome.Version}") : MessageText,
            _outcome.Succeeded ? LogEntryKind.System : LogEntryKind.Warning);
        try { _outcome.Journal.Delete(); }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException) { _log.Log(exception.Message, LogEntryKind.Warning); }
    }

    private void OnSessionChanged()
    {
        if (_session.IsBusy) _freedSize = null;
        if (_session.Phase is UpdatePhase.Downloading or UpdatePhase.Installing) _outcome = null;
        if (_session.Error is { } error && error != _loggedError) _log.Log($"{_texts.Describe(error, _session.CanDownload)} [{error.Kind}] {error.Message}", LogEntryKind.Warning);
        _loggedError = _session.Error;
        RefreshTexts();
    }

    partial void OnCheckAtStartupChanged(bool value) => Save(settings => settings.StartupUpdateCheck = value);

    private void Save(Action<ConnectionSettings> change)
    {
        try
        {
            var settings = _settings.Load();
            change(settings);
            _settings.Save(settings);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            _log.Log(Text($"设置保存失败：{exception.Message}", $"The setting could not be saved: {exception.Message}"), LogEntryKind.Error);
        }
    }

    private string Text(string chinese, string english) => _texts.Pick(chinese, english);
}
