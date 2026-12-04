using System.IO;
using System.Text.Json;

namespace UmamusumeWpfGui.Tests.Services;

/// <summary>Resolves packaged visual fixtures directly from the Core-owned catalog data.</summary>
internal static class CareerTestResourceResolver
{
    public static string FindWorkspaceRoot()
    {
        for (var directory = new DirectoryInfo(AppContext.BaseDirectory);
             directory is not null;
             directory = directory.Parent)
        {
            if (File.Exists(Path.Combine(directory.FullName, "resource", "hachimi", "ura", "manifest.json"))
                && (File.Exists(Path.Combine(directory.FullName, "CMakePresets.json"))
                    || File.Exists(Path.Combine(directory.FullName, "CMakeLists.txt"))))
            {
                return directory.FullName;
            }
        }

        throw new DirectoryNotFoundException("Could not locate the Career resource manifest.");
    }

    public static string FindUraCapture(string workspaceRoot, string fileName)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(workspaceRoot);
        ArgumentException.ThrowIfNullOrWhiteSpace(fileName);
        var captures = Path.Combine(workspaceRoot, "testdata", "hachimi", "ura", "captures");
        var exact = Path.Combine(captures, fileName.Replace('/', Path.DirectorySeparatorChar));
        if (File.Exists(exact))
            return exact;
        var matches = Directory.EnumerateFiles(captures, Path.GetFileName(fileName), SearchOption.AllDirectories).ToArray();
        return matches.Length == 1
            ? matches[0]
            : throw new FileNotFoundException(
                $"Expected one URA test capture named '{fileName}', found {matches.Length}.", captures);
    }

    public static string ResolveBuiltInUraVisualResource(string idOrPath)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(idOrPath);
        var root = FindWorkspaceRoot();
        var careerRoot = Path.Combine(root, "resource", "hachimi", "career");
        if (Path.IsPathRooted(idOrPath))
            return Path.GetFullPath(idOrPath);

        var catalogPath = Path.Combine(careerRoot, "catalog.json");
        using var catalog = JsonDocument.Parse(File.ReadAllText(catalogPath));
        var catalogRoot = catalog.RootElement;
        if (TryGet(catalogRoot, "assets", out var assets)
            && TryGet(assets, idOrPath, out var asset)
            && TryGet(asset, "path", out var assetPath)
            && assetPath.ValueKind == JsonValueKind.String)
        {
            return ResolveUnderCareer(careerRoot, assetPath.GetString()!);
        }

        var separator = idOrPath.IndexOf(':');
        if (separator > 0
            && TryGet(catalogRoot, "collections", out var collections)
            && TryGet(collections, idOrPath[..separator], out var collection))
        {
            var collectionRoot = TryGet(collection, "root", out var rootValue)
                ? rootValue.GetString() ?? string.Empty
                : string.Empty;
            var pattern = TryGet(collection, "pattern", out var patternValue)
                ? patternValue.GetString() ?? "{id}"
                : "{id}";
            var fileName = pattern.Replace("{id}", idOrPath[(separator + 1)..], StringComparison.Ordinal);
            return ResolveUnderCareer(careerRoot, Path.Combine(collectionRoot, fileName));
        }

        var candidate = ResolveUnderCareer(careerRoot, idOrPath);
        if (File.Exists(candidate))
            return candidate;
        throw new FileNotFoundException($"Could not resolve Career visual resource '{idOrPath}'.", candidate);
    }

    private static string ResolveUnderCareer(string careerRoot, string relativePath)
    {
        var path = Path.GetFullPath(Path.Combine(careerRoot,
            relativePath.Replace('/', Path.DirectorySeparatorChar)));
        var prefix = Path.GetFullPath(careerRoot).TrimEnd(Path.DirectorySeparatorChar)
            + Path.DirectorySeparatorChar;
        if (!path.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("A visual fixture path escaped the Career resource directory.");
        return path;
    }

    private static bool TryGet(JsonElement element, string property, out JsonElement value)
    {
        if (element.ValueKind == JsonValueKind.Object
            && element.TryGetProperty(property, out value))
        {
            return true;
        }

        value = default;
        return false;
    }
}
