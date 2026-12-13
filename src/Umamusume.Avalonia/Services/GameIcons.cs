using System.Collections.Concurrent;
using Umamusume.AppCore.Platform;
using Umamusume.AppCore.Services;
using Avalonia.Media.Imaging;
using Avalonia.Platform;

namespace Umamusume.Avalonia.Services;

/// <summary>Loads the official in-game icons (GameIconKind, in Umamusume.AppCore) from Assets/GameIcons.</summary>
public static class GameIcons
{
    private const string AssetRoot = "avares://Umamusume.Avalonia/Assets/";
    private static readonly ConcurrentDictionary<GameIconKind, Bitmap> Cache = new();

    public static Uri UriFor(GameIconKind kind) => new($"{AssetRoot}GameIcons/{kind}.png");

    public static Bitmap Get(GameIconKind kind) => Cache.GetOrAdd(kind, k => Load(UriFor(k).ToString()));

    public static GameIconKind? KindForTask(string? taskId) => GameIconMap.KindForTask(taskId);

    public static GameIconKind? KindForSupportType(string? type) => GameIconMap.KindForSupportType(type);

    public static GameIconKind? KindForSupportRarity(string? rarity) => GameIconMap.KindForSupportRarity(rarity);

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
