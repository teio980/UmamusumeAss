namespace Umamusume.UpdateCore;

public sealed record GitHubAsset(string Name, string DownloadUrl, long Size, string? Digest = null);

public sealed record GitHubRelease(string Tag, IReadOnlyList<GitHubAsset> Assets, string HtmlUrl = "", string Notes = "");

/// <summary>A program release newer than the installed one, with the full package for this platform.</summary>
/// <param name="Sha256">Null when GitHub reports no usable digest; such a package is never installed automatically.</param>
public sealed record UpdateRelease(
    string Version,
    string Tag,
    string Platform,
    GitHubAsset Asset,
    string? Sha256,
    string PageUrl,
    string Notes = "")
{
    public bool CanVerify => !string.IsNullOrWhiteSpace(Sha256);
}

/// <summary>
/// Written next to the extracted payload. The property names are read by the macOS helper and by the native
/// Windows updater, so they are part of the update protocol.
/// </summary>
public sealed class LocalFileInventory
{
    public const int CurrentSchemaVersion = 2;

    public int SchemaVersion { get; set; } = CurrentSchemaVersion;
    public string Version { get; set; } = string.Empty;
    public string Platform { get; set; } = string.Empty;
    public string PackageName { get; set; } = string.Empty;
    public string PackageSha256 { get; set; } = string.Empty;
    public long PackageSize { get; set; }
    public List<LocalFileEntry> Files { get; set; } = [];
}

public sealed class LocalFileEntry
{
    public string Path { get; set; } = string.Empty;
    public long Size { get; set; }
    public string Sha256 { get; set; } = string.Empty;
}

/// <summary>A downloaded, verified and extracted update that only needs a restart.</summary>
public sealed record StagedUpdate(
    string OperationId,
    string OperationRoot,
    LocalFileInventory Inventory)
{
    public string Version => Inventory.Version;
    public string PayloadRoot => Path.Combine(OperationRoot, UpdatePackageStore.PayloadDirectoryName);
    public string InventoryPath => Path.Combine(OperationRoot, UpdatePackageStore.InventoryFileName);
    /// <summary>The package itself is deleted after extraction; helpers still receive its path.</summary>
    public string PackagePath => Path.Combine(OperationRoot, Inventory.PackageName);
}

public enum UpdateStage
{
    Downloading,
    Verifying,
    Extracting,
    WaitingForIdle,
    PreparingInstall,
    Restarting,
}

public readonly record struct UpdateProgress(UpdateStage Stage, long Completed = 0, long Total = 0, double BytesPerSecond = 0)
{
    public double? Percentage => Total > 0 ? Math.Clamp(Completed * 100d / Total, 0d, 100d) : null;
}

public enum UpdateError
{
    /// <summary>GitHub could not be reached, or the connection dropped.</summary>
    Network,
    RateLimited,
    /// <summary>GitHub answered with something unexpected.</summary>
    Server,
    /// <summary>The release has no SHA-256 digest, so it can only be installed by hand.</summary>
    Unverifiable,
    /// <summary>The downloaded bytes do not match the published package.</summary>
    Corrupt,
    /// <summary>The package matched its digest but its content is not a valid update.</summary>
    InvalidPackage,
    DiskFull,
    Storage,
    /// <summary>The folder holding the application cannot be written to.</summary>
    InstallLocation,
    Install,
}

/// <summary>An update failure the UI can explain; <see cref="Exception.Message"/> holds the technical detail for the log.</summary>
public sealed class UpdateException(UpdateError kind, string message, Exception? inner = null) : Exception(message, inner)
{
    public UpdateError Kind { get; } = kind;
    /// <summary>When GitHub's rate limit ends, if it said so.</summary>
    public DateTimeOffset? RetryAt { get; init; }
}
