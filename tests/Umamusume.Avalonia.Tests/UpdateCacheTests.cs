using System.Text.Json;
using Umamusume.AppCore.Platform;
using Umamusume.Avalonia.Services;
using Umamusume.UpdateCore;
using Umamusume.UpdateCore.Tests;
using Xunit;

namespace Umamusume.Avalonia.Tests;

public sealed class UpdateCacheTests : IDisposable
{
    private readonly TemporaryDirectory _directory = new();
    private readonly FakeGitHub _github = new();
    private readonly string _data;
    private readonly string _app;

    public UpdateCacheTests()
    {
        _data = Directory.CreateDirectory(_directory.Combine("data")).FullName;
        _app = CreateBundle(_directory.Combine("Applications", "UmamusumeAss.app"), "0.3.1");
    }

    public void Dispose() => _directory.Dispose();

    private UpdatePackageStore Store => _github.CreateStore(Path.Combine(_data, "updates"));
    private UpdateCache Cache => new(Store, _data, "0.3.1", _app);

    internal static string CreateBundle(string path, string version)
    {
        Directory.CreateDirectory(Path.Combine(path, "Contents"));
        File.WriteAllText(Path.Combine(path, "Contents", "Info.plist"),
            $"<plist><dict><key>CFBundleShortVersionString</key><string>{version}</string></dict></plist>");
        return path;
    }

    private string Write(string relative, int size = 1000)
    {
        string path = Path.Combine(_data, relative);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllBytes(path, new byte[size]);
        return path;
    }

    internal static void WriteJournal(StagedUpdate staged, string appPath, string stage, string? error = null)
    {
        string nonce = new('A', 64);
        File.WriteAllText(Path.Combine(staged.OperationRoot, "journal.json"), JsonSerializer.Serialize(new
        {
            staged.OperationId, Nonce = nonce, Stage = stage, AppPath = appPath,
            CandidatePath = Path.Combine(appPath + ".update-new", "UmamusumeAss.app"),
            BackupPath = appPath + ".previous", TargetVersion = staged.Version, OldVersion = "0.3.1", ParentPid = 1,
        }));
        File.WriteAllText(Path.Combine(staged.OperationRoot, "result.json"),
            JsonSerializer.Serialize(new { staged.OperationId, Nonce = nonce, Healthy = error is null, Error = error }));
    }

    [Fact]
    public async Task ObsoleteFilesGoButUsefulDownloadsAndUserFilesStay()
    {
        var staged = await Store.StageAsync(_github.AddRelease("0.3.2"));
        string[] garbage =
        [
            Write("resources/active.json"), Write("resources/revisions/2026.10.20.1/payload/a.txt"),
            Write("updates/staged-program.json"), Write("updates/UmamusumeAss-v0.2.0-osx-arm64.app.zip.part"),
            Write("updates/release-cache/github-releases.json"), Write("update-checks/cache.json"),
            Write($"updates/{Guid.NewGuid():N}/leftover.part"),
        ];
        string[] kept =
        [
            Write("updates/release-cache/releases.json"), Write("updates/notes.txt"), Write("resource-overrides/mine.json"),
            Write("connection_settings.json"), Write("checkpoints/run.json"), staged.InventoryPath,
        ];

        Assert.Equal(7000, await Cache.CleanAsync(CacheScope.Obsolete, null));

        Assert.All(garbage, path => Assert.False(File.Exists(path), path));
        Assert.All(kept, path => Assert.True(File.Exists(path), path));
        Assert.Equal(0, await Cache.CleanAsync(CacheScope.Obsolete, null));
    }

    [Fact]
    public async Task EverythingRemovesExactlyWhatWasMeasured()
    {
        await Store.StageAsync(_github.AddRelease("0.3.2"));
        Write("updates/release-cache/releases.json");
        string settings = Write("connection_settings.json");
        long measured = await Cache.MeasureAsync(null);
        Assert.True(measured > 1000);
        Assert.Equal(measured, await Cache.CleanAsync(CacheScope.Everything, null));
        Assert.Equal(0, await Cache.MeasureAsync(null));
        Assert.True(File.Exists(settings));
        Assert.Empty(Store.EnumerateOperations());
    }

    [Fact]
    public async Task OnlyTheUsedResourceViewStays()
    {
        string source = Path.GetDirectoryName(Write("../source/a.txt"))!;
        var first = await ResourceWorkspace.PrepareAsync(source, _data);
        Write("../source/b.txt");
        await Task.Delay(20);
        var second = await ResourceWorkspace.PrepareAsync(source, _data);

        // Whatever the core has loaded wins; otherwise the most recent view is the one the next start needs.
        await Cache.CleanAsync(CacheScope.Obsolete, null);
        Assert.False(Directory.Exists(first.ActiveBaseDirectory));
        Assert.True(Directory.Exists(second.ActiveBaseDirectory));

        File.Delete(Path.Combine(source, "b.txt"));
        await ResourceWorkspace.PrepareAsync(source, _data);
        await Cache.CleanAsync(CacheScope.Everything, second);
        Assert.Equal([second.ActiveBaseDirectory], Directory.GetDirectories(Path.Combine(_data, "runtime", "views")));
    }

    [Theory]
    [InlineData("updates", "00000000000000000000000000000001/file")]
    [InlineData("resources", "revisions/file")]
    [InlineData("runtime", "views/old/file")]
    public async Task NothingIsDeletedThroughALink(string linked, string relative)
    {
        string external = _directory.Combine("external");
        string marker = Path.Combine(external, relative);
        Directory.CreateDirectory(Path.GetDirectoryName(marker)!);
        await File.WriteAllTextAsync(marker, "external");
        Directory.CreateSymbolicLink(Path.Combine(_data, linked), external);
        await Cache.CleanAsync(CacheScope.Everything, null);
        Assert.True(File.Exists(marker));
    }

    [Fact]
    public async Task InterruptedInstallationKeepsWhatRecoveryNeeds()
    {
        var staged = await Store.StageAsync(_github.AddRelease("0.3.2"));
        string candidate = CreateBundle(Path.Combine(_app + ".update-new", "UmamusumeAss.app"), "0.3.1");
        CreateBundle(_app, "0.3.2");
        WriteJournal(staged, _app, "swapped");
        Assert.True(MacUpdateJournal.Read(staged.OperationRoot)!.NeedsRecovery());

        await new UpdateCache(Store, _data, "0.3.2", _app).CleanAsync(CacheScope.Everything, null);
        Assert.True(File.Exists(staged.InventoryPath));
        Assert.True(Directory.Exists(candidate));

        // Once the old version is back in place nothing is left to recover.
        CreateBundle(_app, "0.3.1");
        CreateBundle(candidate, "0.3.2");
        await Cache.CleanAsync(CacheScope.Everything, null);
        Assert.False(Directory.Exists(staged.OperationRoot));
        Assert.False(Directory.Exists(candidate));
    }

    [Fact]
    public async Task UnreadableJournalIsKeptAndARunningHelperBlocksCleaning()
    {
        var staged = await Store.StageAsync(_github.AddRelease("0.3.2"));
        string journal = Path.Combine(staged.OperationRoot, "journal.json");
        await File.WriteAllTextAsync(journal, "{ broken");
        await Cache.CleanAsync(CacheScope.Everything, null);
        Assert.True(Directory.Exists(staged.OperationRoot));

        File.Delete(journal);
        string lockPath = Path.Combine(Path.GetDirectoryName(_app)!, ".umamusume-update.lock");
        using (new FileStream(lockPath, FileMode.Create, FileAccess.ReadWrite, FileShare.None))
            Assert.Equal(0, await Cache.CleanAsync(CacheScope.Everything, null));
        Assert.True(Directory.Exists(staged.OperationRoot));
        Assert.NotEqual(0, await Cache.CleanAsync(CacheScope.Everything, null));
    }

    [Fact]
    public async Task OutcomeOfTheLastInstallationIsFound()
    {
        var staged = await Store.StageAsync(_github.AddRelease("0.3.2"));
        Assert.Null(MacUpdateJournal.FindOutcome(Store, _app, "0.3.1"));

        WriteJournal(staged, _app, "rolled-back", "did not start");
        var failed = MacUpdateJournal.FindOutcome(Store, _app, "0.3.1");
        Assert.Equal(("0.3.2", false, "did not start"), (failed!.Version, failed.Succeeded, failed.Error));

        WriteJournal(staged, _app, "healthy");
        var succeeded = MacUpdateJournal.FindOutcome(Store, _app, "0.3.2");
        Assert.True(succeeded!.Succeeded);
        succeeded.Journal.Delete();
        Assert.Null(MacUpdateJournal.FindOutcome(Store, _app, "0.3.2"));
    }

    [Fact]
    public async Task FormerResourceUpdatesDoNotReplaceBundledResources()
    {
        Write("../bundle/resource/shared.txt", 2);
        Write("resources/revisions/2026.10.20.1/payload/old.txt");
        Write("resource-overrides/custom.txt", 3);
        var workspace = await ResourceWorkspace.PrepareAsync(_directory.Combine("bundle", "resource"), _data);
        Assert.Equal(["custom.txt", "shared.txt"], Directory.GetFiles(workspace.ActiveResourceRoot).Select(Path.GetFileName).Order());
    }
}
