using System.Collections.Concurrent;
using Avalonia.Media.Imaging;
using Avalonia.Platform;

namespace Umamusume.Avalonia.Services;

/// <summary>
/// Official in-game icons in Assets/GameIcons (downloaded by tools/crawl-ui-icons.py).
/// Only use one where the game shows this exact icon for the same thing (item, support type).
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
    DailyRaceTicket,
    Speed,
    Stamina,
    Power,
    Guts,
    Wit,
    Friend,
}

public static class GameIcons
{
    private const string AssetRoot = "avares://Umamusume.Avalonia/Assets/";
    private static readonly ConcurrentDictionary<GameIconKind, Bitmap> Cache = new();

    public static Uri UriFor(GameIconKind kind) => new($"{AssetRoot}GameIcons/{kind}.png");

    public static Bitmap Get(GameIconKind kind) => Cache.GetOrAdd(kind, k => Load(UriFor(k).ToString()));

    private static Bitmap Load(string uri)
    {
        using var stream = AssetLoader.Open(new Uri(uri));
        return new Bitmap(stream);
    }
}
