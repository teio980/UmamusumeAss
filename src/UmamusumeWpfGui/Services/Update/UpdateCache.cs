using System.IO;
using Umamusume.UpdateCore;

namespace UmamusumeWpfGui.Services.Update;

/// <summary>Measures and removes what updates leave on disk. Old resource copies are pruned by <see cref="ResourceStore"/>.</summary>
public sealed class UpdateCache(UpdatePackageStore store, string appDataRoot, string currentVersion)
{
    internal const string ReleaseCacheDirectoryName = "release-cache";

    public Task<long> MeasureAsync() => Task.Run(() => Find(everything: true).Sum(UpdateStorage.GetSize));

    /// <param name="everything">False only removes files that cannot be useful anymore.</param>
    public Task<long> CleanAsync(bool everything, CancellationToken cancellationToken = default) => Task.Run(() =>
    {
        long freed = 0;
        foreach (string path in Find(everything))
        {
            long size = UpdateStorage.GetSize(path);
            UpdateStorage.Delete(path, cancellationToken);
            freed += size;
        }
        return freed;
    }, cancellationToken);

    private List<string> Find(bool everything)
    {
        var found = (everything ? store.EnumerateOperations() : store.FindObsolete(currentVersion)).ToList();
        string releaseCache = Path.Combine(store.UpdatesRoot, ReleaseCacheDirectoryName);
        if (Directory.Exists(releaseCache) && !UpdateStorage.IsLink(store.UpdatesRoot) && !UpdateStorage.IsLink(releaseCache))
            found.AddRange(Directory.GetFiles(releaseCache).Where(path => everything || Path.GetFileName(path) != "releases.json"));
        // Written by versions that still had signed and differential updates.
        found.AddRange(new[] { Path.Combine(appDataRoot, "update-state.json"), Path.Combine(store.UpdatesRoot, "checks"), Path.Combine(appDataRoot, "update-checks") }
            .Where(Path.Exists));
        return found;
    }
}
