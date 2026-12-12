using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Threading;
using Umamusume.CoreBridge;
using Umamusume.UpdateCore;
using ActivityKind = UmamusumeWpfGui.Models.ActivityKind;

namespace UmamusumeWpfGui.Services.Update;

/// <summary>Hands a staged update to the native updater, which replaces the files once this process has ended.</summary>
public sealed class WindowsProgramInstaller(IActivityRegistry activities, IUmaService uma, string appDataRoot) : IUpdateInstaller
{
    private const string UpdaterFileName = "UmamusumeAss.Updater.exe";

    // Read by src/UmamusumeAssUpdater/main.cpp.
    private static readonly JsonSerializerOptions PlanJsonOptions = new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase };
    internal sealed record Plan(
        int SchemaVersion, string OperationId, string Version, string InstallRoot, string StagingRoot, string BackupRoot, string LocalInventoryPath);

    public async Task InstallAsync(StagedUpdate staged, IProgress<UpdateProgress> progress, CancellationToken cancellationToken)
    {
        ArgumentNullException.ThrowIfNull(staged);
        ArgumentNullException.ThrowIfNull(progress);
        var application = Application.Current ?? throw new InvalidOperationException("The WPF application is unavailable.");
        string installRoot = Path.GetFullPath(AppContext.BaseDirectory);
        EnsureWritable(installRoot);

        progress.Report(new UpdateProgress(UpdateStage.WaitingForIdle));
        await activities.WaitForIdleAsync(cancellationToken).ConfigureAwait(false);
        using var lease = activities.Acquire(ActivityKind.Shutdown);

        // The updater only runs after this process has ended, so problems have to be found before that.
        progress.Report(new UpdateProgress(UpdateStage.PreparingInstall));
        if (!await Task.Run(() => UpdatePackageStore.IsIntact(staged), cancellationToken).ConfigureAwait(false))
            throw new UpdateException(UpdateError.Corrupt, "The extracted update no longer matches its file inventory.");

        string planPath = Path.Combine(staged.OperationRoot, "plan.json");
        string statusPath = Path.Combine(staged.OperationRoot, "status.txt");
        string backupRoot = Path.Combine(staged.OperationRoot, "backup");
        await File.WriteAllTextAsync(planPath, SerializePlan(new Plan(
            2, staged.OperationId, staged.Version, installRoot, staged.PayloadRoot, backupRoot, staged.InventoryPath)), cancellationToken).ConfigureAwait(false);
        await File.WriteAllTextAsync(statusPath, "starting\n", cancellationToken).ConfigureAwait(false);

        string source = new[] { staged.PayloadRoot, installRoot }.Select(root => Path.Combine(root, UpdaterFileName)).FirstOrDefault(File.Exists)
            ?? throw new FileNotFoundException("The update package does not contain its updater.");
        string updaterPath = Path.Combine(appDataRoot, "updater", UpdaterFileName);
        Directory.CreateDirectory(Path.GetDirectoryName(updaterPath)!);
        File.Copy(source, updaterPath, overwrite: true);
        cancellationToken.ThrowIfCancellationRequested();

        // From here on nothing can be canceled.
        progress.Report(new UpdateProgress(UpdateStage.Restarting));
        using var updater = Process.Start(new ProcessStartInfo(updaterPath,
        [
            "--parent-pid", Environment.ProcessId.ToString(CultureInfo.InvariantCulture),
            "--install-root", installRoot,
            "--staging-root", staged.PayloadRoot,
            "--backup-root", backupRoot,
            "--plan", planPath,
            "--status", statusPath,
            "--operation-id", staged.OperationId,
        ])
        {
            WorkingDirectory = installRoot,
            UseShellExecute = false,
            CreateNoWindow = true,
        }) ?? throw new InvalidOperationException("The updater could not be started.");
        try
        {
            await uma.DisposeAsync().ConfigureAwait(false);
            await application.Dispatcher.InvokeAsync(application.Shutdown, DispatcherPriority.Send, CancellationToken.None).Task.ConfigureAwait(false);
        }
        catch
        {
            if (!updater.HasExited) updater.Kill();
            throw;
        }
    }

    internal static string SerializePlan(Plan plan) => JsonSerializer.Serialize(plan, PlanJsonOptions);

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
