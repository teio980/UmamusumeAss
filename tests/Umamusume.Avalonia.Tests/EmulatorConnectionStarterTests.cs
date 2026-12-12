using System.Reflection;
using Umamusume.AppCore.Platform;
using Umamusume.AppCore.Services;
using Umamusume.Avalonia.Services;
using Xunit;
using Xunit.Abstractions;

namespace Umamusume.Avalonia.Tests;

public sealed class EmulatorConnectionStarterTests(ITestOutputHelper output)
{
    private readonly List<string> _launched = [];
    private readonly FakeAdb _adb = new();
    private readonly IUmaAutomationService _automation = DispatchProxy.Create<IUmaAutomationService, AutomationProxy>();
    private AutomationProxy Proxy => (AutomationProxy)(object)_automation;

    [Fact]
    public async Task AlreadyConnectedDoesNotLaunch()
    {
        Proxy.Connect = () => true;
        Assert.Null(await Starter().ConnectAsync(Options()));
        Assert.Empty(_launched);
    }

    [Fact]
    public async Task DisabledAutoStartReturnsConnectionError()
    {
        Assert.Equal("refused", await Starter().ConnectAsync(Options(autoStart: false)));
        Assert.Empty(_launched);
    }

    [Fact]
    public async Task LaunchesAndWaitsUntilAndroidHasBooted()
    {
        _adb.PollsUntilBooted = 4;
        Proxy.Connect = () => _adb.IsBooted;
        Assert.Null(await Starter().ConnectAsync(Options()));
        Assert.Single(_launched);
        Assert.Equal(2, Proxy.Attempts); // initial try, then only after boot
    }

    [Fact]
    public async Task LaunchFailureIsReported()
    {
        var starter = new EmulatorConnectionStarter(_automation, new LocalizationService { CurrentLanguage = "en-US" },
            _adb, _ => throw new InvalidOperationException("broken"), TimeSpan.Zero);
        Assert.Contains("broken", await starter.ConnectAsync(Options()));
    }

    [Fact]
    public async Task CancelingTheFirstAttemptDoesNotLaunch()
    {
        using var cts = new CancellationTokenSource();
        Proxy.Connect = () => { cts.Cancel(); return false; };
        await Assert.ThrowsAnyAsync<OperationCanceledException>(() => Starter().ConnectAsync(Options(), null, cts.Token));
        Assert.Empty(_launched);
    }

    [Fact]
    public void MacBundlePathsResolveToTheApp()
    {
        if (!OperatingSystem.IsMacOS()) return;
        const string app = "/System/Applications/Calculator.app";
        Assert.Equal(app, PlatformPaths.FindEmulatorApplication(app + "/"));
        Assert.Equal(app, PlatformPaths.FindEmulatorApplication(app + "/Contents/MacOS/Calculator"));
    }

    /// <summary>Set UMA_LIVE_TEST=1 and quit the emulator first to exercise a real cold start.</summary>
    [Fact]
    public async Task LiveColdStart()
    {
        if (Environment.GetEnvironmentVariable("UMA_LIVE_TEST") != "1") return;
        var log = new LogService();
        log.LogReceived += entry => output.WriteLine($"{DateTime.Now:HH:mm:ss} {entry.Message}");
        await using var automation = new UmaAutomationService(log, new ConnectionStateService());
        var starter = new EmulatorConnectionStarter(automation, new LocalizationService { CurrentLanguage = "zh-CN" });
        var error = await starter.ConnectAsync(
            new EmulatorConnectionOptions(PlatformPaths.FindAdbExecutable(), "127.0.0.1:5555", "General", true, "", 5),
            message => output.WriteLine($"{DateTime.Now:HH:mm:ss} >> {message}"));
        Assert.Null(error);
    }

    private EmulatorConnectionStarter Starter() => new(_automation,
        new LocalizationService { CurrentLanguage = "en-US" }, _adb, _launched.Add, TimeSpan.Zero);

    private static EmulatorConnectionOptions Options(bool autoStart = true) =>
        new("adb", "127.0.0.1:5555", "General", autoStart, "", 5);

    private sealed class FakeAdb : IAdbRunner
    {
        private int _polls;
        public int PollsUntilBooted { get; set; } = 1;
        public bool IsBooted => _polls >= PollsUntilBooted;

        public Task<AdbRunResult> RunAsync(string adbPath, IReadOnlyList<string> arguments, CancellationToken cancellationToken = default)
        {
            _polls++;
            return Task.FromResult(new AdbRunResult(IsBooted ? "1\n" : "\n", "", 0, false, null));
        }

        public Task<IReadOnlyList<AdbDeviceInfo>> GetDevicesAsync(string adbPath, CancellationToken cancellationToken = default) =>
            Task.FromResult<IReadOnlyList<AdbDeviceInfo>>([]);

        public Task<AdbRunResult> ConnectAsync(string adbPath, string endpoint, CancellationToken cancellationToken = default) =>
            Task.FromResult(new AdbRunResult("", "", 0, false, null));
    }

    public class AutomationProxy : DispatchProxy
    {
        private bool _connected;
        public Func<bool> Connect { get; set; } = () => false;
        public int Attempts { get; private set; }

        protected override object? Invoke(MethodInfo? targetMethod, object?[]? args)
        {
            switch (targetMethod!.Name)
            {
                case "ConnectAsync":
                    Attempts++;
                    return Task.FromResult(_connected = Connect());
                case "get_IsConnected": return _connected;
                case "get_CurrentStatus": return "refused";
                default: throw new NotSupportedException(targetMethod.Name);
            }
        }
    }
}
