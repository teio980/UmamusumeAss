using System.IO.Compression;
using System.Text;

namespace Umamusume.UpdateCore;

public static class PackageExtractor
{
    /// <summary>
    /// Extracts a package into an empty directory. Links, special files, colliding or escaping paths and oversized
    /// content are rejected with <see cref="InvalidDataException"/>.
    /// </summary>
    public static async Task ExtractAsync(
        string packagePath,
        string destination,
        bool preserveUnixPermissions,
        IProgress<(long Completed, long Total)>? progress = null,
        CancellationToken cancellationToken = default)
    {
        using var archive = ZipFile.OpenRead(packagePath);
        var occupiedPaths = new Dictionary<string, (string Spelling, bool IsDirectory)>(StringComparer.OrdinalIgnoreCase);
        var explicitEntries = new HashSet<string>(StringComparer.Ordinal);

        if (archive.Entries.Count > UpdatePathSafety.MaxFiles)
            throw new InvalidDataException("Update package contains too many files.");

        long expected = archive.Entries.Sum(entry => entry.Length);
        long total = 0;
        foreach (var entry in archive.Entries)
        {
            cancellationToken.ThrowIfCancellationRequested();
            var name = entry.FullName.Replace('\\', '/');
            var unixMode = (entry.ExternalAttributes >> 16) & 0xFFFF;
            var fileType = unixMode & 0xF000;
            var isDirectory = name.EndsWith('/');
            var normalizedName = isDirectory ? name.TrimEnd('/') : name;
            UpdatePathSafety.ValidateRelative(normalizedName);

            var components = normalizedName.Split('/');
            var prefix = string.Empty;
            for (var index = 0; index < components.Length; index++)
            {
                prefix = prefix.Length == 0 ? components[index] : prefix + "/" + components[index];
                var componentIsDirectory = index < components.Length - 1 || isDirectory;
                var canonicalPrefix = string.Join('/', components.Take(index + 1)
                    .Select(component => component.Normalize(NormalizationForm.FormD)));
                if (occupiedPaths.TryGetValue(canonicalPrefix, out var existing))
                {
                    if (!existing.Spelling.Equals(prefix, StringComparison.Ordinal))
                        throw new InvalidDataException($"Update package contains case-colliding paths: {name}");
                    if (existing.IsDirectory != componentIsDirectory)
                        throw new InvalidDataException($"Update package has a file/directory path conflict: {name}");
                }
                else
                {
                    occupiedPaths.Add(canonicalPrefix, (prefix, componentIsDirectory));
                }
            }

            if (!explicitEntries.Add(normalizedName))
                throw new InvalidDataException($"Update package contains duplicate path: {name}");

            if (isDirectory)
            {
                if (preserveUnixPermissions && fileType is not (0 or 0x4000))
                    throw new InvalidDataException($"Update package contains a non-directory entry: {name}");
                Directory.CreateDirectory(UpdatePathSafety.ResolveUnderRoot(destination, normalizedName));
                continue;
            }

            if (preserveUnixPermissions && fileType is not (0 or 0x8000))
                throw new InvalidDataException($"Update package contains a symlink or special file: {name}");

            if (entry.Length > UpdatePathSafety.MaxFileBytes)
                throw new InvalidDataException("Update package contains an oversized file.");

            total = checked(total + entry.Length);
            if (total > UpdatePathSafety.MaxExpandedBytes)
                throw new InvalidDataException("Update package expands beyond the safety limit.");

            var target = UpdatePathSafety.ResolveUnderRoot(destination, name);
            if (preserveUnixPermissions && (unixMode & 0x0E00) != 0)
                throw new InvalidDataException($"Update package contains unsafe file permissions: {name}");

            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            await using var input = entry.Open();
            await using var output = new FileStream(target, FileMode.CreateNew, FileAccess.Write, FileShare.None);
            await input.CopyToAsync(output, cancellationToken).ConfigureAwait(false);

            if (preserveUnixPermissions)
            {
                var safeMode = (UnixFileMode)(unixMode & 0x01FF);
                if (safeMode == 0)
                    safeMode = UnixFileMode.UserRead | UnixFileMode.UserWrite
                        | UnixFileMode.GroupRead | UnixFileMode.OtherRead;
                if (!OperatingSystem.IsWindows()) File.SetUnixFileMode(target, safeMode);
            }
            progress?.Report((total, expected));
        }
    }
}
