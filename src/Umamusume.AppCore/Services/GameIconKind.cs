namespace Umamusume.AppCore.Services;

// Shared by the Avalonia app (through AppCore) and the WPF app (linked source file).
// The PNGs live in src/Umamusume.Avalonia/Assets/GameIcons and are listed in tools/crawl-ui-icons.py.

/// <summary>
/// Official in-game icons. Only use one where the game shows this exact icon for the same thing
/// (item, support type, menu button).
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

public static class GameIconMap
{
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
}
