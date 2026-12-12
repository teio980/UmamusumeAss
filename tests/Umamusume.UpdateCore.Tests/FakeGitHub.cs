using System.IO;
using System.IO.Compression;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace Umamusume.UpdateCore.Tests;

/// <summary>An in-memory GitHub with releases, ETags, range requests and injectable failures.</summary>
internal sealed class FakeGitHub : HttpMessageHandler
{
    private readonly List<object> _releases = [];
    private readonly Dictionary<string, byte[]> _packages = [];

    public List<HttpRequestMessage> ApiRequests { get; } = [];
    public List<HttpRequestMessage> DownloadRequests { get; } = [];
    public string ETag { get; set; } = "\"one\"";
    /// <summary>Answers the next request of either kind instead of the normal response.</summary>
    public Queue<Func<HttpRequestMessage, HttpResponseMessage>> Overrides { get; } = new();

    public GitHubReleaseClient CreateClient(string? cacheDirectory = null) =>
        new(new HttpClient(this, disposeHandler: false), cacheDirectory) { StallTimeout = TimeSpan.FromSeconds(5) };

    public UpdatePackageStore CreateStore(string root) => new(CreateClient(), root) { RetryDelay = _ => TimeSpan.Zero };

    public UpdateRelease AddRelease(string version, string platform = UpdatePlatform.MacOS, byte[]? package = null,
        string? digest = null, bool draft = false, bool prerelease = false, bool omitDigest = false, string? tag = null)
    {
        package ??= CreatePackage(version);
        tag ??= "v" + version;
        string name = UpdatePlatform.GetPackageName(platform, version);
        string url = $"https://github.com/teio980/UmamusumeAss/releases/download/{tag}/{name}";
        digest ??= "sha256:" + Convert.ToHexStringLower(SHA256.HashData(package));
        if (omitDigest) digest = null;
        string page = $"https://github.com/teio980/UmamusumeAss/releases/tag/{tag}";
        _packages[url] = package;
        _releases.Add(new
        {
            tag_name = tag, draft, prerelease, html_url = page, body = "Notes for " + version,
            assets = new[] { new { name, browser_download_url = url, size = package.LongLength, digest } },
        });
        return new UpdateRelease(version, tag, platform, new GitHubAsset(name, url, package.LongLength, digest),
            Sha256Hash.ParseGitHubDigest(digest), page, "Notes for " + version);
    }

    public static byte[] CreatePackage(string version, Action<ZipArchive>? customize = null)
    {
        using var stream = new MemoryStream();
        using (var archive = new ZipArchive(stream, ZipArchiveMode.Create, leaveOpen: true))
        {
            AddEntry(archive, "UmamusumeAss.app/Contents/Resources/version.txt", version);
            AddEntry(archive, "UmamusumeAss.app/Contents/MacOS/app", "program " + version);
            customize?.Invoke(archive);
        }
        return stream.ToArray();
    }

    public static void AddEntry(ZipArchive archive, string path, string content)
    {
        using var stream = archive.CreateEntry(path).Open();
        stream.Write(Encoding.UTF8.GetBytes(content));
    }

    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
    {
        bool api = request.RequestUri!.Host == "api.github.com";
        (api ? ApiRequests : DownloadRequests).Add(request);
        if (Overrides.TryDequeue(out var respond)) return Task.FromResult(respond(request));
        return Task.FromResult(api ? RespondToApi(request) : RespondToDownload(request));
    }

    private HttpResponseMessage RespondToApi(HttpRequestMessage request)
    {
        if (request.Headers.IfNoneMatch.Any(tag => tag.Tag == ETag)) return new HttpResponseMessage(HttpStatusCode.NotModified);
        var response = new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent(JsonSerializer.Serialize(_releases)) };
        response.Headers.ETag = new EntityTagHeaderValue(ETag);
        return response;
    }

    private HttpResponseMessage RespondToDownload(HttpRequestMessage request)
    {
        byte[] package = _packages[request.RequestUri!.AbsoluteUri];
        long from = request.Headers.Range?.Ranges.Single().From ?? 0;
        if (from == 0) return new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(package) };
        if (from >= package.Length) return new HttpResponseMessage(HttpStatusCode.RequestedRangeNotSatisfiable);
        var response = new HttpResponseMessage(HttpStatusCode.PartialContent) { Content = new ByteArrayContent(package[(int)from..]) };
        response.Content.Headers.ContentRange = new ContentRangeHeaderValue(from, package.Length - 1, package.Length);
        return response;
    }

    /// <summary>Sends the first bytes and then behaves like <paramref name="then"/>.</summary>
    public static Func<HttpRequestMessage, HttpResponseMessage> Partial(byte[] package, int count, Func<CancellationToken, Task<int>> then) =>
        _ => new HttpResponseMessage(HttpStatusCode.OK) { Content = new StreamContent(new PartialStream(package[..count], then)) };

    private sealed class PartialStream(byte[] bytes, Func<CancellationToken, Task<int>> then) : MemoryStream(bytes)
    {
        public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default) =>
            Position < Length ? base.ReadAsync(buffer, cancellationToken) : new ValueTask<int>(then(cancellationToken));
    }
}

internal sealed class TemporaryDirectory : IDisposable
{
    public string Root { get; } = Directory.CreateTempSubdirectory("uma-update-test-").FullName;
    public string Combine(params string[] parts) => Path.Combine([Root, .. parts]);
    public void Dispose() => Directory.Delete(Root, recursive: true);
}
