using System.Diagnostics;
using System.Globalization;
using System.Security.Cryptography;
using System.Text.Json;
using Umamusume.UpdateCore;

namespace Umamusume.Avalonia.Services;

/// <summary>The install helper shipped inside every app bundle. It always runs from the new version's package.</summary>
internal static class MacUpdateHelper
{
    private const string FileName = "Umamusume.MacUpdater";
    private const string PackagedPath = "UmamusumeAss.app/Contents/Helpers/" + FileName;

    public static string ProcessId => Environment.ProcessId.ToString(CultureInfo.InvariantCulture);

    /// <summary>Copies the helper out of the payload, so it keeps running while the bundles are swapped.</summary>
    public static string CopyFromPayload(StagedUpdate staged)
    {
        string source = Path.Combine(staged.PayloadRoot, PackagedPath);
        string destination = Path.Combine(staged.OperationRoot, FileName);
        File.Copy(source, destination, overwrite: true);
        if (!OperatingSystem.IsWindows()) File.SetUnixFileMode(destination, File.GetUnixFileMode(source));
        return Verify(staged.OperationRoot, staged.Version);
    }

    /// <summary>Returns the copied helper's path after checking it against the operation's file inventory.</summary>
    public static string Verify(string operationRoot, string version)
    {
        var inventory = ReadInventory(Path.Combine(operationRoot, UpdatePackageStore.InventoryFileName));
        if (inventory.SchemaVersion != LocalFileInventory.CurrentSchemaVersion || inventory.Platform != UpdatePlatform.MacOS || inventory.Version != version)
            throw new InvalidDataException("The staged file inventory does not describe the expected macOS update.");
        var entry = inventory.Files.SingleOrDefault(file => file.Path == PackagedPath)
            ?? throw new InvalidDataException("The update package does not contain its install helper.");
        string path = Path.Combine(operationRoot, FileName);
        if (!File.Exists(path) || new FileInfo(path).Length != entry.Size
            || !Sha256Hash.OfFile(path).Equals(entry.Sha256, StringComparison.OrdinalIgnoreCase))
            throw new CryptographicException("The install helper does not match its file inventory.");
        return path;
    }

    public static Process Start(string helperPath, string workingDirectory, params string[] arguments) =>
        Process.Start(new ProcessStartInfo(helperPath, arguments) { UseShellExecute = false, WorkingDirectory = workingDirectory })
        ?? throw new IOException("The install helper could not be started.");

    private static LocalFileInventory ReadInventory(string path)
    {
        try
        {
            return JsonSerializer.Deserialize<LocalFileInventory>(File.ReadAllText(path))
                ?? throw new InvalidDataException("The staged file inventory is empty.");
        }
        catch (JsonException exception) { throw new InvalidDataException("The staged file inventory is invalid.", exception); }
    }
}
