using Umamusume.AppCore.Services;
using Umamusume.UpdateCore;

namespace Umamusume.Avalonia.Services;

/// <summary>Builds the update flow for this installation.</summary>
internal sealed record UpdateServices(UpdateSession Session, UpdateCache Cache, UpdatePackageStore Store, string? AppPath)
{
    public static string GetUpdatesRoot(string userDataRoot) => Path.Combine(userDataRoot, "updates");

    public static UpdateServices Create(IUmaAutomationService automation, string userDataRoot)
    {
        string updatesRoot = GetUpdatesRoot(userDataRoot);
        var client = new GitHubReleaseClient(cacheDirectory: Path.Combine(updatesRoot, UpdateCache.ReleaseCacheDirectoryName));
        var store = new UpdatePackageStore(client, updatesRoot);
        string version = MacAppBundle.CurrentVersion;
        // Only an .app bundle can be replaced. Development builds and other systems are told about releases.
        string? appPath = MacAppBundle.CurrentPath;
        string? platform = OperatingSystem.IsMacOS() ? UpdatePlatform.Current : null;
        var installer = appPath is not null && platform is not null ? new MacProgramInstaller(automation, appPath) : null;
        return new(new UpdateSession(version, platform, new UpdateChecker(client), store, installer),
            new UpdateCache(store, userDataRoot, version, appPath), store, appPath);
    }
}
