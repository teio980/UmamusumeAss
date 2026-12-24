using System;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using Umamusume.AppCore.Services;
using Xunit;

namespace Umamusume.AppCore.Tests;

public sealed class CareerScenarioCatalogTests
{
    [Fact]
    public void ListsEveryScenarioSelectCardAndMarksDevelopmentPackagesUnavailable()
    {
        var scenarios = CareerScenarioCatalog.Load(Resolve);

        Assert.Equal(["ura", "aoharu", "climax", "grand_concert", "grand_masters"], scenarios.Select(item => item.Id));
        Assert.Equal("URA Finale", scenarios[0].DisplayName);
        foreach (var scenario in scenarios)
        {
            Assert.Equal($"resource/hachimi/{scenario.Id}/manifest.json", scenario.ManifestPath);
            // Every scenario has a package; only URA, Grand Concert and Grand Masters are out of development.
            Assert.True(File.Exists(Resolve(scenario.ManifestPath)), scenario.Id);
            Assert.Equal(scenario.Id is "ura" or "grand_concert" or "grand_masters", scenario.IsAvailable);
        }
    }

    [Fact]
    public void FallsBackToUraWhenTheEntryProfileIsMissing()
    {
        var scenarios = CareerScenarioCatalog.Load(path => Path.Combine(Path.GetTempPath(), "missing-uma", path));

        var only = Assert.Single(scenarios);
        Assert.Equal("ura", only.Id);
        Assert.False(only.IsAvailable);
    }

    [Theory]
    [InlineData("resource/hachimi/ura/manifest.json", "ura")]
    [InlineData(@"resource\hachimi\Aoharu\manifest.json", "aoharu")]
    [InlineData("hachimi/climax/manifest.json", "climax")]
    [InlineData("/abs/bundle/resource/hachimi/grand_masters/manifest.json", "grand_masters")]
    [InlineData("custom/ura.json", null)]
    [InlineData("resource/other/ura/manifest.json", null)]
    [InlineData("", null)]
    public void ReadsTheScenarioIdFromAManifestPath(string path, string? expected) =>
        Assert.Equal(expected, CareerScenarioCatalog.ScenarioIdForManifest(path));

    private static string Resolve(string path) =>
        Path.Combine(RepositoryRoot(), path.Replace('/', Path.DirectorySeparatorChar));

    private static string RepositoryRoot([CallerFilePath] string file = "") =>
        Path.GetFullPath(Path.Combine(Path.GetDirectoryName(file)!, "../.."));
}
