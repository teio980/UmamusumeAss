using System.Collections.Concurrent;
using System.Windows.Media.Imaging;
using Umamusume.AppCore.Services;

namespace UmamusumeWpfGui.Services;

/// <summary>
/// Loads the official in-game icons (GameIconKind) shared with the Avalonia app.
/// The PNGs are linked from src/Umamusume.Avalonia/Assets/GameIcons into Assets/GameIcons.
/// </summary>
public static class GameIcons
{
    private static readonly ConcurrentDictionary<GameIconKind, BitmapImage> Cache = new();

    public static Uri UriFor(GameIconKind kind) =>
        new($"pack://application:,,,/UmamusumeAss;component/Assets/GameIcons/{kind}.png", UriKind.Absolute);

    public static BitmapImage Get(GameIconKind kind) => Cache.GetOrAdd(kind, static k =>
    {
        var image = new BitmapImage();
        image.BeginInit();
        image.UriSource = UriFor(k);
        image.CacheOption = BitmapCacheOption.OnLoad;
        image.EndInit();
        image.Freeze();
        return image;
    });

    public static BitmapImage? GetOrNull(GameIconKind? kind) => kind is { } value ? Get(value) : null;
}
