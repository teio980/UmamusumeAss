using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using UmamusumeWpfGui.Models;

namespace UmamusumeWpfGui.Services.Tasks;

/// <summary>
/// Deserializes the shared pipeline DTO for UI projection. Core owns parsing
/// and semantic validation before execution or save.
/// </summary>
public static class HachimiPipelineDefinitionLoader
{
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNameCaseInsensitive = false,
    };

    public static async Task<HachimiPipelineDefinition?> LoadAsync(
        string definitionPath,
        CancellationToken cancellationToken = default)
    {
        if (!File.Exists(definitionPath))
            return null;

        try
        {
            var text = await File.ReadAllTextAsync(definitionPath, cancellationToken).ConfigureAwait(false);
            if (JsonNode.Parse(text) is not JsonObject root || !ResolveTaskInheritance(root))
                return null;
            var definition = root.Deserialize<HachimiPipelineDefinition>(JsonOptions);
            if (definition is null)
                return null;

            // System.Text.Json creates a regular dictionary when deserializing
            // the JSON object. Rebuild it with MAA-like case-insensitive task
            // lookup so JSON task names and transition references cannot fail
            // merely because one side uses PascalCase and the other camelCase.
            definition.Tasks = new Dictionary<string, HachimiPipelineTask>(
                definition.Tasks,
                StringComparer.OrdinalIgnoreCase);

            definition.BaseDirectory =
                Path.GetDirectoryName(definitionPath) ?? AppContext.BaseDirectory;
            return definition;
        }
        catch (JsonException)
        {
            return null;
        }
        catch (IOException)
        {
            return null;
        }
    }

    /// <summary>
    /// Mirrors Core's TaskInheritance.hpp: a task with <c>baseTask</c> starts
    /// from a copy of that task and its own fields replace inherited ones.
    /// </summary>
    internal static bool ResolveTaskInheritance(JsonObject root)
    {
        if (root["tasks"] is not JsonObject tasks)
            return root["tasks"] is null;
        var resolving = new HashSet<string>(StringComparer.Ordinal);
        bool Resolve(string name)
        {
            if (tasks[name] is not JsonObject task)
                return false;
            if (task["baseTask"] is null)
                return true;
            if (task["baseTask"] is not JsonValue baseValue
                || !baseValue.TryGetValue<string>(out var baseName)
                || !resolving.Add(name)
                || !Resolve(baseName))
                return false;
            var merged = (JsonObject)tasks[baseName]!.DeepClone();
            foreach (var (key, value) in task)
            {
                if (key != "baseTask")
                    merged[key] = value?.DeepClone();
            }
            resolving.Remove(name);
            tasks[name] = merged;
            return true;
        }
        foreach (var name in tasks.Select(pair => pair.Key).ToList())
        {
            if (!Resolve(name))
                return false;
        }
        return true;
    }
}
