using System.Collections.Concurrent;
using Umamusume.AppCore.Platform;
using Avalonia.Media.Imaging;
using Avalonia.Platform;

namespace Umamusume.Avalonia.Services;

/// <summary>
/// Official in-game icons in Assets/GameIcons (listed in tools/crawl-ui-icons.py).
/// Only use one where the game shows this exact icon for the same thing (item, support type, menu button).
/// </summary>
public enum GameIconKind
{
    TpDrink,
    Monies,
    SupportPoints,
    AlarmClock,
    PleasingParfait,
    RacingShoes,
    WinnersSash,
    Speed,
    Stamina,
    Power,
    Guts,
    Wit,
    Friend,
    Group,
    RarityR,
    RaritySR,
    RaritySSR,
    GameApp,
    DailyRaces,
    TeamTrials,
    Career,
    Presents,
    Missions,
    Shop,
}

public static class GameIcons
{
    private const string AssetRoot = "avares://Umamusume.Avalonia/Assets/";
    private static readonly ConcurrentDictionary<GameIconKind, Bitmap> Cache = new();

    public static Uri UriFor(GameIconKind kind) => new($"{AssetRoot}GameIcons/{kind}.png");

    public static Bitmap Get(GameIconKind kind) => Cache.GetOrAdd(kind, k => Load(UriFor(k).ToString()));

    /// <summary>The game's own button (or item) for what a queue task opens; id is a UmaTaskCatalog id.</summary>
    public static GameIconKind? KindForTask(string? taskId) => taskId switch
    {
        "start-game" => GameIconKind.GameApp,
        "team-race" => GameIconKind.TeamTrials,
        "daily-race" => GameIconKind.DailyRaces,
        "career-training" => GameIconKind.Career,
        "mail-collection" => GameIconKind.Presents,
        "mission-collection" => GameIconKind.Missions,
        "shop-purchase" => GameIconKind.Shop,
        _ => null,
    };

    /// <summary>Support card type icon; type is the catalog value (Speed, Stamina, …, Friend, Group).</summary>
    public static GameIconKind? KindForSupportType(string? type) => type?.Trim().ToLowerInvariant() switch
    {
        "speed" => GameIconKind.Speed,
        "stamina" => GameIconKind.Stamina,
        "power" => GameIconKind.Power,
        "guts" => GameIconKind.Guts,
        "wit" or "intelligence" or "wisdom" => GameIconKind.Wit,
        "friend" or "pal" => GameIconKind.Friend,
        "group" => GameIconKind.Group,
        _ => null,
    };

    /// <summary>Support card rarity badge; rarity is the catalog value 1 (R), 2 (SR) or 3 (SSR).</summary>
    public static GameIconKind? KindForSupportRarity(string? rarity) => rarity?.Trim() switch
    {
        "1" or "R" => GameIconKind.RarityR,
        "2" or "SR" => GameIconKind.RaritySR,
        "3" or "SSR" => GameIconKind.RaritySSR,
        _ => null,
    };

    public static Bitmap? GetOrNull(GameIconKind? kind) => kind is { } value ? Get(value) : null;

    private static readonly ConcurrentDictionary<int, Bitmap?> SkillCache = new();

    /// <summary>Official skill icon from resource/uma/assets/images/global/skill_icons (tools/crawl-ui-icons.py).</summary>
    public static Bitmap? SkillIcon(int iconId) => iconId <= 0 ? null : SkillCache.GetOrAdd(iconId, id =>
    {
        string path = Path.Combine(PlatformPaths.GetActiveResourceDirectory(),
            "uma", "assets", "images", "global", "skill_icons", $"utx_ico_skill_{id}.png");
        try { return File.Exists(path) ? new Bitmap(path) : null; }
        catch { return null; }
    });

    private static Bitmap Load(string uri)
    {
        using var stream = AssetLoader.Open(new Uri(uri));
        return new Bitmap(stream);
    }
}
