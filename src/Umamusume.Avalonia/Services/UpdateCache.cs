using System.Text.RegularExpressions;
using Umamusume.AppCore.Platform;
using Umamusume.UpdateCore;

namespace Umamusume.Avalonia.Services;

public enum CacheScope
{
    /// <summary>Files that cannot be useful anymore. Removed automatically.</summary>
    Obsolete,
    /// <summary>Additionally downloads that could still be resumed or installed.</summary>
    Everything,
}

/// <summary>Measures and removes what updates leave on disk: packages, old resource copies and files of former update formats.</summary>
public sealed partial class UpdateCache(UpdatePackageStore store, string userDataRoot, string currentVersion, string? appPath)
{
    internal const string ReleaseCacheDirectoryName = "release-cache";

    public Task<long> MeasureAsync(ResourceWorkspace? activeWorkspace) =>
        Task.Run(() => Find(CacheScope.Everything, activeWorkspace).Sum(UpdateStorage.GetSize));

    /// <summary>Deletes everything in <paramref name="scope"/> and returns the number of bytes freed.</summary>
    /// <remarks>Run this while no native operation is active, so the resource workspace cannot change meanwhile.</remarks>
    public Task<long> CleanAsync(CacheScope scope, ResourceWorkspace? activeWorkspace, CancellationToken cancellationToken = default) =>
        Task.Run(() =>
        {
            long freed = 0;
            foreach (string path in Find(scope, activeWorkspace))
            {
                long size = UpdateStorage.GetSize(path);
                UpdateStorage.Delete(path, cancellationToken);
                freed += size;
            }
            return freed;
        }, cancellationToken);

    private List<string> Find(CacheScope scope, ResourceWorkspace? activeWorkspace)
    {
        // The install helper works in these directories; leave everything alone until it is done.
        if (appPath is not null && MacAppBundle.IsHelperRunning(appPath)) return [];

        var operations = scope == CacheScope.Everything ? store.EnumerateOperations() : store.FindObsolete(currentVersion);
        var found = operations.Where(operation => !NeedsRecovery(operation) && !ContainsApp(operation)).ToList();
        found.AddRange(List("updates").Where(path => IsFormerUpdateFile(Path.GetFileName(path))));
        found.AddRange(List(Path.Combine("updates", ReleaseCacheDirectoryName))
            .Where(path => scope == CacheScope.Everything || Path.GetFileName(path) != "releases.json"));
        // Resources used to be updated on their own; now they always come with the application.
        found.AddRange(List("resources").Where(path => Path.GetFileName(path) is var name
            && (name == "revisions" || name.StartsWith("active.json", StringComparison.Ordinal))));
        found.AddRange(List("").Where(path => Path.GetFileName(path) == "update-checks"));
        if (IsOwnDirectory(Path.Combine("runtime", "views")))
            found.AddRange(ResourceWorkspace.FindInactiveViews(userDataRoot, activeWorkspace));
        if (appPath is not null && Directory.Exists(MacAppBundle.GetCandidateRoot(appPath)) && !store.EnumerateOperations().Any(NeedsRecovery))
            found.Add(MacAppBundle.GetCandidateRoot(appPath));
        return found;
    }

    private static bool NeedsRecovery(string operationRoot)
    {
        if (UpdateStorage.IsLink(operationRoot)) return false;
        try { return MacUpdateJournal.Read(operationRoot)?.NeedsRecovery() == true; }
        // An unreadable journal may belong to an interrupted installation.
        catch (InvalidDataException) { return true; }
    }

    /// <summary>True when someone started the app straight from an extracted update.</summary>
    private bool ContainsApp(string operationRoot) =>
        appPath?.StartsWith(operationRoot + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) == true;

    private static bool IsFormerUpdateFile(string name) => name == "checks"
        || name.StartsWith("staged-program.json", StringComparison.Ordinal)
        || name.StartsWith("staged-resource.json", StringComparison.Ordinal)
        || FormerPackageName().IsMatch(name);

    private string[] List(string directory) =>
        IsOwnDirectory(directory) ? Directory.GetFileSystemEntries(Path.Combine(userDataRoot, directory)) : [];

    /// <summary>False for missing directories and for ones reached through a link, whose content belongs to someone else.</summary>
    private bool IsOwnDirectory(string directory)
    {
        string path = userDataRoot;
        foreach (string part in directory.Split(Path.DirectorySeparatorChar, StringSplitOptions.RemoveEmptyEntries).Prepend(""))
        {
            path = Path.Combine(path, part);
            if (!Directory.Exists(path) || UpdateStorage.IsLink(Path.TrimEndingDirectorySeparator(path))) return false;
        }
        return true;
    }

    [GeneratedRegex(@"^UmamusumeAss-.*\.zip(\..*part)?$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)]
    private static partial Regex FormerPackageName();
}
