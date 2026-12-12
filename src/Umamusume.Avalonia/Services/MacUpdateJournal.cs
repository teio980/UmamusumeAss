using System.Text.Json;
using Umamusume.UpdateCore;

namespace Umamusume.Avalonia.Services;

/// <summary>How the last installation ended.</summary>
internal sealed record MacUpdateOutcome(string Version, bool Succeeded, string? Error, MacUpdateJournal Journal);

/// <summary>The app's view of the journal.json that the install helper keeps next to a staged update.</summary>
internal sealed record MacUpdateJournal(
    string OperationId,
    string Nonce,
    string Stage,
    string AppPath,
    string CandidatePath,
    string TargetVersion,
    string OldVersion)
{
    private const string FileName = "journal.json";
    private sealed record HelperResult(string? OperationId, string? Nonce, string? Error);

    /// <summary>Set by <see cref="Read"/> from the journal's location, never from its content.</summary>
    private string _operationRoot = string.Empty;
    public string GetOperationRoot() => _operationRoot;

    /// <summary>
    /// True when the bundles were swapped but the new version was never confirmed. The operation then still holds the
    /// helper needed to restore the previous version.
    /// </summary>
    public bool NeedsRecovery() => Stage is "swapping" or "swapped" or "health-check"
        && Path.GetDirectoryName(CandidatePath) == MacAppBundle.GetCandidateRoot(AppPath)
        && MacAppBundle.ReadVersion(CandidatePath) == OldVersion
        && MacAppBundle.ReadVersion(AppPath) == TargetVersion;

    /// <summary>Reads an operation's journal; null when it has none.</summary>
    /// <exception cref="InvalidDataException">There is a journal but it cannot be understood.</exception>
    public static MacUpdateJournal? Read(string operationRoot)
    {
        string path = Path.Combine(operationRoot, FileName);
        if (UpdateStorage.IsLink(path)) throw new InvalidDataException("The update journal is a link.");
        if (!File.Exists(path)) return null;
        try
        {
            var journal = JsonSerializer.Deserialize<MacUpdateJournal>(File.ReadAllText(path));
            if (journal is not { Nonce.Length: 64, Stage: not null, AppPath: not null, CandidatePath: not null, TargetVersion: not null, OldVersion: not null }
                || journal.OperationId != Path.GetFileName(operationRoot))
                throw new InvalidDataException("The update journal is incomplete.");
            journal._operationRoot = operationRoot;
            return journal;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException)
        {
            throw new InvalidDataException($"The update journal cannot be read: {exception.Message}", exception);
        }
    }

    public static IEnumerable<MacUpdateJournal> ReadAll(UpdatePackageStore store, string appPath)
    {
        foreach (string operationRoot in store.EnumerateOperations())
        {
            MacUpdateJournal? journal;
            try { journal = Read(operationRoot); }
            catch (InvalidDataException) { continue; }
            if (journal?.AppPath == appPath) yield return journal;
        }
    }

    public static MacUpdateOutcome? FindOutcome(UpdatePackageStore store, string appPath, string currentVersion)
    {
        foreach (var journal in ReadAll(store, appPath))
        {
            if (journal.Stage == "healthy" && journal.TargetVersion == currentVersion) return new(currentVersion, true, null, journal);
            if (journal.Stage == "rolled-back" && journal.OldVersion == currentVersion)
                return new(journal.TargetVersion, false, journal.ReadError(), journal);
        }
        return null;
    }

    /// <summary>Forgets the outcome, so that it is reported only once.</summary>
    public void Delete() => UpdateStorage.Delete(Path.Combine(_operationRoot, FileName));

    private string? ReadError()
    {
        try
        {
            var result = JsonSerializer.Deserialize<HelperResult>(File.ReadAllText(Path.Combine(_operationRoot, "result.json")));
            return result?.OperationId == OperationId && result.Nonce == Nonce ? result.Error : null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException) { return null; }
    }
}
