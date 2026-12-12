using System.Text.Json;
using Xunit;

namespace Umamusume.UpdateCore.Tests;

public sealed class UpdatePackageStoreTests : IDisposable
{
    private readonly TemporaryDirectory _directory = new();
    private readonly FakeGitHub _github = new();
    private UpdatePackageStore Store => _github.CreateStore(_directory.Root);

    public void Dispose() => _directory.Dispose();

    private string PartPath(UpdateRelease release) =>
        _directory.Combine(UpdatePackageStore.GetOperationId(release), release.Asset.Name + ".part");

    [Fact]
    public async Task StagedUpdateIsReadyWithoutItsPackage()
    {
        var staged = await Store.StageAsync(_github.AddRelease("0.3.5"));

        Assert.Equal("0.3.5", staged.Version);
        Assert.Equal("program 0.3.5", await File.ReadAllTextAsync(Path.Combine(staged.PayloadRoot, "UmamusumeAss.app/Contents/MacOS/app")));
        Assert.False(File.Exists(staged.PackagePath));
        Assert.True(UpdatePackageStore.IsIntact(staged));
        Assert.Equal(staged.OperationId, Store.FindStaged("0.3.4")?.OperationId);
        Assert.Null(Store.FindStaged("0.3.5"));
    }

    [Fact]
    public async Task InventoryKeepsTheNamesInstallHelpersRead()
    {
        var staged = await Store.StageAsync(_github.AddRelease("0.3.5"));
        using var document = JsonDocument.Parse(await File.ReadAllTextAsync(staged.InventoryPath));
        var root = document.RootElement;
        Assert.Equal(2, root.GetProperty("SchemaVersion").GetInt32());
        Assert.Equal("0.3.5", root.GetProperty("Version").GetString());
        var file = root.GetProperty("Files")[0];
        Assert.Equal("UmamusumeAss.app/Contents/MacOS/app", file.GetProperty("Path").GetString());
        Assert.Equal(13, file.GetProperty("Size").GetInt64());
        Assert.Equal(64, file.GetProperty("Sha256").GetString()!.Length);
    }

    [Fact]
    public async Task StagingAgainReusesTheStagedUpdate()
    {
        var release = _github.AddRelease("0.3.5");
        await Store.StageAsync(release);
        await Store.StageAsync(release);
        Assert.Single(_github.DownloadRequests);
    }

    [Fact]
    public async Task DamagedPayloadIsNotOfferedAndIsDownloadedAgain()
    {
        var release = _github.AddRelease("0.3.5");
        var staged = await Store.StageAsync(release);
        string program = Path.Combine(staged.PayloadRoot, "UmamusumeAss.app/Contents/MacOS/app");
        await File.WriteAllTextAsync(program, "program 9.9.9");
        Assert.False(UpdatePackageStore.IsIntact(staged));
        await File.WriteAllTextAsync(program, "short");
        Assert.Null(Store.FindStaged("0.3.4"));

        Assert.True(UpdatePackageStore.IsIntact(await Store.StageAsync(release)));
        Assert.Equal(2, _github.DownloadRequests.Count);
    }

    [Fact]
    public async Task CanceledDownloadContinuesWhereItStopped()
    {
        byte[] package = FakeGitHub.CreatePackage("0.3.5");
        var release = _github.AddRelease("0.3.5", package: package);
        using var cancellation = new CancellationTokenSource();
        _github.Overrides.Enqueue(FakeGitHub.Partial(package, 100, async token =>
        {
            await cancellation.CancelAsync();
            token.ThrowIfCancellationRequested();
            return 0;
        }));

        await Assert.ThrowsAnyAsync<OperationCanceledException>(() => Store.StageAsync(release, cancellationToken: cancellation.Token));
        Assert.Equal(100, new FileInfo(PartPath(release)).Length);
        Assert.DoesNotContain(_directory.Combine(UpdatePackageStore.GetOperationId(release)), Store.FindObsolete("0.3.4"));

        await Store.StageAsync(release);
        Assert.Equal(100, _github.DownloadRequests[1].Headers.Range?.Ranges.Single().From);
    }

    [Fact]
    public async Task DroppedAndStalledConnectionsAreRetried()
    {
        byte[] package = FakeGitHub.CreatePackage("0.3.5");
        var release = _github.AddRelease("0.3.5", package: package);
        _github.Overrides.Enqueue(_ => throw new HttpRequestException("offline"));
        _github.Overrides.Enqueue(FakeGitHub.Partial(package, 50, _ => throw new IOException("reset")));
        var client = new GitHubReleaseClient(new HttpClient(_github)) { StallTimeout = TimeSpan.FromMilliseconds(200) };
        var store = new UpdatePackageStore(client, _directory.Root)
        {
            RetryDelay = attempt =>
            {
                if (_github.DownloadRequests.Count == 2)
                    _github.Overrides.Enqueue(FakeGitHub.Partial(package, 10, async token => { await Task.Delay(Timeout.Infinite, token); return 0; }));
                return TimeSpan.Zero;
            },
        };
        Assert.Equal("0.3.5", (await store.StageAsync(release)).Version);
        Assert.Equal(4, _github.DownloadRequests.Count);
    }

    [Fact]
    public async Task GivesUpWhenNothingArrivesAnymore()
    {
        var release = _github.AddRelease("0.3.5");
        for (int index = 0; index < 10; index++) _github.Overrides.Enqueue(_ => throw new HttpRequestException("offline"));
        var exception = await Assert.ThrowsAsync<UpdateException>(() => Store.StageAsync(release));
        Assert.Equal(UpdateError.Network, exception.Kind);
        Assert.Equal(4, _github.DownloadRequests.Count);
    }

    [Theory]
    [InlineData(40)]
    [InlineData(1_000_000)]
    public async Task LeftoverFromAnotherPackageIsDownloadedOnceMore(int leftoverSize)
    {
        var release = _github.AddRelease("0.3.5");
        Directory.CreateDirectory(Path.GetDirectoryName(PartPath(release))!);
        await File.WriteAllBytesAsync(PartPath(release), new byte[leftoverSize]);
        Assert.Equal("0.3.5", (await Store.StageAsync(release)).Version);
    }

    [Fact]
    public async Task WrongDigestIsRejectedAndNotKept()
    {
        var release = _github.AddRelease("0.3.5", digest: "sha256:" + new string('0', 64));
        var exception = await Assert.ThrowsAsync<UpdateException>(() => Store.StageAsync(release));
        Assert.Equal(UpdateError.Corrupt, exception.Kind);
        Assert.False(File.Exists(PartPath(release)));
        Assert.Null(Store.FindStaged("0.3.4"));
    }

    [Fact]
    public async Task ReleaseWithoutDigestIsNeverDownloaded()
    {
        var release = _github.AddRelease("0.3.5", omitDigest: true);
        Assert.Equal(UpdateError.Unverifiable, (await Assert.ThrowsAsync<UpdateException>(() => Store.StageAsync(release))).Kind);
        Assert.Empty(_github.DownloadRequests);
    }

    public static TheoryData<string, string> InvalidEntries => new()
    {
        { "0.3.4", "harmless.txt" },
        { "0.3.5", "../escaped.txt" },
        { "0.3.5", "umamusumeass.app/Contents/MacOS/other" },
    };

    [Theory]
    [MemberData(nameof(InvalidEntries))]
    public async Task InvalidPackageIsRejectedAndRemoved(string packagedVersion, string extraEntry)
    {
        byte[] package = FakeGitHub.CreatePackage(packagedVersion, archive => FakeGitHub.AddEntry(archive, extraEntry, "x"));
        var release = _github.AddRelease("0.3.5", package: package);
        Assert.Equal(UpdateError.InvalidPackage, (await Assert.ThrowsAsync<UpdateException>(() => Store.StageAsync(release))).Kind);
        Assert.Empty(Directory.EnumerateFileSystemEntries(_directory.Root));
    }

    [Fact]
    public async Task ObsoleteKeepsNewestReadyUpdateAndNewerDownload()
    {
        var old = await Store.StageAsync(_github.AddRelease("0.3.5"));
        var ready = await Store.StageAsync(_github.AddRelease("0.3.6"));
        var pending = _github.AddRelease("0.3.7");
        for (int index = 0; index < 4; index++) _github.Overrides.Enqueue(_ => throw new HttpRequestException("offline"));
        await Assert.ThrowsAsync<UpdateException>(() => Store.StageAsync(pending));
        string unknown = Directory.CreateDirectory(_directory.Combine(Guid.NewGuid().ToString("N"))).FullName;
        Directory.CreateDirectory(_directory.Combine("release-cache"));

        Assert.Equal(new[] { old.OperationRoot, unknown }.Order(), Store.FindObsolete("0.3.4").Order());
        Assert.Contains(ready.OperationRoot, Store.FindObsolete("0.3.6"));
    }

    [Fact]
    public void OperationIdStaysTheSameAcrossVersionsOfTheApp()
    {
        // Version 0.3.1 used the same ids, so downloads it left behind are found again.
        var release = _github.AddRelease("0.3.5");
        Assert.True(Guid.TryParseExact(UpdatePackageStore.GetOperationId(release), "N", out _));
        Assert.Equal(UpdatePackageStore.GetOperationId(release), UpdatePackageStore.GetOperationId(release with { Notes = "changed" }));
    }

    [Fact]
    public void DeleteRemovesLinksButNotTheirTargets()
    {
        string target = Directory.CreateDirectory(_directory.Combine("target")).FullName;
        File.WriteAllText(Path.Combine(target, "keep.txt"), "keep");
        string victim = Directory.CreateDirectory(_directory.Combine("victim")).FullName;
        Directory.CreateSymbolicLink(Path.Combine(victim, "link"), target);
        UpdateStorage.Delete(victim);
        Assert.False(Directory.Exists(victim));
        Assert.True(File.Exists(Path.Combine(target, "keep.txt")));
    }
}
