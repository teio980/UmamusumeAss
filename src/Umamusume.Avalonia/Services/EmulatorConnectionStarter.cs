using Umamusume.AppCore.Models;
using Umamusume.AppCore.Platform;
using Umamusume.AppCore.Services;

namespace Umamusume.Avalonia.Services;

internal sealed record EmulatorConnectionOptions(
    string AdbPath,
    string Address,
    string Profile,
    bool AutoStart,
    string EmulatorPath,
    int MaxWaitSeconds);

/// <summary>
/// Connects to the configured device and, when allowed, launches the emulator
/// and waits until Android has finished booting. Shared by the task queue and
/// the Connect button in Settings.
/// </summary>
internal sealed class EmulatorConnectionStarter(
    IUmaAutomationService automation,
    ILocalizationService localization,
    IAdbRunner? adb = null,
    Action<string>? launch = null,
    TimeSpan? pollInterval = null)
{
    /// <summary>A cold emulator start needs far more than the few seconds older settings stored.</summary>
    public const int MinWaitSeconds = 120;
    private const int MaxConnectAttempts = 3;

    private readonly IAdbRunner _adb = adb ?? new AdbRunner(TimeSpan.FromSeconds(10));
    private readonly Action<string> _launch = launch ?? (path => DesktopActions.StartEmulator(path, localization));
    private readonly TimeSpan _pollInterval = pollInterval ?? TimeSpan.FromSeconds(1.5);

    /// <returns>Null when connected; otherwise the reason to show the user.</returns>
    public async Task<string?> ConnectAsync(
        EmulatorConnectionOptions options,
        Action<string>? report = null,
        CancellationToken cancellationToken = default)
    {
        if (await TryConnectAsync(options, cancellationToken))
            return null;
        if (!options.AutoStart)
            return ConnectionError();

        try
        {
            var path = PlatformPaths.FindEmulatorApplication(options.EmulatorPath);
            await Task.Run(() => _launch(path), cancellationToken);
        }
        catch (Exception exception) when (exception is not OperationCanceledException)
        {
            return UiText.Get(localization,
                $"无法启动模拟器：{exception.Message}",
                $"Could not start the emulator: {exception.Message}");
        }

        var wait = Math.Clamp(options.MaxWaitSeconds, MinWaitSeconds, ConnectionSettings.MaxAutoStartEmulatorWaitSeconds);
        report?.Invoke(UiText.Get(localization,
            $"正在等待模拟器启动（最长 {wait} 秒）…",
            $"Waiting for the emulator to start (up to {wait} seconds)..."));

        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        timeout.CancelAfter(TimeSpan.FromSeconds(wait));
        try
        {
            for (var attempt = 0; attempt < MaxConnectAttempts; attempt++)
            {
                while (!await IsBootedAsync(options, timeout.Token))
                    await Task.Delay(_pollInterval, timeout.Token);

                report?.Invoke(UiText.Get(localization, "正在连接设备…", "Connecting to the device..."));
                if (await TryConnectAsync(options, cancellationToken))
                    return null;
                await Task.Delay(_pollInterval, timeout.Token);
            }
        }
        catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
        {
            return UiText.Get(localization,
                $"模拟器在 {wait} 秒内没有就绪，请检查设备地址（{options.Address}）以及模拟器的 ADB 开关。",
                $"The emulator was not ready within {wait} seconds. Check the device address ({options.Address}) and the emulator's ADB setting.");
        }

        return ConnectionError();
    }

    private async Task<bool> TryConnectAsync(EmulatorConnectionOptions options, CancellationToken cancellationToken)
    {
        var connected = await automation.ConnectAsync(options.AdbPath, options.Address, options.Profile, cancellationToken);
        // The service reports cancellation as an ordinary failure; never launch an emulator after Stop.
        cancellationToken.ThrowIfCancellationRequested();
        return connected && automation.IsConnected;
    }

    private async Task<bool> IsBootedAsync(EmulatorConnectionOptions options, CancellationToken cancellationToken)
    {
        if (options.Address.Contains(':'))
            await _adb.ConnectAsync(options.AdbPath, options.Address, cancellationToken);
        var result = await _adb.RunAsync(options.AdbPath,
            ["-s", options.Address, "shell", "getprop", "sys.boot_completed"], cancellationToken);
        cancellationToken.ThrowIfCancellationRequested();
        if (result.Success)
            return result.Stdout.Trim() == "1";
        // ADB can keep a stale "offline" transport from the early boot phase; drop it so the next poll reconnects.
        if (options.Address.Contains(':') && result.Stderr.Contains("offline", StringComparison.OrdinalIgnoreCase))
            await _adb.RunAsync(options.AdbPath, ["disconnect", options.Address], cancellationToken);
        return false;
    }

    private string ConnectionError() => string.IsNullOrWhiteSpace(automation.CurrentStatus)
        ? UiText.Get(localization, "无法连接已配置的设备。", "The configured device could not be connected.")
        : automation.CurrentStatus;
}
