using Xunit;

namespace Umamusume.UpdateCore.Tests;

public sealed class UpdateSessionTests : IDisposable
{
    private sealed class Installer(Func<StagedUpdate, CancellationToken, Task> install) : IUpdateInstaller
    {
        public Task InstallAsync(StagedUpdate staged, IProgress<UpdateProgress> progress, CancellationToken cancellationToken) => install(staged, cancellationToken);
    }

    private readonly TemporaryDirectory _directory = new();
    private readonly FakeGitHub _github = new();

    public void Dispose() => _directory.Dispose();

    private UpdateSession Create(Func<StagedUpdate, CancellationToken, Task>? install = null) => new("0.3.1", UpdatePlatform.MacOS,
        new UpdateChecker(_github.CreateClient()), _github.CreateStore(_directory.Root), new Installer(install ?? ((_, _) => Task.CompletedTask)));

    [Fact]
    public async Task WalksFromCheckToReadyAndRemembersItAfterRestart()
    {
        var session = Create();
        var phases = new List<UpdatePhase>();
        session.Changed += () => { if (phases.LastOrDefault() != session.Phase) phases.Add(session.Phase); };
        Assert.True(await session.CheckAsync());
        Assert.Equal(UpdatePhase.UpToDate, session.Phase);

        _github.ETag = "\"two\"";
        _github.AddRelease("0.3.2");
        Assert.True(await session.CheckAsync());
        Assert.True(await session.DownloadAsync());
        Assert.Equal([UpdatePhase.Checking, UpdatePhase.UpToDate, UpdatePhase.Checking, UpdatePhase.Available, UpdatePhase.Downloading, UpdatePhase.Ready], phases);

        // Checking again must not turn a finished download back into an offer.
        await session.CheckAsync();
        Assert.Equal(UpdatePhase.Ready, session.Phase);

        var restarted = Create();
        await restarted.RestoreAsync();
        Assert.Equal(UpdatePhase.Ready, restarted.Phase);

        _github.AddRelease("0.3.3");
        await restarted.CheckAsync();
        Assert.Equal(UpdatePhase.Available, restarted.Phase);
        Assert.Equal("0.3.3", restarted.Available?.Version);
        Assert.Equal("0.3.3", restarted.Skip());
        Assert.Equal(UpdatePhase.Ready, restarted.Phase);
    }

    [Fact]
    public async Task FailedCheckKeepsWhatIsAlreadyKnown()
    {
        _github.AddRelease("0.3.2");
        var session = Create();
        await session.CheckAsync();
        _github.Overrides.Enqueue(_ => throw new HttpRequestException("offline"));
        Assert.False(await session.CheckAsync());
        Assert.Equal(UpdateError.Network, session.Error?.Kind);
        Assert.Equal(UpdatePhase.Available, session.Phase);
    }

    [Fact]
    public async Task CancelingIsNotAnErrorAndBlocksNothing()
    {
        byte[] package = FakeGitHub.CreatePackage("0.3.2");
        _github.AddRelease("0.3.2", package: package);
        var session = Create();
        await session.CheckAsync();
        _github.Overrides.Enqueue(FakeGitHub.Partial(package, 50, async token => { await Task.Delay(Timeout.Infinite, token); return 0; }));
        var download = session.DownloadAsync();
        Assert.False(await session.CheckAsync());
        Assert.True(session.CanCancel);
        session.Cancel();
        Assert.False(await download);
        Assert.Null(session.Error);
        Assert.Equal(UpdatePhase.Available, session.Phase);
        Assert.True(await session.DownloadAsync());
    }

    [Fact]
    public async Task FailedInstallKeepsAGoodDownloadAndDropsADamagedOne()
    {
        _github.AddRelease("0.3.2");
        bool damage = false;
        var session = Create((staged, _) =>
        {
            if (damage) File.WriteAllText(Path.Combine(staged.PayloadRoot, "UmamusumeAss.app/Contents/MacOS/app"), "damaged");
            throw new InvalidOperationException("no permission");
        });
        await session.CheckAsync();
        await session.DownloadAsync();

        Assert.False(await session.InstallAsync());
        Assert.Equal(UpdateError.Install, session.Error?.Kind);
        Assert.Equal(UpdatePhase.Ready, session.Phase);

        damage = true;
        Assert.False(await session.InstallAsync());
        Assert.Equal(UpdateError.Corrupt, session.Error?.Kind);
        Assert.Equal(UpdatePhase.Available, session.Phase);
        Assert.Empty(Directory.EnumerateDirectories(_directory.Root));
    }

    [Fact]
    public async Task CleaningTheCacheReturnsToTheOffer()
    {
        _github.AddRelease("0.3.2");
        var session = Create();
        await session.CheckAsync();
        await session.DownloadAsync();
        Assert.True(await session.CleanCacheAsync(token =>
        {
            foreach (string directory in Directory.EnumerateDirectories(_directory.Root)) UpdateStorage.Delete(directory, token);
            return Task.CompletedTask;
        }));
        Assert.Equal(UpdatePhase.Available, session.Phase);
    }

    [Fact]
    public async Task WithoutInstallerUpdatesAreOnlyAnnounced()
    {
        _github.AddRelease("0.3.2");
        var session = new UpdateSession("0.3.1", null, new UpdateChecker(_github.CreateClient()), _github.CreateStore(_directory.Root), null);
        await session.CheckAsync();
        Assert.Equal(UpdatePhase.Available, session.Phase);
        Assert.False(session.CanDownload);
    }
}
