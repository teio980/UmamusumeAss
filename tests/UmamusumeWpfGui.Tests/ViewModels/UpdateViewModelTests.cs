using System.IO;
using System.Net.Http;
using Umamusume.UpdateCore;
using Umamusume.UpdateCore.Tests;
using UmamusumeWpfGui.Models;
using UmamusumeWpfGui.Services;
using UmamusumeWpfGui.Services.Update;
using UmamusumeWpfGui.ViewModels;

namespace UmamusumeWpfGui.Tests.ViewModels;

public sealed class UpdateViewModelTests : IDisposable
{
    private sealed class Settings : ISettingsService
    {
        public ConnectionSettings Value { get; private set; } = new() { StartupUpdateCheck = false };
        public ConnectionSettings Load() => Value;
        public void Save(ConnectionSettings settings) => Value = settings;
    }

    private sealed class Localization : ILocalizationService
    {
        public string CurrentCulture => "en-US";
        public event EventHandler<string>? LanguageChanged { add { } remove { } }
        public void Initialize() { }
        public void SwitchLanguage(string culture) { }
        public string GetString(string key) => key;
    }

    private sealed class Installer : IUpdateInstaller
    {
        public int Calls { get; private set; }
        public Task InstallAsync(StagedUpdate staged, IProgress<UpdateProgress> progress, CancellationToken cancellationToken)
        {
            Calls++;
            return Task.CompletedTask;
        }
    }

    private readonly TemporaryDirectory _directory = new();
    private readonly FakeGitHub _github = new();
    private readonly Settings _settings = new();
    private readonly Installer _installer = new();

    public void Dispose() => _directory.Dispose();

    private (UpdateViewModel ViewModel, UpdateSession Session) Create()
    {
        // The flow is the same for every package layout, so the shared macOS test package is good enough.
        var store = _github.CreateStore(_directory.Combine("updates"));
        var session = new UpdateSession("0.3.1", UpdatePlatform.MacOS, new UpdateChecker(_github.CreateClient()), store, _installer);
        return (new UpdateViewModel(_settings, new Localization(), new UpdateServices(session, new UpdateCache(store, _directory.Root, "0.3.1"))), session);
    }

    private static async Task Execute(UpdateSession session, System.Windows.Input.ICommand command)
    {
        Assert.True(command.CanExecute(null));
        var finished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        bool started = false;
        void OnChanged()
        {
            started |= session.IsBusy;
            if (started && !session.IsBusy) finished.TrySetResult();
        }
        session.Changed += OnChanged;
        command.Execute(null);
        OnChanged();
        await finished.Task.WaitAsync(TimeSpan.FromSeconds(10));
        session.Changed -= OnChanged;
    }

    [Fact]
    public async Task UpdateIsDownloadedOnceAndOfferedForInstallationAfterARestart()
    {
        _github.AddRelease("0.3.2");
        var (vm, session) = Create();
        await vm.StartAsync();
        Assert.Empty(_github.ApiRequests);

        await Execute(session, vm.CheckForUpdatesCommand);
        Assert.Contains("0.3.2 is available", vm.UpdateStatus, StringComparison.Ordinal);
        Assert.False(vm.InstallUpdateCommand.CanExecute(null));
        await Execute(session, vm.DownloadUpdateCommand);
        Assert.False(vm.DownloadUpdateCommand.CanExecute(null));

        (vm, session) = Create();
        await vm.StartAsync();
        Assert.True(vm.CanInstall);
        Assert.Single(_github.DownloadRequests);
        await Execute(session, vm.InstallUpdateCommand);
        Assert.Equal(1, _installer.Calls);

        await Execute(session, vm.ClearUpdateCacheCommand);
        Assert.False(vm.CanInstall);
        Assert.Empty(Directory.GetDirectories(_directory.Combine("updates")));
    }

    [Fact]
    public async Task SkippedVersionIsSavedAndFailuresAreExplained()
    {
        _github.AddRelease("0.3.2");
        var (vm, session) = Create();
        await Execute(session, vm.CheckForUpdatesCommand);
        vm.SkipUpdateCommand.Execute(null);
        Assert.Equal("0.3.2", _settings.Value.SkippedProgramVersion);
        Assert.False(vm.HasOffer);

        _github.Overrides.Enqueue(_ => throw new HttpRequestException("offline"));
        await Execute(session, vm.CheckForUpdatesCommand);
        Assert.True(vm.HasError);
        Assert.Contains("GitHub could not be reached", vm.ErrorText, StringComparison.Ordinal);
    }

    [Fact]
    public async Task StateFileOfFormerUpdatesIsRemovedAtStartup()
    {
        string state = _directory.Combine("update-state.json");
        await File.WriteAllTextAsync(state, "{}");
        await Create().ViewModel.StartAsync();
        Assert.False(File.Exists(state));
    }
}
