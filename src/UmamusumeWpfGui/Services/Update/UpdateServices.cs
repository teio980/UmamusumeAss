using System.IO;
using Umamusume.CoreBridge;
using Umamusume.UpdateCore;

namespace UmamusumeWpfGui.Services.Update;

/// <summary>Builds the update flow for this installation.</summary>
public sealed record UpdateServices(UpdateSession Session, UpdateCache Cache)
{
    public static UpdateServices Create(IActivityRegistry activities, IUmaService uma)
    {
        string appDataRoot = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "UmamusumeAss");
        string updatesRoot = Path.Combine(appDataRoot, "updates");
        var client = new GitHubReleaseClient(cacheDirectory: Path.Combine(updatesRoot, UpdateCache.ReleaseCacheDirectoryName));
        var store = new UpdatePackageStore(client, updatesRoot);
        string version = UpdateVersionInfo.CurrentVersion;
        var installer = UpdatePlatform.Current == UpdatePlatform.Windows ? new WindowsProgramInstaller(activities, uma, appDataRoot) : null;
        return new(new UpdateSession(version, UpdatePlatform.Current, new UpdateChecker(client), store, installer),
            new UpdateCache(store, appDataRoot, version));
    }
}
