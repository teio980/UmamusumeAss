namespace Umamusume.UpdateCore;

/// <summary>File-system helpers shared by the update code.</summary>
public static class UpdateStorage
{
    // ENOSPC and Windows' ERROR_HANDLE_DISK_FULL / ERROR_DISK_FULL.
    private static readonly int[] DiskFullResults = [28, unchecked((int)0x80070027), unchecked((int)0x80070070)];

    public static UpdateException Translate(Exception exception) => exception as UpdateException
        ?? new UpdateException(DiskFullResults.Contains(exception.HResult) ? UpdateError.DiskFull : UpdateError.Storage, exception.Message, exception);

    public static async Task WriteAtomicallyAsync(string path, string text, CancellationToken cancellationToken = default)
    {
        string temporary = path + ".tmp-" + Guid.NewGuid().ToString("N");
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            await File.WriteAllTextAsync(temporary, text, cancellationToken).ConfigureAwait(false);
            File.Move(temporary, path, overwrite: true);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            throw Translate(exception);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }

    /// <summary>Throws when the volume holding <paramref name="directory"/> clearly has too little room.</summary>
    public static void EnsureFreeSpace(string directory, long requiredBytes)
    {
        try
        {
            var drive = new DriveInfo(OperatingSystem.IsWindows() ? Path.GetPathRoot(Path.GetFullPath(directory))! : directory);
            if (drive.AvailableFreeSpace < requiredBytes)
                throw new UpdateException(UpdateError.DiskFull,
                    $"The update needs {requiredBytes} bytes but only {drive.AvailableFreeSpace} are free.");
        }
        // Network shares and unusual mounts may not report their free space; the write itself still fails cleanly.
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or ArgumentException) { }
    }

    public static bool IsLink(string path)
    {
        try { return (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0; }
        catch (Exception exception) when (exception is FileNotFoundException or DirectoryNotFoundException) { return false; }
    }

    /// <summary>Bytes used by a file or directory; links count as empty because deleting them frees nothing.</summary>
    public static long GetSize(string path)
    {
        try
        {
            if (IsLink(path)) return 0;
            if (File.Exists(path)) return new FileInfo(path).Length;
            if (!Directory.Exists(path)) return 0;
            return Directory.EnumerateFileSystemEntries(path).Sum(GetSize);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException) { return 0; }
    }

    /// <summary>Deletes a file or directory tree without ever following a link out of it.</summary>
    public static void Delete(string path, CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();
        FileAttributes attributes;
        try { attributes = File.GetAttributes(path); }
        catch (Exception exception) when (exception is FileNotFoundException or DirectoryNotFoundException) { return; }

        bool isDirectory = (attributes & FileAttributes.Directory) != 0;
        if ((attributes & FileAttributes.ReparsePoint) == 0)
        {
            if (isDirectory)
                foreach (string child in Directory.EnumerateFileSystemEntries(path).ToArray()) Delete(child, cancellationToken);
            else if ((attributes & FileAttributes.ReadOnly) != 0)
                File.SetAttributes(path, attributes & ~FileAttributes.ReadOnly);
        }
        if (isDirectory) Directory.Delete(path);
        else File.Delete(path);
    }
}
