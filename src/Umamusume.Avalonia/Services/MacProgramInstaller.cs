using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json;
using Umamusume.AppCore.Services;
using Umamusume.UpdateCore;

namespace Umamusume.Avalonia.Services;

/// <summary>
/// Prepares a staged update with the install helper and then closes the application. The helper checks and copies the
/// new bundle while the app still runs, so everything up to the actual restart can be canceled.
/// </summary>
public sealed class MacProgramInstaller(IUmaAutomationService automation, string appPath) : IUpdateInstaller
{
    private static readonly TimeSpan StartTimeout = TimeSpan.FromSeconds(10);
    private static readonly TimeSpan PrepareTimeout = TimeSpan.FromMinutes(5);

    public Task InstallAsync(StagedUpdate staged, IProgress<UpdateProgress> progress, CancellationToken cancellationToken)
    {
        ArgumentNullException.ThrowIfNull(staged);
        EnsureWritable(Path.GetDirectoryName(appPath)!);
        progress.Report(new UpdateProgress(UpdateStage.WaitingForIdle));
        return automation.RunMaintenanceWhenIdleAsync(async token =>
        {
            progress.Report(new UpdateProgress(UpdateStage.PreparingInstall));
            await Task.Run(() => RunHelperAsync(staged, progress, token), token).ConfigureAwait(false);
            return true;
        }, cancellationToken);
    }

    private async Task RunHelperAsync(StagedUpdate staged, IProgress<UpdateProgress> progress, CancellationToken cancellationToken)
    {
        string root = staged.OperationRoot;
        string nonce = Convert.ToHexString(RandomNumberGenerator.GetBytes(32));
        using var helper = MacUpdateHelper.Start(MacUpdateHelper.CopyFromPayload(staged), root,
            "--install", MacUpdateHelper.ProcessId, appPath, staged.PayloadRoot, staged.PackagePath, staged.InventoryPath, root, staged.OperationId, nonce);
        bool handedOver = false;
        try
        {
            await WaitForAsync("helper-started.json", "Started", StartTimeout).ConfigureAwait(false);
            await WaitForAsync("ready.json", "Ready", PrepareTimeout).ConfigureAwait(false);
            cancellationToken.ThrowIfCancellationRequested();
            progress.Report(new UpdateProgress(UpdateStage.Restarting));
            await MacAppLifecycle.RequestUpdateShutdownAsync().ConfigureAwait(false);
            handedOver = true;
        }
        finally
        {
            if (!handedOver) await StopAsync(helper).ConfigureAwait(false);
        }

        async Task WaitForAsync(string fileName, string flag, TimeSpan timeout)
        {
            var elapsed = Stopwatch.StartNew();
            while (!await HasFlagAsync(Path.Combine(root, fileName), flag, staged.OperationId, nonce, cancellationToken).ConfigureAwait(false))
            {
                await ThrowIfHelperFailedAsync(Path.Combine(root, "result.json"), staged.OperationId, nonce, cancellationToken).ConfigureAwait(false);
                if (helper.HasExited) throw new IOException($"The install helper exited with code {helper.ExitCode}.");
                if (elapsed.Elapsed > timeout) throw new TimeoutException($"The install helper did not respond within {timeout.TotalSeconds:0} seconds.");
                await Task.Delay(100, cancellationToken).ConfigureAwait(false);
            }
        }
    }

    /// <summary>Stops a helper that was not handed control yet. It has not touched the installed app, only prepared a copy.</summary>
    private async Task StopAsync(Process helper)
    {
        try
        {
            if (!helper.HasExited) helper.Kill(entireProcessTree: true);
            await helper.WaitForExitAsync().WaitAsync(StartTimeout).ConfigureAwait(false);
            UpdateStorage.Delete(MacAppBundle.GetCandidateRoot(appPath));
        }
        // What is left behind is removed by the next cache cleanup or installation.
        catch (Exception exception) when (exception is InvalidOperationException or TimeoutException or IOException
                                           or UnauthorizedAccessException or System.ComponentModel.Win32Exception) { }
    }

    private static async Task<bool> HasFlagAsync(string path, string flag, string operationId, string nonce, CancellationToken cancellationToken) =>
        await ReadMessageAsync(path, operationId, nonce, cancellationToken).ConfigureAwait(false) is { } message
        && message.TryGetProperty(flag, out var value) && value.ValueKind == JsonValueKind.True;

    internal static async Task ThrowIfHelperFailedAsync(string resultPath, string operationId, string nonce, CancellationToken cancellationToken)
    {
        if (await ReadMessageAsync(resultPath, operationId, nonce, cancellationToken).ConfigureAwait(false) is not { } message) return;
        throw new IOException(message.TryGetProperty("Error", out var error) && error.ValueKind == JsonValueKind.String
            ? error.GetString()
            : "The install helper could not prepare the update.");
    }

    /// <summary>Reads a helper message; files left by an earlier attempt carry another nonce and are ignored.</summary>
    private static async Task<JsonElement?> ReadMessageAsync(string path, string operationId, string nonce, CancellationToken cancellationToken)
    {
        if (!File.Exists(path)) return null;
        try
        {
            using var document = JsonDocument.Parse(await File.ReadAllBytesAsync(path, cancellationToken).ConfigureAwait(false));
            var root = document.RootElement;
            return root.TryGetProperty("OperationId", out var id) && id.ValueEquals(operationId)
                && root.TryGetProperty("Nonce", out var value) && value.ValueEquals(nonce) ? root.Clone() : null;
        }
        catch (Exception exception) when (exception is IOException or JsonException or InvalidOperationException) { return null; }
    }

    private static void EnsureWritable(string directory)
    {
        string probe = Path.Combine(directory, ".uma-update-check-" + Guid.NewGuid().ToString("N"));
        try
        {
            File.Create(probe).Dispose();
            File.Delete(probe);
        }
        catch (Exception exception) when (exception is UnauthorizedAccessException or IOException)
        {
            throw new UpdateException(UpdateError.InstallLocation, exception.Message, exception);
        }
    }
}
