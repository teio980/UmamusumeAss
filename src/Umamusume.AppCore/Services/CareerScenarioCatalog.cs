using System.Text.Json;

namespace Umamusume.AppCore.Services;

/// <summary>A scenario shown on the game's Scenario Select page.</summary>
/// <param name="IsAvailable">True when its Career package (manifest) exists and is not marked
/// <c>"status": "development"</c>, so it can be run.</param>
public sealed record CareerScenario(string Id, string DisplayName, string ManifestPath, bool IsAvailable);

/// <summary>
/// Scenarios the Career task can choose. The list is read from the Scenario
/// Select definition (<c>career/entry/profile.json</c> scenarioSelection.scenarios),
/// the same list the entry flow uses to find the card. The chosen scenario is
/// stored only as the task's manifestPath: <c>resource/hachimi/&lt;id&gt;/manifest.json</c>.
/// </summary>
public static class CareerScenarioCatalog
{
    public const string DefaultScenarioId = "ura";
    public const string EntryProfilePath = "resource/hachimi/career/entry/profile.json";

    public static string ManifestPathFor(string scenarioId) => $"resource/hachimi/{scenarioId}/manifest.json";

    public static string DefaultManifestPath => ManifestPathFor(DefaultScenarioId);

    /// <summary>The scenario id a manifest path points at, or null for a custom path.</summary>
    public static string? ScenarioIdForManifest(string? manifestPath)
    {
        if (string.IsNullOrWhiteSpace(manifestPath)) return null;
        var parts = manifestPath.Replace('\\', '/').Split('/', StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length < 3 || !parts[^1].Equals("manifest.json", StringComparison.OrdinalIgnoreCase)
            || !parts[^3].Equals("hachimi", StringComparison.OrdinalIgnoreCase))
            return null;
        return parts[^2].ToLowerInvariant();
    }

    /// <param name="resolvePath">Turns a resource-relative path into a full path.</param>
    public static IReadOnlyList<CareerScenario> Load(Func<string, string> resolvePath)
    {
        ArgumentNullException.ThrowIfNull(resolvePath);
        var scenarios = new List<CareerScenario>();
        foreach (var (id, displayName) in ReadEntries(resolvePath))
        {
            if (scenarios.Any(item => item.Id == id)) continue;
            var manifest = ManifestPathFor(id);
            scenarios.Add(new CareerScenario(id, displayName, manifest, IsRunnable(resolvePath, manifest)));
        }
        if (!scenarios.Any(item => item.Id == DefaultScenarioId))
            scenarios.Insert(0, new CareerScenario(DefaultScenarioId, "URA Finale", DefaultManifestPath,
                IsRunnable(resolvePath, DefaultManifestPath)));
        return scenarios;
    }

    private static IEnumerable<(string Id, string DisplayName)> ReadEntries(Func<string, string> resolvePath)
    {
        JsonDocument document;
        try
        {
            document = JsonDocument.Parse(File.ReadAllText(resolvePath(EntryProfilePath)));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException
            or ArgumentException or NotSupportedException)
        {
            yield break;
        }
        using (document)
        {
            if (!document.RootElement.TryGetProperty("scenarioSelection", out var selection)
                || selection.ValueKind != JsonValueKind.Object
                || !selection.TryGetProperty("scenarios", out var list)
                || list.ValueKind != JsonValueKind.Array)
                yield break;
            foreach (var item in list.EnumerateArray())
            {
                if (item.ValueKind != JsonValueKind.Object) continue;
                var id = ReadString(item, "scenarioId")?.Trim().ToLowerInvariant();
                if (string.IsNullOrEmpty(id) || id.IndexOfAny(['/', '\\', '.']) >= 0) continue;
                yield return (id, ReadString(item, "displayName") is { Length: > 0 } name ? name : id);
            }
        }
    }

    private static string? ReadString(JsonElement item, string name) =>
        item.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.String ? value.GetString() : null;

    // A scenario patch skeleton exists before it can run; see docs/scenario-patch-spec.md.
    private static bool IsRunnable(Func<string, string> resolvePath, string manifestPath)
    {
        try
        {
            using var manifest = JsonDocument.Parse(File.ReadAllText(resolvePath(manifestPath)));
            return manifest.RootElement.ValueKind == JsonValueKind.Object
                && !(manifest.RootElement.TryGetProperty("status", out var status)
                    && status.ValueKind == JsonValueKind.String
                    && status.GetString() == "development");
        }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException or IOException
            or UnauthorizedAccessException or JsonException)
        {
            return false;
        }
    }
}
