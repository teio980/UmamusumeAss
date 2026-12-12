using System.Net;
using Xunit;

namespace Umamusume.UpdateCore.Tests;

public sealed class UpdateCheckerTests
{
    private static Task<UpdateRelease?> Find(FakeGitHub github, string current = "0.3.0", string? platform = UpdatePlatform.MacOS, string? skipped = null) =>
        new UpdateChecker(github.CreateClient()).FindUpdateAsync(current, platform, skipped);

    [Fact]
    public async Task FindsNewestPackageForEachPlatform()
    {
        var github = new FakeGitHub();
        github.AddRelease("0.3.9");
        var mac = github.AddRelease("0.3.10");
        var windows = github.AddRelease("0.3.11", UpdatePlatform.Windows);

        Assert.Equal(mac, await Find(github));
        Assert.Equal(windows, await Find(github, platform: UpdatePlatform.Windows));
        Assert.Equal("Notes for 0.3.10", mac.Notes);
    }

    [Fact]
    public async Task AnnouncesNewestReleaseOnPlatformsWithoutPackage()
    {
        var github = new FakeGitHub();
        github.AddRelease("0.3.5");
        var found = await Find(github, platform: null);
        Assert.Equal("0.3.5", found?.Version);
        Assert.False(found!.CanVerify);
    }

    [Fact]
    public async Task IgnoresDraftsPrereleasesAndOtherTags()
    {
        var github = new FakeGitHub();
        github.AddRelease("0.4.0", draft: true);
        github.AddRelease("0.3.9", prerelease: true);
        github.AddRelease("0.3.8", tag: "resource-v2026.10.22.1");
        github.AddRelease("0.3.5");
        Assert.Equal("0.3.5", (await Find(github))?.Version);
    }

    [Theory]
    [InlineData("0.3.5", null, null)]
    [InlineData("0.4.0", null, null)]
    [InlineData("0.3.0", "0.3.5", null)]
    [InlineData("0.3.0", "0.3.4", "0.3.5")]
    public async Task OffersOnlyVersionsAboveInstalledAndSkipped(string current, string? skipped, string? expected)
    {
        var github = new FakeGitHub();
        // Skipping 0.3.5 must not bring back the older 0.3.4.
        github.AddRelease("0.3.4");
        github.AddRelease("0.3.5");
        Assert.Equal(expected, (await Find(github, current, skipped: skipped))?.Version);
    }

    [Fact]
    public async Task ReleaseWithoutUsableDigestIsStillOffered()
    {
        var missing = new FakeGitHub();
        missing.AddRelease("0.3.5", omitDigest: true);
        var malformed = new FakeGitHub();
        malformed.AddRelease("0.3.5", digest: "sha256:not-a-digest");
        foreach (var github in new[] { missing, malformed })
        {
            var found = await Find(github);
            Assert.NotNull(found);
            Assert.False(found.CanVerify);
        }
    }

    [Fact]
    public async Task ReusesCachedListWhenUnchanged()
    {
        using var temporary = new TemporaryDirectory();
        var github = new FakeGitHub();
        github.AddRelease("0.3.5");
        Assert.Single(await github.CreateClient(temporary.Root).GetReleasesAsync());
        Assert.Single(await github.CreateClient(temporary.Root).GetReleasesAsync());
        Assert.NotEmpty(github.ApiRequests[1].Headers.IfNoneMatch);
    }

    [Theory]
    [InlineData("{ broken")]
    [InlineData("{\"ETag\":\"\\\"one\\\"\",\"Body\":\"{ broken\"}")]
    public async Task DamagedCacheIsReplaced(string content)
    {
        using var temporary = new TemporaryDirectory();
        var github = new FakeGitHub();
        github.AddRelease("0.3.5");
        await File.WriteAllTextAsync(temporary.Combine("releases.json"), content);
        Assert.Single(await github.CreateClient(temporary.Root).GetReleasesAsync());
        Assert.Empty(github.ApiRequests[0].Headers.IfNoneMatch);
        Assert.Single(await github.CreateClient(temporary.Root).GetReleasesAsync());
        Assert.NotEmpty(github.ApiRequests[1].Headers.IfNoneMatch);
    }

    [Fact]
    public async Task ReportsWhyACheckFailed()
    {
        var github = new FakeGitHub();
        github.Overrides.Enqueue(_ =>
        {
            var response = new HttpResponseMessage(HttpStatusCode.Forbidden);
            response.Headers.Add("X-RateLimit-Remaining", "0");
            response.Headers.Add("X-RateLimit-Reset", "1800000000");
            return response;
        });
        github.Overrides.Enqueue(_ => throw new HttpRequestException("offline"));
        github.Overrides.Enqueue(_ => new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent("<html>") });
        github.Overrides.Enqueue(_ => new HttpResponseMessage(HttpStatusCode.Redirect) { Headers = { Location = new Uri("https://example.com/") } });

        var limited = await Assert.ThrowsAsync<UpdateException>(() => Find(github));
        Assert.Equal(UpdateError.RateLimited, limited.Kind);
        Assert.Equal(DateTimeOffset.FromUnixTimeSeconds(1800000000), limited.RetryAt);
        Assert.Equal(UpdateError.Network, (await Assert.ThrowsAsync<UpdateException>(() => Find(github))).Kind);
        Assert.Equal(UpdateError.Server, (await Assert.ThrowsAsync<UpdateException>(() => Find(github))).Kind);
        Assert.Equal(UpdateError.Server, (await Assert.ThrowsAsync<UpdateException>(() => Find(github))).Kind);
    }
}
