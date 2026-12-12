namespace Umamusume.UpdateCore;

/// <summary>Hands a verified update to the platform's install helper and shuts the application down.</summary>
public interface IUpdateInstaller
{
    Task InstallAsync(StagedUpdate staged, IProgress<UpdateProgress> progress, CancellationToken cancellationToken);
}

public enum UpdatePhase
{
    /// <summary>Nothing has been checked yet.</summary>
    Idle,
    Checking,
    UpToDate,
    /// <summary><see cref="UpdateSession.Available"/> can be downloaded.</summary>
    Available,
    Downloading,
    /// <summary><see cref="UpdateSession.Staged"/> only needs a restart.</summary>
    Ready,
    Installing,
    CleaningCache,
}

/// <summary>
/// The whole update flow, shared by both front ends: one operation at a time, and afterwards always a phase that
/// says what the user can do next. Call it from the UI thread; <see cref="Changed"/> is raised there too.
/// </summary>
public sealed class UpdateSession(
    string currentVersion,
    string? platform,
    UpdateChecker checker,
    UpdatePackageStore store,
    IUpdateInstaller? installer)
{
    private CancellationTokenSource? _operation;

    public event Action? Changed;

    public string CurrentVersion { get; } = currentVersion;
    public UpdatePhase Phase { get; private set; }
    public UpdateRelease? Available { get; private set; }
    public StagedUpdate? Staged { get; private set; }
    public UpdateProgress? Progress { get; private set; }
    /// <summary>Why the last operation failed. The phase still says what can be done now.</summary>
    public UpdateException? Error { get; private set; }
    public DateTimeOffset? LastChecked { get; private set; }

    public bool IsBusy => _operation is not null;
    /// <summary>False where updates can only be announced, not installed.</summary>
    public bool CanInstall => installer is not null;
    public bool CanDownload => Phase == UpdatePhase.Available && CanInstall && Available is { CanVerify: true };
    public bool CanCancel => Phase is UpdatePhase.Checking or UpdatePhase.Downloading or UpdatePhase.CleaningCache
        || (Phase == UpdatePhase.Installing && Progress is not { Stage: UpdateStage.Restarting });

    /// <summary>Picks up an update downloaded in an earlier run, without using the network.</summary>
    public async Task RestoreAsync()
    {
        if (IsBusy) return;
        var staged = await FindStagedAsync();
        if (IsBusy) return;
        Staged = staged;
        Phase = GetRestingPhase();
        Changed?.Invoke();
    }

    /// <param name="skippedVersion">Pass null when the user asked for the check, so a skipped version shows up again.</param>
    public Task<bool> CheckAsync(string? skippedVersion = null) => RunAsync(UpdatePhase.Checking, async cancellationToken =>
    {
        Available = await checker.FindUpdateAsync(CurrentVersion, platform, skippedVersion, cancellationToken);
        LastChecked = DateTimeOffset.Now;
    });

    public async Task<bool> DownloadAsync()
    {
        if (!CanDownload || Available is not { } release) return false;
        return await RunAsync(UpdatePhase.Downloading, async cancellationToken =>
            Staged = await store.StageAsync(release, CreateProgress(), cancellationToken));
    }

    /// <summary>Returns true once the application is shutting down.</summary>
    public async Task<bool> InstallAsync()
    {
        if (installer is null || Phase != UpdatePhase.Ready || Staged is not { } staged) return false;
        return await RunAsync(UpdatePhase.Installing, async cancellationToken =>
        {
            try { await installer.InstallAsync(staged, CreateProgress(), cancellationToken); }
            catch (Exception exception) when (exception is not OperationCanceledException)
            {
                // Keep a good download for another try, but never offer a damaged one again.
                if (await Task.Run(() => UpdatePackageStore.IsIntact(staged), CancellationToken.None))
                    throw exception as UpdateException ?? new UpdateException(UpdateError.Install, exception.Message, exception);
                await Task.Run(() => UpdatePackageStore.Discard(staged), CancellationToken.None);
                Staged = null;
                throw new UpdateException(UpdateError.Corrupt, $"The downloaded update was damaged: {exception.Message}", exception);
            }
        });
    }

    /// <summary>Stops offering the available release and returns its version for the settings file.</summary>
    public string? Skip()
    {
        if (IsBusy || Available is not { } release) return null;
        Available = null;
        Error = null;
        Phase = GetRestingPhase();
        Changed?.Invoke();
        return release.Version;
    }

    /// <summary>Runs a cache cleanup while no other update operation can start, then looks at what is left.</summary>
    public Task<bool> CleanCacheAsync(Func<CancellationToken, Task> clean) => RunAsync(UpdatePhase.CleaningCache, async cancellationToken =>
    {
        try { await clean(cancellationToken); }
        finally { Staged = await FindStagedAsync(); }
    });

    public void Cancel()
    {
        if (CanCancel) _operation?.Cancel();
    }

    private async Task<bool> RunAsync(UpdatePhase phase, Func<CancellationToken, Task> action)
    {
        if (IsBusy) return false;
        using var operation = new CancellationTokenSource();
        _operation = operation;
        Error = null;
        Progress = null;
        Phase = phase;
        Changed?.Invoke();
        try
        {
            await action(operation.Token);
            return true;
        }
        catch (OperationCanceledException) when (operation.IsCancellationRequested) { return false; }
        catch (Exception exception)
        {
            Error = UpdateStorage.Translate(exception);
            return false;
        }
        finally
        {
            _operation = null;
            Progress = null;
            Phase = GetRestingPhase();
            Changed?.Invoke();
        }
    }

    private UpdatePhase GetRestingPhase() =>
        Available is { } release && !IsCoveredBy(Staged, release) ? UpdatePhase.Available
        : Staged is not null ? UpdatePhase.Ready
        : LastChecked is not null ? UpdatePhase.UpToDate
        : UpdatePhase.Idle;

    private static bool IsCoveredBy(StagedUpdate? staged, UpdateRelease release)
    {
        if (staged is null || !SemVersion.TryParse(staged.Version, out var ready) || !SemVersion.TryParse(release.Version, out var offered)) return false;
        return ready > offered
            || (ready == offered && (release.Sha256 is null || staged.Inventory.PackageSha256.Equals(release.Sha256, StringComparison.OrdinalIgnoreCase)));
    }

    private Task<StagedUpdate?> FindStagedAsync() =>
        installer is null ? Task.FromResult<StagedUpdate?>(null) : Task.Run(() => store.FindStaged(CurrentVersion));

    private Progress<UpdateProgress> CreateProgress()
    {
        var operation = _operation;
        return new Progress<UpdateProgress>(value =>
        {
            // Reports are posted, so one can still arrive after its operation ended.
            if (operation is null || !ReferenceEquals(operation, _operation)) return;
            Progress = value;
            Changed?.Invoke();
        });
    }
}
