using System.Runtime.CompilerServices;
using System.Text.Json;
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

    private static string IconDirectory([CallerFilePath] string file = "") =>
        Path.GetFullPath(Path.Combine(Path.GetDirectoryName(file)!, "../../src/Umamusume.Avalonia/Assets/GameIcons"));
}
