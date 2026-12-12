namespace Umamusume.UpdateCore;

public sealed class UpdateChecker(GitHubReleaseClient releases)
{
    /// <summary>
    /// Finds the newest release above <paramref name="currentVersion"/> that has a package for <paramref name="platform"/>.
    /// Returns null when there is none.
    /// </summary>
    /// <param name="platform">Null on machines without a published package: the newest release is then only announced.</param>
    /// <param name="skippedVersion">Releases up to and including this version are not offered.</param>
    public async Task<UpdateRelease?> FindUpdateAsync(
        string currentVersion,
        string? platform,
        string? skippedVersion = null,
        CancellationToken cancellationToken = default)
    {
        if (!SemVersion.TryParse(currentVersion, out var floor))
            throw new ArgumentException($"Invalid current version: {currentVersion}", nameof(currentVersion));
        if (SemVersion.TryParse(skippedVersion, out var skipped) && skipped > floor) floor = skipped;

        var available = await releases.GetReleasesAsync(cancellationToken).ConfigureAwait(false);
        foreach (var (release, version) in available
                     .Select(release => (Release: release, Version: SemVersion.TryParse(release.Tag, out var parsed) ? parsed : default))
                     .Where(item => item.Version > floor)
                     .OrderByDescending(item => item.Version))
        {
            string pageUrl = release.HtmlUrl.Length > 0 ? release.HtmlUrl : $"{GitHubReleaseClient.ReleasesPageUrl}/tag/{release.Tag}";
            if (platform is null)
                return new UpdateRelease(version.ToString(), release.Tag, string.Empty, new GitHubAsset(string.Empty, pageUrl, 0), null, pageUrl, release.Notes);

            string packageName = UpdatePlatform.GetPackageName(platform, version.ToString());
            var asset = release.Assets.FirstOrDefault(item => item.Name.Equals(packageName, StringComparison.OrdinalIgnoreCase));
            // A release without a package for this platform does not hide an older one that has it.
            if (asset is null) continue;
            return new UpdateRelease(version.ToString(), release.Tag, platform, asset,
                Sha256Hash.ParseGitHubDigest(asset.Digest), pageUrl, release.Notes);
        }
        return null;
    }
}
