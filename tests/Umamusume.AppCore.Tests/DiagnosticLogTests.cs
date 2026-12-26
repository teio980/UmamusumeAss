using Umamusume.AppCore.Models;
using Umamusume.AppCore.Services;
using Umamusume.CoreBridge;
using Xunit;

namespace Umamusume.AppCore.Tests;

public sealed class DiagnosticLogTests : IDisposable
{
    private readonly string _directory = Directory.CreateTempSubdirectory().FullName;

    [Fact]
    public async Task ScreenshotLogIncludesContextAndFollowingFailure()
    {
        var path = Path.Combine(_directory, "latest.log");
        var logger = new LogService(path);
        var folder = Directory.CreateDirectory(Path.Combine(_directory, "screenshots"));
        var image = Path.Combine(folder.FullName, "uma-error-123-mail.png");
        File.WriteAllBytes(image, []);
        var fake = new FakeUmaService();
        fake.QueueRunHandler = (_, _) =>
        {
            fake.Emit(new TaskStartedEvent(44, 1, 900, "mail-collection", 0, 1));
            fake.Emit(new RuntimeDiagnosticEvent(44, 2, "mail-collection", RuntimeDiagnosticLevel.Information,
                "Error screenshot: " + image, 900));
            fake.Emit(new RuntimeDiagnosticEvent(44, 3, "mail-collection", RuntimeDiagnosticLevel.Error,
                "Recognition failed", 900));
            fake.Emit(new TaskFailedEvent(44, 4, 900, "mail-collection", ConnectionErrorCode.CommandFailed, "failed"));
            return Task.FromResult(new QueueRunResult(false, 0, 1, 0, 1, ConnectionErrorCode.CommandFailed, "failed"));
        };
        var automation = new UmaAutomationService(logger, new ConnectionStateService(), fake);
        logger.Log("进入商店");
        await automation.RunTaskQueueAsync([new UmaTaskRequest("mail-collection")]);
        var incident = File.ReadAllText(Path.ChangeExtension(image, ".log"));
        Assert.Contains("进入商店", incident);
        Assert.Contains(image, incident);
        Assert.Contains("[ERROR] [mail-collection] Recognition failed", incident);
        Assert.Contains(incident, File.ReadAllText(path));
        new LogService(path).Log("Restart");
        Assert.Contains("进入商店", File.ReadAllText(path));
        Assert.DoesNotContain("Restart", File.ReadAllText(Path.ChangeExtension(image, ".log")));
    }

    [Fact]
    public void RotatesAndRejectsScreenshotPathsOutsideTheScreenshotDirectory()
    {
        var path = Path.Combine(_directory, "latest.log");
        var image = Path.Combine(_directory, "uma-error-other.png");
        File.WriteAllBytes(image, []);
        using (var stream = File.Create(path)) stream.SetLength(5 * 1024 * 1024);
        var logger = new LogService(path);
        logger.Log("new entry", screenshotPath: image);
        Assert.True(File.Exists(Path.Combine(_directory, "previous.log")));
        Assert.Contains("new entry", File.ReadAllText(path));
        Assert.False(File.Exists(Path.ChangeExtension(image, ".log")));
        var blocked = new LogService(Path.Combine(path, "invalid.log"));
        blocked.Log("still visible", LogEntryKind.Error);
        Assert.Equal("still visible", Assert.Single(blocked.Entries).Message);
    }

    public void Dispose() => Directory.Delete(_directory, recursive: true);
}
