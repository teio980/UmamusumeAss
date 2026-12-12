using System.Globalization;
using System.Net;
using System.Net.Http.Headers;
using System.Text.Json;

namespace Umamusume.UpdateCore;

/// <summary>Lists releases and downloads their assets. Every failure is reported as an <see cref="UpdateException"/>.</summary>
public sealed class GitHubReleaseClient
{
    public const string ReleasesPageUrl = "https://github.com/teio980/UmamusumeAss/releases";
    private const string ReleasesApiUrl = "https://api.github.com/repos/teio980/UmamusumeAss/releases?per_page=30";
    private const int MaxRedirects = 5;
    private const int BufferSize = 128 * 1024;

    private static readonly HashSet<string> AllowedHosts = new(StringComparer.OrdinalIgnoreCase)
    {
        "github.com",
        "api.github.com",
        "objects.githubusercontent.com",
        "release-assets.githubusercontent.com",
    };

    /// <summary>The last release list and its ETag. Kept in one file so the two can never disagree.</summary>
    private sealed record ReleaseCache(string ETag, string Body);

    private readonly HttpClient _http;
    private readonly string? _cachePath;

    /// <param name="cacheDirectory">Where to keep the last release list; null disables caching.</param>
    public GitHubReleaseClient(HttpClient? httpClient = null, string? cacheDirectory = null)
    {
        // Redirects are followed by hand so each hop can be checked against the allowed hosts.
        _http = httpClient ?? new HttpClient(new SocketsHttpHandler
        {
            AllowAutoRedirect = false,
            ConnectTimeout = TimeSpan.FromSeconds(15),
        });
        _cachePath = cacheDirectory is null ? null : Path.Combine(cacheDirectory, "releases.json");
        if (_http.DefaultRequestHeaders.UserAgent.Count == 0)
            _http.DefaultRequestHeaders.UserAgent.ParseAdd("UmamusumeAss-Updater/1.0");
    }

    /// <summary>How long a request may go without receiving anything before it counts as a dropped connection.</summary>
    internal TimeSpan StallTimeout { get; init; } = TimeSpan.FromSeconds(30);

    /// <summary>Published program releases; drafts, prereleases and other tags are left out.</summary>
    public async Task<IReadOnlyList<GitHubRelease>> GetReleasesAsync(CancellationToken cancellationToken = default)
    {
        var cache = await ReadCacheAsync(cancellationToken).ConfigureAwait(false);
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        timeout.CancelAfter(StallTimeout);
        try
        {
            using var request = new HttpRequestMessage(HttpMethod.Get, ReleasesApiUrl);
            request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/vnd.github+json"));
            if (cache is not null && EntityTagHeaderValue.TryParse(cache.ETag, out var etag)) request.Headers.IfNoneMatch.Add(etag);

            using var response = await SendAsync(request, timeout.Token).ConfigureAwait(false);
            if (response.StatusCode == HttpStatusCode.NotModified && cache is not null) return ParseReleases(cache.Body);
            ThrowIfUnsuccessful(response);

            string body = await response.Content.ReadAsStringAsync(timeout.Token).ConfigureAwait(false);
            var releases = ParseReleases(body);
            if (response.Headers.ETag is { } newTag)
                await WriteCacheAsync(new ReleaseCache(newTag.ToString(), body), cancellationToken).ConfigureAwait(false);
            return releases;
        }
        catch (Exception exception) when (IsConnectionFailure(exception, cancellationToken))
        {
            throw new UpdateException(UpdateError.Network, $"GitHub could not be reached: {exception.Message}", exception);
        }
    }

    /// <summary>
    /// Downloads an asset into <paramref name="destination"/>, continuing from whatever that file already holds.
    /// On failure or cancellation the received part is kept, so calling again resumes it.
    /// </summary>
    public async Task DownloadAsync(
        GitHubAsset asset,
        string destination,
        IProgress<long>? progress = null,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(asset);
        if (!IsAllowedUri(asset.DownloadUrl))
            throw new UpdateException(UpdateError.Server, "The release asset URL is not an approved GitHub URL.");

        long existing = File.Exists(destination) ? new FileInfo(destination).Length : 0;
        if (asset.Size > 0 && existing == asset.Size) return;
        if (asset.Size > 0 && existing > asset.Size) existing = 0;

        using var stall = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        stall.CancelAfter(StallTimeout);
        try
        {
            using var request = new HttpRequestMessage(HttpMethod.Get, asset.DownloadUrl);
            if (existing > 0) request.Headers.Range = new RangeHeaderValue(existing, null);
            using var response = await SendAsync(request, stall.Token).ConfigureAwait(false);
            if (response.StatusCode == HttpStatusCode.RequestedRangeNotSatisfiable)
            {
                File.Delete(destination);
                throw new UpdateException(UpdateError.Network, "The partial download no longer matches the published package.");
            }
            ThrowIfUnsuccessful(response);

            bool resumed = response.StatusCode == HttpStatusCode.PartialContent
                && response.Content.Headers.ContentRange?.From == existing;
            if (response.StatusCode == HttpStatusCode.PartialContent && !resumed)
            {
                File.Delete(destination);
                throw new UpdateException(UpdateError.Network, "The server resumed the download at the wrong position.");
            }

            long total = resumed ? existing : 0;
            await using (var input = await response.Content.ReadAsStreamAsync(stall.Token).ConfigureAwait(false))
            await using (var output = new FileStream(destination, resumed ? FileMode.Append : FileMode.Create, FileAccess.Write,
                             FileShare.None, BufferSize, FileOptions.Asynchronous | FileOptions.SequentialScan))
            {
                var buffer = new byte[BufferSize];
                progress?.Report(total);
                while (true)
                {
                    stall.CancelAfter(StallTimeout);
                    int read = await input.ReadAsync(buffer, stall.Token).ConfigureAwait(false);
                    if (read == 0) break;
                    await WriteAsync(output, buffer.AsMemory(0, read), cancellationToken).ConfigureAwait(false);
                    total += read;
                    progress?.Report(total);
                }
            }
            if (total < asset.Size)
                throw new UpdateException(UpdateError.Network, $"The connection closed after {total} of {asset.Size} bytes.");
        }
        catch (Exception exception) when (IsConnectionFailure(exception, cancellationToken))
        {
            throw new UpdateException(UpdateError.Network, $"The download was interrupted: {exception.Message}", exception);
        }
    }

    internal static bool IsAllowedUri(string value) =>
        Uri.TryCreate(value, UriKind.Absolute, out var uri) && IsAllowedUri(uri);

    private static bool IsAllowedUri(Uri uri) =>
        uri.Scheme == Uri.UriSchemeHttps && AllowedHosts.Contains(uri.Host);

    private async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
    {
        Uri uri = request.RequestUri!;
        for (int redirects = 0; ; redirects++)
        {
            using var current = new HttpRequestMessage(request.Method, uri);
            foreach (var header in request.Headers) current.Headers.TryAddWithoutValidation(header.Key, header.Value);
            var response = await _http.SendAsync(current, HttpCompletionOption.ResponseHeadersRead, cancellationToken).ConfigureAwait(false);
            if ((int)response.StatusCode is < 300 or >= 400 || response.StatusCode == HttpStatusCode.NotModified) return response;

            Uri? target = response.Headers.Location is { } location ? new Uri(uri, location) : null;
            response.Dispose();
            if (target is null || !IsAllowedUri(target))
                throw new UpdateException(UpdateError.Server, "GitHub redirected the request to an unapproved host.");
            if (redirects == MaxRedirects) throw new UpdateException(UpdateError.Server, "GitHub redirected the request too many times.");
            uri = target;
        }
    }

    private static void ThrowIfUnsuccessful(HttpResponseMessage response)
    {
        if (response.IsSuccessStatusCode) return;
        bool limited = response.StatusCode == HttpStatusCode.TooManyRequests
            || (response.StatusCode == HttpStatusCode.Forbidden && HeaderValue(response, "X-RateLimit-Remaining") == "0");
        if (limited)
        {
            DateTimeOffset? retryAt = long.TryParse(HeaderValue(response, "X-RateLimit-Reset"), NumberStyles.None,
                CultureInfo.InvariantCulture, out long reset) && reset is > 0 and < 253_402_300_800
                ? DateTimeOffset.FromUnixTimeSeconds(reset)
                : null;
            throw new UpdateException(UpdateError.RateLimited, "GitHub's request limit for this network is used up.") { RetryAt = retryAt };
        }
        // 5xx is worth retrying; anything else will not change by itself.
        throw new UpdateException((int)response.StatusCode >= 500 ? UpdateError.Network : UpdateError.Server,
            $"GitHub answered with HTTP {(int)response.StatusCode}.");
    }

    private static string? HeaderValue(HttpResponseMessage response, string name) =>
        response.Headers.TryGetValues(name, out var values) ? values.FirstOrDefault() : null;

    private static bool IsConnectionFailure(Exception exception, CancellationToken callerToken) =>
        exception is HttpRequestException or IOException
        || (exception is OperationCanceledException && !callerToken.IsCancellationRequested);

    private static async Task WriteAsync(FileStream output, ReadOnlyMemory<byte> bytes, CancellationToken cancellationToken)
    {
        try { await output.WriteAsync(bytes, cancellationToken).ConfigureAwait(false); }
        catch (IOException exception) { throw UpdateStorage.Translate(exception); }
    }

    private static List<GitHubRelease> ParseReleases(string body)
    {
        try
        {
            using var document = JsonDocument.Parse(body);
            var releases = new List<GitHubRelease>();
            foreach (var item in document.RootElement.EnumerateArray())
            {
                string tag = GetString(item, "tag_name");
                if (item.GetProperty("draft").GetBoolean() || item.GetProperty("prerelease").GetBoolean()
                    || !tag.StartsWith('v') || !SemVersion.TryParse(tag, out _)) continue;
                var assets = new List<GitHubAsset>();
                foreach (var asset in item.GetProperty("assets").EnumerateArray())
                {
                    string name = GetString(asset, "name");
                    string url = GetString(asset, "browser_download_url");
                    if (name.Length > 0 && IsAllowedUri(url))
                        assets.Add(new GitHubAsset(name, url, asset.GetProperty("size").GetInt64(), GetString(asset, "digest")));
                }
                releases.Add(new GitHubRelease(tag, assets, GetString(item, "html_url"), GetString(item, "body")));
            }
            return releases;
        }
        catch (Exception exception) when (exception is JsonException or KeyNotFoundException or InvalidOperationException or FormatException)
        {
            throw new UpdateException(UpdateError.Server, $"GitHub's release list could not be read: {exception.Message}", exception);
        }
    }

    private static string GetString(JsonElement element, string name) =>
        element.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.String ? value.GetString()! : string.Empty;

    private async Task<ReleaseCache?> ReadCacheAsync(CancellationToken cancellationToken)
    {
        if (_cachePath is null || !File.Exists(_cachePath)) return null;
        try
        {
            var cache = JsonSerializer.Deserialize<ReleaseCache>(await File.ReadAllTextAsync(_cachePath, cancellationToken).ConfigureAwait(false));
            if (cache is not { ETag.Length: > 0, Body.Length: > 0 }) return null;
            ParseReleases(cache.Body);
            return cache;
        }
        // A damaged cache only costs one full request.
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException or UpdateException) { return null; }
    }

    private async Task WriteCacheAsync(ReleaseCache cache, CancellationToken cancellationToken)
    {
        if (_cachePath is null) return;
        try { await UpdateStorage.WriteAtomicallyAsync(_cachePath, JsonSerializer.Serialize(cache), cancellationToken).ConfigureAwait(false); }
        catch (UpdateException) { }
    }
}
