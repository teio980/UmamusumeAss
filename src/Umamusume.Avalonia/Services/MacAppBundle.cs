using System.Xml;
using System.Xml.Linq;

namespace Umamusume.Avalonia.Services;

/// <summary>Facts about the running installation, inside or outside of an .app bundle.</summary>
internal static class MacAppBundle
{
    /// <summary>The running .app bundle, or null for development builds and on other systems.</summary>
    public static string? CurrentPath { get; } = OperatingSystem.IsMacOS() ? FindPath(AppContext.BaseDirectory) : null;

    public static string CurrentVersion { get; } =
        FindResourceFile(AppContext.BaseDirectory, "version.txt") is { } path
            ? File.ReadAllText(path).Trim()
            : typeof(MacAppBundle).Assembly.GetName().Version?.ToString(3) ?? "0.0.0";

    internal static string? FindPath(string directory)
    {
        for (DirectoryInfo? current = new(Path.GetFullPath(directory)); current is not null; current = current.Parent)
            if (current.Name.EndsWith(".app", StringComparison.OrdinalIgnoreCase)) return current.FullName;
        return null;
    }

    public static string? FindResourceFile(string applicationBaseDirectory, string fileName)
    {
        string legacyPath = Path.Combine(applicationBaseDirectory, fileName);
        if (File.Exists(legacyPath)) return legacyPath;
        string bundleResourcesPath = Path.GetFullPath(Path.Combine(applicationBaseDirectory, "..", "Resources", fileName));
        return File.Exists(bundleResourcesPath) ? bundleResourcesPath : null;
    }

    /// <summary>The bundle's short version, or null when there is no readable bundle.</summary>
    public static string? ReadVersion(string appPath)
    {
        try
        {
            return XDocument.Load(Path.Combine(appPath, "Contents", "Info.plist")).Descendants("key")
                .FirstOrDefault(key => key.Value == "CFBundleShortVersionString")
                ?.ElementsAfterSelf("string").FirstOrDefault()?.Value;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or XmlException) { return null; }
    }

    /// <summary>Where the install helper copies the new bundle before swapping it in, and leaves the old one until it is healthy.</summary>
    public static string GetCandidateRoot(string appPath) => appPath + ".update-new";

    /// <summary>True while the install helper works on this bundle; it holds this lock for its whole lifetime.</summary>
    public static bool IsHelperRunning(string appPath)
    {
        string lockPath = Path.Combine(Path.GetDirectoryName(appPath)!, ".umamusume-update.lock");
        try
        {
            using var stream = new FileStream(lockPath, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
            return false;
        }
        catch (Exception exception) when (exception is FileNotFoundException or DirectoryNotFoundException) { return false; }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException) { return true; }
    }
}
