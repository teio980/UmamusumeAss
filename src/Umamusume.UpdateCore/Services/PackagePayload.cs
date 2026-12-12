using System.Text.Json;
using System.Xml;
using System.Xml.Linq;

namespace Umamusume.UpdateCore;

/// <summary>Describes and checks the extracted content of an update package.</summary>
public static class PackagePayload
{
    private const string MacResources = "UmamusumeAss.app/Contents";

    /// <summary>The version the packaged application reports about itself, or null when it has none.</summary>
    public static string? ReadVersion(string payloadRoot)
    {
        foreach (var read in new Func<string?>[]
                 {
                     () => ReadJsonVersion(Path.Combine(payloadRoot, "app-version.json")),
                     () => ReadText(Path.Combine(payloadRoot, "version.txt")),
                     () => ReadText(Path.Combine(payloadRoot, MacResources, "Resources", "version.txt")),
                     () => ReadBundleVersion(Path.Combine(payloadRoot, MacResources, "Info.plist")),
                 })
        {
            try
            {
                if (read() is { Length: > 0 } version) return version;
            }
            catch (Exception exception) when (exception is IOException or JsonException or XmlException or UnauthorizedAccessException) { }
        }
        return null;
    }

    public static LocalFileInventory CreateInventory(
        string payloadRoot,
        UpdateRelease release,
        long packageSize,
        CancellationToken cancellationToken = default)
    {
        var inventory = new LocalFileInventory
        {
            Version = release.Version,
            Platform = release.Platform,
            PackageName = release.Asset.Name,
            PackageSha256 = release.Sha256 ?? string.Empty,
            PackageSize = packageSize,
        };
        foreach (string file in Directory.EnumerateFiles(payloadRoot, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
        {
            cancellationToken.ThrowIfCancellationRequested();
            inventory.Files.Add(new LocalFileEntry
            {
                Path = Path.GetRelativePath(payloadRoot, file).Replace('\\', '/'),
                Size = new FileInfo(file).Length,
                Sha256 = Sha256Hash.OfFile(file),
            });
        }
        return inventory;
    }

    /// <param name="checkContent">
    /// False only compares names and sizes. That is enough to decide whether to offer an install, because the
    /// install helpers hash every file again before replacing anything.
    /// </param>
    public static bool Matches(string payloadRoot, LocalFileInventory inventory, bool checkContent)
    {
        if (inventory.Files.Count is 0 or > UpdatePathSafety.MaxFiles) return false;
        try
        {
            foreach (var entry in inventory.Files)
            {
                var file = new FileInfo(UpdatePathSafety.ResolveUnderRoot(payloadRoot, entry.Path));
                if (!file.Exists || file.Length != entry.Size) return false;
                if (checkContent && !Sha256Hash.OfFile(file.FullName).Equals(entry.Sha256, StringComparison.OrdinalIgnoreCase)) return false;
            }
            return true;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException or ArgumentException)
        {
            return false;
        }
    }

    private static string? ReadText(string path) => File.Exists(path) ? File.ReadAllText(path).Trim() : null;

    private static string? ReadJsonVersion(string path)
    {
        if (!File.Exists(path)) return null;
        using var document = JsonDocument.Parse(File.ReadAllBytes(path));
        return document.RootElement.TryGetProperty("version", out var version) && version.ValueKind == JsonValueKind.String
            ? version.GetString()
            : null;
    }

    private static string? ReadBundleVersion(string path) => !File.Exists(path) ? null
        : XDocument.Load(path).Descendants("key").FirstOrDefault(key => key.Value == "CFBundleShortVersionString")
            ?.ElementsAfterSelf("string").FirstOrDefault()?.Value;
}
