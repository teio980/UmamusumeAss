using System.Security.Cryptography;
using System.Text.Json;
using Umamusume.AppCore.Platform;
using Umamusume.UpdateCore;

namespace Umamusume.Avalonia.Services;

public sealed record MacUpdateHealthRequest(string OperationRoot, string OperationId, string Nonce);

public static class MacUpdateHealth
{
    private static readonly JsonSerializerOptions Options = new();
    public static MacUpdateHealthRequest? Request { get; internal set; }

    public static void Initialize(string[] args)
    {
        if (args.Length != 4 || args[0] != "--update-health" || !Guid.TryParseExact(args[2], "N", out _)
            || args[3].Length < 32 || args[3].Length > 128) return;
        string root = Path.GetFullPath(args[1]);
        string updatesRoot = Path.GetFullPath(Path.Combine(PlatformPaths.GetDefaultUserDataDirectory(), "updates"));
        string relative = Path.GetRelativePath(updatesRoot, root);
        if (Path.IsPathRooted(relative) || relative == ".." || relative.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal)) return;
        Request = new(root, args[2], args[3]);
    }

    public static async Task ReportAsync(bool healthy, string? error = null)
    {
        if (Request is not { } request) return;
        var path = Path.Combine(request.OperationRoot, "health.json");
        string temporary = path + ".tmp";
        await File.WriteAllTextAsync(temporary, JsonSerializer.Serialize(new
        {
            OperationId = request.OperationId,
            Nonce = request.Nonce,
            Healthy = healthy,
            Error = error
        }, Options)).ConfigureAwait(false);
        File.Move(temporary, path, overwrite: true);
        if (OperatingSystem.IsMacOS()) File.SetUnixFileMode(path, UnixFileMode.UserRead | UnixFileMode.UserWrite);
    }
}

public static class MacAppLifecycle
{
    public static Func<Task>? RequestShutdownAsync { get; set; }

    public static Task RequestUpdateShutdownAsync() =>
        RequestShutdownAsync?.Invoke() ?? Task.FromException(new InvalidOperationException("Application shutdown is not available."));
}

public static class MacAppInstanceGate
{
    private static FileStream? _instanceLock;
    public static string LockPath => Path.Combine(PlatformPaths.GetDefaultUserDataDirectory(), "app-instance.lock");

    public static bool TryAcquire()
    {
        if (!OperatingSystem.IsMacOS()) return true;
        try
        {
            string path = LockPath;
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            _instanceLock = new FileStream(path, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            File.SetUnixFileMode(path, UnixFileMode.UserRead | UnixFileMode.UserWrite);
            return true;
        }
        catch (IOException) { return false; }
    }

    public static void Release()
    {
        _instanceLock?.Dispose();
        _instanceLock = null;
    }
}

public static class MacUpdateRecovery
{
    /// <summary>
    /// Deals with an installation whose new version was never confirmed, before the native core is loaded.
    /// Returns true when the helper was started to restore the previous version and this process has to exit.
    /// </summary>
    public static bool TryStart(out string? error)
    {
        error = null;
        if (MacAppBundle.CurrentPath is not { } appPath) return false;
        var store = new UpdatePackageStore(new GitHubReleaseClient(), UpdateServices.GetUpdatesRoot(PlatformPaths.GetDefaultUserDataDirectory()));
        foreach (var journal in MacUpdateJournal.ReadAll(store, appPath).Where(journal => journal.NeedsRecovery()))
        {
            string operationRoot = journal.GetOperationRoot();
            if (MacAppBundle.IsHelperRunning(appPath))
            {
                // The helper is still waiting to hear whether this version works.
                MacUpdateHealth.Request = new(operationRoot, journal.OperationId, journal.Nonce);
                return false;
            }
            try
            {
                string helperPath = MacUpdateHelper.Verify(operationRoot, journal.TargetVersion);
                using var helper = MacUpdateHelper.Start(helperPath, operationRoot,
                    "--recover", MacUpdateHelper.ProcessId, operationRoot, journal.OperationId, journal.Nonce);
                return true;
            }
            catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException
                                               or CryptographicException or System.ComponentModel.Win32Exception)
            {
                error = exception.Message;
            }
        }
        return false;
    }
}
