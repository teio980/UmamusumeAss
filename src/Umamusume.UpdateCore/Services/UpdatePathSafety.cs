namespace Umamusume.UpdateCore;

/// <summary>Keeps paths from an update package inside their target directory.</summary>
public static class UpdatePathSafety
{
    public const int MaxFiles = 10_000;
    public const long MaxFileBytes = 1L * 1024 * 1024 * 1024;
    public const long MaxExpandedBytes = 2L * 1024 * 1024 * 1024;

    public static string ResolveUnderRoot(string root, string relativePath)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(root);
        ArgumentException.ThrowIfNullOrWhiteSpace(relativePath);
        ValidateRelative(relativePath);
        var canonicalRoot = Path.GetFullPath(root)
            .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)
            + Path.DirectorySeparatorChar;
        var candidate = Path.GetFullPath(Path.Combine(canonicalRoot, relativePath));
        if (!candidate.StartsWith(canonicalRoot, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException($"Path escapes update root: {relativePath}");
        RejectReparseComponents(canonicalRoot, candidate);
        return candidate;
    }

    public static void ValidateRelative(string relativePath)
    {
        if (relativePath.Contains('\0', StringComparison.Ordinal)
            || Path.IsPathFullyQualified(relativePath)
            || relativePath.StartsWith('/')
            || relativePath.StartsWith('\\')
            || relativePath.Contains(':', StringComparison.Ordinal))
        {
            throw new InvalidDataException($"Illegal update path: {relativePath}");
        }

        foreach (var component in relativePath.Replace('\\', '/').Split('/'))
        {
            if (component is "" or "." or "..")
                throw new InvalidDataException($"Illegal update path: {relativePath}");
        }
    }

    private static void RejectReparseComponents(string root, string candidate)
    {
        var relative = Path.GetRelativePath(root, candidate);
        var current = root.TrimEnd(Path.DirectorySeparatorChar);
        foreach (var component in relative.Split(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar))
        {
            current = Path.Combine(current, component);
            if (File.Exists(current) || Directory.Exists(current))
            {
                var attributes = File.GetAttributes(current);
                if (attributes.HasFlag(FileAttributes.ReparsePoint))
                    throw new InvalidDataException($"Reparse point in update path: {current}");
            }
        }
    }
}
