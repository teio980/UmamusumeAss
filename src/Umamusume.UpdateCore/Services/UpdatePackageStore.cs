using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace Umamusume.UpdateCore;

/// <summary>
/// Owns the downloaded updates on disk. Each release has one directory below the updates root:
/// <code>
/// {operation id}/download.json           which version this is
/// {operation id}/{package}.part          unfinished download, resumed next time
/// {operation id}/{package}               finished download with a verified digest, deleted once extracted
/// {operation id}/payload/                extracted application
/// {operation id}/local-inventory.json    written last; its presence means the update is ready to install
/// </code>
/// Canceling or losing the connection never discards what was already downloaded.
/// </summary>
public sealed class UpdatePackageStore
{
    public const string PayloadDirectoryName = "payload";
    public const string InventoryFileName = "local-inventory.json";
    private const string DownloadFileName = "download.json";
    private const int MaxAttemptsWithoutProgress = 4;

    private sealed record DownloadInfo(string Version);

    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };
    private readonly GitHubReleaseClient _releases;

    public UpdatePackageStore(GitHubReleaseClient releases, string updatesRoot)
    {
        _releases = releases;
        UpdatesRoot = Path.GetFullPath(updatesRoot);
    }

    public string UpdatesRoot { get; }

    /// <summary>Pause before retry <c>n</c> of an interrupted download.</summary>
    internal Func<int, TimeSpan> RetryDelay { get; init; } = attempt => TimeSpan.FromSeconds(Math.Pow(2, attempt - 1));

    /// <summary>Downloads, verifies and extracts a release, reusing everything an earlier attempt left behind.</summary>
    public Task<StagedUpdate> StageAsync(
        UpdateRelease release,
        IProgress<UpdateProgress>? progress = null,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(release);
        if (!release.CanVerify)
            throw new UpdateException(UpdateError.Unverifiable, $"Release {release.Tag} has no SHA-256 digest for {release.Asset.Name}.");
        // Hashing and extracting are long and partly synchronous; keep them off the caller's thread.
        return Task.Run(async () =>
        {
            try { return await StageCoreAsync(release, progress, cancellationToken).ConfigureAwait(false); }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException) { throw UpdateStorage.Translate(exception); }
        }, cancellationToken);
    }

    private async Task<StagedUpdate> StageCoreAsync(UpdateRelease release, IProgress<UpdateProgress>? progress, CancellationToken cancellationToken)
    {
        string operationRoot = Path.Combine(UpdatesRoot, GetOperationId(release));
        if (TryLoad(operationRoot) is { } existing && existing.Inventory.PackageSha256.Equals(release.Sha256, StringComparison.OrdinalIgnoreCase))
            return existing;

        string packagePath = Path.Combine(operationRoot, release.Asset.Name);
        // An unusable or outdated extraction is rebuilt; the download next to it is still good.
        UpdateStorage.Delete(Path.Combine(operationRoot, InventoryFileName), cancellationToken);
        UpdateStorage.Delete(Path.Combine(operationRoot, PayloadDirectoryName), cancellationToken);
        await UpdateStorage.WriteAtomicallyAsync(Path.Combine(operationRoot, DownloadFileName),
            JsonSerializer.Serialize(new DownloadInfo(release.Version)), cancellationToken).ConfigureAwait(false);

        if (!HasDigest(packagePath, release))
        {
            UpdateStorage.Delete(packagePath, cancellationToken);
            await DownloadAsync(release, packagePath, progress, cancellationToken).ConfigureAwait(false);
        }

        try { return await ExtractAsync(release, operationRoot, packagePath, progress, cancellationToken).ConfigureAwait(false); }
        catch (InvalidDataException exception)
        {
            // The published package itself is wrong, so keeping it would only fail the same way again.
            UpdateStorage.Delete(operationRoot, CancellationToken.None);
            throw new UpdateException(UpdateError.InvalidPackage, exception.Message, exception);
        }
    }

    private async Task DownloadAsync(UpdateRelease release, string packagePath, IProgress<UpdateProgress>? progress, CancellationToken cancellationToken)
    {
        string partialPath = packagePath + ".part";
        bool resumed = File.Exists(partialPath);
        // Besides the rest of the package, the extracted application needs roughly twice its size.
        UpdateStorage.EnsureFreeSpace(UpdatesRoot, release.Asset.Size * 3 - Math.Min(release.Asset.Size, UpdateStorage.GetSize(partialPath)));

        while (true)
        {
            await DownloadWithRetriesAsync(release.Asset, partialPath, progress, cancellationToken).ConfigureAwait(false);
            progress?.Report(new UpdateProgress(UpdateStage.Verifying));
            if (HasDigest(partialPath, release))
            {
                File.Move(partialPath, packagePath, overwrite: true);
                return;
            }
            UpdateStorage.Delete(partialPath, CancellationToken.None);
            if (!resumed)
                throw new UpdateException(UpdateError.Corrupt, $"{release.Asset.Name} does not match the SHA-256 digest published on GitHub.");
            // The leftover may have come from a package that was replaced since; start over once.
            resumed = false;
        }
    }

    private async Task DownloadWithRetriesAsync(GitHubAsset asset, string partialPath, IProgress<UpdateProgress>? progress, CancellationToken cancellationToken)
    {
        var meter = progress is null ? null : new DownloadMeter(progress, asset.Size);
        for (int attempt = 1; ; attempt++)
        {
            long before = UpdateStorage.GetSize(partialPath);
            try
            {
                await _releases.DownloadAsync(asset, partialPath, meter, cancellationToken).ConfigureAwait(false);
                return;
            }
            catch (UpdateException exception) when (exception.Kind == UpdateError.Network)
            {
                if (UpdateStorage.GetSize(partialPath) > before) attempt = 1;
                if (attempt >= MaxAttemptsWithoutProgress) throw;
                await Task.Delay(RetryDelay(attempt), cancellationToken).ConfigureAwait(false);
            }
        }
    }

    private static async Task<StagedUpdate> ExtractAsync(
        UpdateRelease release, string operationRoot, string packagePath, IProgress<UpdateProgress>? progress, CancellationToken cancellationToken)
    {
        string payloadRoot = Path.Combine(operationRoot, PayloadDirectoryName);
        string stagingRoot = payloadRoot + ".tmp";
        UpdateStorage.Delete(stagingRoot, cancellationToken);
        Directory.CreateDirectory(stagingRoot);
        try
        {
            progress?.Report(new UpdateProgress(UpdateStage.Extracting));
            await PackageExtractor.ExtractAsync(packagePath, stagingRoot, release.Platform == UpdatePlatform.MacOS,
                progress is null ? null : new ExtractionMeter(progress), cancellationToken).ConfigureAwait(false);
            string? version = PackagePayload.ReadVersion(stagingRoot);
            if (!SemVersion.TryParse(version, out var actual) || !SemVersion.TryParse(release.Version, out var expected) || actual != expected)
                throw new InvalidDataException($"Package version '{version}' does not match release version '{release.Version}'.");

            var inventory = PackagePayload.CreateInventory(stagingRoot, release, new FileInfo(packagePath).Length, cancellationToken);
            Directory.Move(stagingRoot, payloadRoot);
            await UpdateStorage.WriteAtomicallyAsync(Path.Combine(operationRoot, InventoryFileName),
                JsonSerializer.Serialize(inventory, JsonOptions), cancellationToken).ConfigureAwait(false);
            UpdateStorage.Delete(packagePath, CancellationToken.None);
            return new StagedUpdate(Path.GetFileName(operationRoot), operationRoot, inventory);
        }
        finally { UpdateStorage.Delete(stagingRoot, CancellationToken.None); }
    }

    /// <summary>The newest update above <paramref name="currentVersion"/> that is ready to install.</summary>
    public StagedUpdate? FindStaged(string currentVersion) => EnumerateOperations()
        .Select(TryLoad)
        .OfType<StagedUpdate>()
        .Where(staged => IsNewer(staged.Version, currentVersion))
        .MaxBy(staged => SemVersion.TryParse(staged.Version, out var version) ? version : default);

    /// <summary>Hashes every extracted file.</summary>
    public static bool IsIntact(StagedUpdate staged) => PackagePayload.Matches(staged.PayloadRoot, staged.Inventory, checkContent: true);

    /// <summary>
    /// Directories that no longer lead to an update: versions already installed, superseded downloads and anything
    /// unrecognized. The newest ready update and a newer unfinished download are kept.
    /// </summary>
    public IReadOnlyList<string> FindObsolete(string currentVersion)
    {
        string? staged = FindStaged(currentVersion)?.OperationRoot;
        string? newest = EnumerateOperations()
            .Where(directory => IsNewer(ReadVersion(directory), currentVersion))
            .MaxBy(directory => SemVersion.TryParse(ReadVersion(directory), out var version) ? version : default);
        return [.. EnumerateOperations().Where(directory => directory != staged && directory != newest)];
    }

    public static void Discard(StagedUpdate staged) => UpdateStorage.Delete(staged.OperationRoot);

    public IEnumerable<string> EnumerateOperations() =>
        !Directory.Exists(UpdatesRoot) || UpdateStorage.IsLink(UpdatesRoot) ? []
            : Directory.EnumerateDirectories(UpdatesRoot).Where(directory => Guid.TryParseExact(Path.GetFileName(directory), "N", out _)).ToArray();

    internal static string GetOperationId(UpdateRelease release) => Convert.ToHexString(SHA256.HashData(
        Encoding.UTF8.GetBytes($"{release.Tag}:{release.Platform}:{release.Asset.Name}".ToLowerInvariant())))[..32].ToLowerInvariant();

    private static StagedUpdate? TryLoad(string operationRoot)
    {
        if (ReadJson<LocalFileInventory>(Path.Combine(operationRoot, InventoryFileName)) is not { SchemaVersion: LocalFileInventory.CurrentSchemaVersion } inventory)
            return null;
        var staged = new StagedUpdate(Path.GetFileName(operationRoot), operationRoot, inventory);
        return PackagePayload.Matches(staged.PayloadRoot, inventory, checkContent: false) ? staged : null;
    }

    private static string? ReadVersion(string operationRoot) =>
        ReadJson<DownloadInfo>(Path.Combine(operationRoot, DownloadFileName))?.Version
        ?? ReadJson<LocalFileInventory>(Path.Combine(operationRoot, InventoryFileName))?.Version;

    private static T? ReadJson<T>(string path) where T : class
    {
        try { return File.Exists(path) && !UpdateStorage.IsLink(path) ? JsonSerializer.Deserialize<T>(File.ReadAllText(path)) : null; }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException) { return null; }
    }

    private static bool HasDigest(string path, UpdateRelease release) =>
        File.Exists(path) && Sha256Hash.OfFile(path).Equals(release.Sha256, StringComparison.OrdinalIgnoreCase);

    private static bool IsNewer(string? version, string currentVersion) =>
        SemVersion.TryParse(version, out var candidate) && SemVersion.TryParse(currentVersion, out var current) && candidate > current;

    /// <summary>Turns byte counts into at most ten updates per second with a smoothed speed.</summary>
    private sealed class DownloadMeter(IProgress<UpdateProgress> target, long total) : IProgress<long>
    {
        private static readonly TimeSpan Interval = TimeSpan.FromMilliseconds(100);
        private readonly Stopwatch _sinceReport = new();
        private long _reported;
        private double _speed;

        public void Report(long value)
        {
            // The first call of each connection carries the resumed position, not new bytes.
            if (!_sinceReport.IsRunning || value < _reported)
            {
                _sinceReport.Restart();
                _reported = value;
            }
            else if (_sinceReport.Elapsed < Interval && value != total) return;
            else if (_sinceReport.Elapsed.TotalSeconds is > 0 and var elapsed)
            {
                double speed = (value - _reported) / elapsed;
                _speed = _speed == 0 ? speed : _speed * 0.8 + speed * 0.2;
                _sinceReport.Restart();
                _reported = value;
            }
            target.Report(new UpdateProgress(UpdateStage.Downloading, value, total, _speed));
        }
    }

    private sealed class ExtractionMeter(IProgress<UpdateProgress> target) : IProgress<(long Completed, long Total)>
    {
        private long _percent = -1;

        public void Report((long Completed, long Total) value)
        {
            long percent = value.Total > 0 ? value.Completed * 100 / value.Total : 0;
            if (percent == _percent) return;
            _percent = percent;
            target.Report(new UpdateProgress(UpdateStage.Extracting, value.Completed, value.Total));
        }
    }
}
