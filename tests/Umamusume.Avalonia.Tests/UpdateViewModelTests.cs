using Umamusume.AppCore.Models;
using Umamusume.AppCore.Services;
using Umamusume.Avalonia.Services;
using Umamusume.Avalonia.ViewModels;
using Umamusume.UpdateCore;
using Umamusume.UpdateCore.Tests;
using Xunit;

namespace Umamusume.Avalonia.Tests;

public sealed class UpdateViewModelTests : IDisposable
{
    private sealed class Installer(Func<Task> install) : IUpdateInstaller
    {
        public Task InstallAsync(StagedUpdate staged, IProgress<UpdateProgress> progress, CancellationToken cancellationToken) => install();
    }

    private readonly TemporaryDirectory _directory = new();
    private readonly FakeGitHub _github = new();
    private readonly MemorySettings _settings = new(new ConnectionSettings { Language = "en-US", StartupUpdateCheck = true });
    private readonly LogService _log = new();
    private readonly FakeAutomationService _automation = new();
    private readonly string _app;

    public UpdateViewModelTests() => _app = UpdateCacheTests.CreateBundle(_directory.Combine("UmamusumeAss.app"), "0.3.1");

    public void Dispose() => _directory.Dispose();

    private UpdatePackageStore Store => _github.CreateStore(_directory.Combine("updates"));

    private UpdateViewModel Create(string language = "en-US", Func<Task>? install = null)
    {
        var store = Store;
        var session = new UpdateSession("0.3.1", UpdatePlatform.MacOS, new UpdateChecker(_github.CreateClient()), store,
            new Installer(install ?? (() => Task.CompletedTask)));
        return new UpdateViewModel(_settings, _log, new LocalizationService { CurrentLanguage = language }, _automation,
            new UpdateServices(session, new UpdateCache(store, _directory.Root, "0.3.1", _app), store, _app));
    }

    [Fact]
    public async Task StartupAnnouncesANewVersionAndTheUserDownloadsIt()
    {
        _github.AddRelease("0.3.2");
        var vm = Create();
        await vm.StartAsync();
        Assert.Contains("Version 0.3.2 is available", vm.StatusText, StringComparison.Ordinal);
        Assert.StartsWith("0.3.1 → 0.3.2 · ", vm.OfferTitle, StringComparison.Ordinal);
        Assert.Equal("Notes for 0.3.2", vm.ReleaseNotes);
        Assert.True(vm is { NeedsAttention: true, CanDownload: true, CanSkip: true, CanInstall: false, HasMessage: false });
        Assert.Empty(_github.DownloadRequests);

        await vm.DownloadCommand.ExecuteAsync(null);
        Assert.True(vm is { NeedsAttention: true, CanDownload: false, CanInstall: true, HasOffer: false, CanClearCache: true });

        await vm.ClearCacheCommand.ExecuteAsync(null);
        Assert.StartsWith("Removed ", vm.CacheText, StringComparison.Ordinal);
        Assert.True(vm is { CanDownload: true, CanInstall: false, CanClearCache: false });
    }

    [Fact]
    public async Task StartupRespectsTheSwitchAndSkippedVersions()
    {
        _github.AddRelease("0.3.2");
        var vm = Create();
        vm.CheckAtStartup = false;
        Assert.False(_settings.Value.StartupUpdateCheck);
        await vm.StartAsync();
        Assert.Empty(_github.ApiRequests);

        await vm.CheckCommand.ExecuteAsync(null);
        vm.SkipCommand.Execute(null);
        Assert.Equal("0.3.2", _settings.Value.SkippedProgramVersion);
        Assert.False(vm.NeedsAttention);

        vm.CheckAtStartup = true;
        await vm.StartAsync();
        Assert.False(vm.NeedsAttention);
        await vm.CheckCommand.ExecuteAsync(null);
        Assert.True(vm.NeedsAttention);
    }

    [Fact]
    public async Task FailuresAreExplainedWithoutLosingTheDownload()
    {
        _github.AddRelease("0.3.2");
        var vm = Create(install: () => throw new UpdateException(UpdateError.InstallLocation, "read-only"));
        _github.Overrides.Enqueue(_ => throw new HttpRequestException("offline"));
        await vm.CheckCommand.ExecuteAsync(null);
        Assert.Contains("GitHub could not be reached", vm.MessageText, StringComparison.Ordinal);

        await vm.CheckCommand.ExecuteAsync(null);
        Assert.False(vm.HasMessage);
        await vm.DownloadCommand.ExecuteAsync(null);
        await vm.InstallCommand.ExecuteAsync(null);
        Assert.Contains("Applications folder", vm.MessageText, StringComparison.Ordinal);
        Assert.True(vm.CanInstall);
    }

    [Fact]
    public async Task RolledBackUpdateIsReportedOnce()
    {
        var staged = await Store.StageAsync(_github.AddRelease("0.3.2"));
        UpdateCacheTests.WriteJournal(staged, _app, "rolled-back", "did not start");
        var vm = Create("zh-CN");
        await vm.StartAsync();
        Assert.Equal("上次更新到 0.3.2 没有成功，已恢复当前版本。did not start", vm.MessageText);
        Assert.True(vm.CanInstall);

        var restarted = Create("zh-CN");
        await restarted.StartAsync();
        Assert.False(restarted.HasMessage);
    }

    [Fact]
    public void EveryStateHasTextInBothLanguages()
    {
        foreach (string language in new[] { "zh-CN", "en-US" })
        {
            var vm = Create(language);
            Assert.NotEmpty(vm.StatusText);
            Assert.NotEmpty(vm.CacheText);
            Assert.Equal(language == "zh-CN", vm.StatusText.Any(character => character >= 0x4e00));
        }
    }

    [Fact]
    public void ReleaseNotesLoseTheirMarkup() => Assert.Equal("New\n- bold and code, see changes",
        UpdateTexts.ToPlainText("## New\r\n- **bold** and `code`, see [changes](https://example.com)\r\n"));
}
