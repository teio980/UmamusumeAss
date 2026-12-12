using System.Runtime.CompilerServices;
using System.Text.Json;
using Umamusume.AppCore.Services;
using Umamusume.Avalonia.Services;
using Xunit;

namespace Umamusume.Avalonia.Tests;

/// <summary>Every GameIconKind must ship a PNG and be listed in tools/crawl-ui-icons.py's sources.</summary>
public sealed class GameIconsTests
{
    [Fact]
    public void EveryKindHasAnIconFile()
    {
        string directory = IconDirectory();
        using var sources = JsonDocument.Parse(File.ReadAllText(Path.Combine(directory, "sources.json")));
        foreach (GameIconKind kind in Enum.GetValues<GameIconKind>())
        {
            Assert.True(File.Exists(Path.Combine(directory, kind + ".png")), $"Missing icon for {kind}");
            Assert.True(sources.RootElement.TryGetProperty(kind.ToString(), out _), $"{kind} missing from sources.json");
        }
    }

    [Fact]
    public void EveryQueueTaskHasAnIcon()
    {
        foreach (var task in UmaTaskCatalog.All) Assert.NotNull(GameIcons.KindForTask(task.Id));
    }

    [Fact]
    public void EverySkillIconIdHasAnIconFile()
    {
        string resource = ResourceRoot();
        using var skills = JsonDocument.Parse(File.ReadAllText(Path.Combine(resource, "uma/database/global/skills.json")));
        foreach (JsonElement skill in skills.RootElement.GetProperty("skills").EnumerateArray())
        {
            if (!skill.TryGetProperty("iconId", out var iconId) || iconId.ValueKind != JsonValueKind.Number) continue;
            string file = Path.Combine(resource, "uma/assets/images/global/skill_icons", $"utx_ico_skill_{iconId.GetInt32()}.png");
            Assert.True(File.Exists(file), $"Missing skill icon {iconId.GetInt32()}; run tools/crawl-ui-icons.py");
        }
    }

    [Fact]
    public void EverySupportCardTypeAndRarityHasAnIcon()
    {
        using var cards = JsonDocument.Parse(File.ReadAllText(Path.Combine(ResourceRoot(), "uma/database/global/support_cards.json")));
        foreach (JsonElement card in cards.RootElement.EnumerateArray())
        {
            Assert.NotNull(GameIcons.KindForSupportType(card.GetProperty("type").GetString()));
            Assert.NotNull(GameIcons.KindForSupportRarity(card.GetProperty("rarity").GetString()));
        }
    }

    private static string ResourceRoot([CallerFilePath] string file = "") =>
        Path.GetFullPath(Path.Combine(Path.GetDirectoryName(file)!, "../../resource"));

    private static string IconDirectory([CallerFilePath] string file = "") =>
        Path.GetFullPath(Path.Combine(Path.GetDirectoryName(file)!, "../../src/Umamusume.Avalonia/Assets/GameIcons"));
}
