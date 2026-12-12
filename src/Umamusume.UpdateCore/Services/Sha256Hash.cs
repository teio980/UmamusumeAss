using System.Security.Cryptography;

namespace Umamusume.UpdateCore;

public static class Sha256Hash
{
    /// <summary>Uppercase hex digest of a file.</summary>
    public static string OfFile(string path)
    {
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 128 * 1024, FileOptions.SequentialScan);
        return Convert.ToHexString(SHA256.HashData(stream));
    }

    /// <summary>Parses GitHub's <c>sha256:…</c> asset digest to uppercase hex; null when it is missing or malformed.</summary>
    public static string? ParseGitHubDigest(string? digest)
    {
        string value = digest?.Trim() ?? string.Empty;
        if (value.StartsWith("sha256:", StringComparison.OrdinalIgnoreCase)) value = value[7..].Trim();
        return value.Length == 64 && value.All(Uri.IsHexDigit) ? value.ToUpperInvariant() : null;
    }
}
