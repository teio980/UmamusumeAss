using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using Umamusume.UpdateCore;
using UmamusumeWpfGui.Models;
using UmamusumeWpfGui.Services;
using UmamusumeWpfGui.Services.Update;

namespace UmamusumeWpfGui.Tests.Services.Update;

public sealed partial class UpdateProtocolTests
{
    [Fact]
    public void PlanUsesTheNamesTheNativeUpdaterReads()
    {
        using var document = JsonDocument.Parse(WindowsProgramInstaller.SerializePlan(
            new WindowsProgramInstaller.Plan(2, "id", "0.3.2", "install", "staging", "backup", "inventory")));
        string native = ReadNativeUpdater();
        Assert.Equal(2, document.RootElement.GetProperty("schemaVersion").GetInt32());
        foreach (Match match in PlanField().Matches(native))
            Assert.True(document.RootElement.TryGetProperty(match.Groups[1].Value, out _), match.Value);
    }

    [Fact]
    public void NativeUpdaterAcceptsTheInventoryThisAppWrites()
    {
        string native = ReadNativeUpdater();
        Assert.Contains("inventory = WithCamelCaseKeys(inventory);", native, StringComparison.Ordinal);

        string[] written = [.. typeof(LocalFileInventory).GetProperties().Concat(typeof(LocalFileEntry).GetProperties())
            .Select(property => JsonNamingPolicy.CamelCase.ConvertName(property.Name))];
        foreach (Match match in InventoryField().Matches(native)) Assert.Contains(match.Groups[1].Value, written);
    }

    [Theory]
    [InlineData("../escape")]
    [InlineData("C:/absolute")]
    [InlineData("/absolute")]
    [InlineData("folder/./file")]
    public void UpdatePathsCannotEscapeRoot(string path)
    {
        Assert.Throws<InvalidDataException>(() => UpdatePathSafety.ValidateRelative(path));
    }

    [Fact]
    public async Task ResourceOverrideRebuildsCompositeWithoutChangingBase()
    {
        var root = Path.Combine(Path.GetTempPath(), "UmaUpdateTests", Guid.NewGuid().ToString("N"));
        var bundled = Path.Combine(root, "install", "resource");
        var appData = Path.Combine(root, "appdata");
        Directory.CreateDirectory(Path.Combine(bundled, "templates"));
        await File.WriteAllTextAsync(Path.Combine(bundled, "config.json"), "base");
        await File.WriteAllTextAsync(Path.Combine(bundled, "templates", "sibling.json"), "sibling");

        try
        {
            using var store = new ResourceStore(appData);
            await store.InitializeAsync(bundled);
            await using (var content = new MemoryStream(Encoding.UTF8.GetBytes("override")))
                await store.WriteOverrideAsync("resource/config.json", content);

            Assert.Equal("override", await File.ReadAllTextAsync(store.Resolve("resource/config.json")));
            Assert.Equal("sibling", await File.ReadAllTextAsync(store.Resolve("resource/templates/sibling.json")));
            Assert.Equal("base", await File.ReadAllTextAsync(
                Path.Combine(appData, "resources", "bases", "0.2.0", "resource", "config.json")));
        }
        finally
        {
            ResourcePathRuntime.SetBaseDirectory(AppContext.BaseDirectory);
            if (Directory.Exists(root)) Directory.Delete(root, true);
        }
    }

    [Fact]
    public async Task ResourceCommitKeepsPriorImmutableViewAvailableForLazyReaders()
    {
        var root = Path.Combine(Path.GetTempPath(), "UmaUpdateTests", Guid.NewGuid().ToString("N"));
        var bundled = Path.Combine(root, "install", "resource");
        var appData = Path.Combine(root, "appdata");
        Directory.CreateDirectory(bundled);
        await File.WriteAllTextAsync(Path.Combine(bundled, "lazy-template.txt"), "view-v1");

        try
        {
            using var store = new ResourceStore(appData);
            await store.InitializeAsync(bundled);
            var firstView = store.ActiveCompositeBaseDirectory;

            await using (var content = new MemoryStream(Encoding.UTF8.GetBytes("view-v2")))
                await store.WriteOverrideAsync("resource/lazy-template.txt", content);

            var secondView = store.ActiveCompositeBaseDirectory;
            Assert.NotEqual(firstView, secondView);
            Assert.True(Directory.Exists(firstView));
            // Read the prior view only after the active pointer has moved. A native
            // ResourceSnapshot retains this path and may decode an image lazily.
            Assert.Equal("view-v1", await File.ReadAllTextAsync(
                Path.Combine(firstView, "resource", "lazy-template.txt")));
            Assert.Equal("view-v2", await File.ReadAllTextAsync(
                Path.Combine(secondView, "resource", "lazy-template.txt")));
        }
        finally
        {
            ResourcePathRuntime.SetBaseDirectory(AppContext.BaseDirectory);
            if (Directory.Exists(root)) Directory.Delete(root, true);
        }
    }

    [Fact]
    public async Task SameVersionBundledResourceChangesRefreshTheLocalCache()
    {
        var root = Path.Combine(Path.GetTempPath(), "UmaUpdateTests", Guid.NewGuid().ToString("N"));
        var bundled = Path.Combine(root, "install", "resource");
        var appData = Path.Combine(root, "appdata");
        Directory.CreateDirectory(bundled);
        var configPath = Path.Combine(bundled, "config.json");
        await File.WriteAllTextAsync(configPath, "bundled-v1");

        try
        {
            ResourceRevision firstRevision;
            using (var firstStore = new ResourceStore(appData))
            {
                await firstStore.InitializeAsync(bundled);
                firstRevision = firstStore.Active;
                Assert.Equal("bundled-v1", await File.ReadAllTextAsync(
                    firstStore.Resolve("resource/config.json")));
            }

            await File.WriteAllTextAsync(configPath, "bundled-v2");

            using var refreshedStore = new ResourceStore(appData);
            await refreshedStore.InitializeAsync(bundled);

            Assert.Equal(firstRevision.Version, refreshedStore.Active.Version);
            Assert.NotEqual(firstRevision.BaseTreeSha256, refreshedStore.Active.BaseTreeSha256);
            Assert.Equal("bundled-v2", await File.ReadAllTextAsync(
                refreshedStore.Resolve("resource/config.json")));
        }
        finally
        {
            ResourcePathRuntime.SetBaseDirectory(AppContext.BaseDirectory);
            if (Directory.Exists(root)) Directory.Delete(root, true);
        }
    }

    [Fact]
    public async Task PointerToAnotherVersionIsReplacedAndUnusedCopiesAreRemoved()
    {
        var root = Path.Combine(Path.GetTempPath(), "UmaUpdateTests", Guid.NewGuid().ToString("N"));
        var bundled = Path.Combine(root, "install", "resource");
        var resources = Path.Combine(root, "appdata", "resources");
        var oldView = Path.Combine(resources, "views", "old");
        Directory.CreateDirectory(bundled);
        Directory.CreateDirectory(Path.Combine(oldView, "resource"));
        Directory.CreateDirectory(Path.Combine(resources, "bases", "0.1.0", "resource"));
        Directory.CreateDirectory(Path.Combine(resources, "overrides", "resource"));
        await File.WriteAllTextAsync(Path.Combine(bundled, "config.json"), "new");
        await File.WriteAllTextAsync(Path.Combine(resources, "overrides", "resource", "mine.json"), "mine");
        await File.WriteAllTextAsync(Path.Combine(resources, "active.json"),
            JsonSerializer.Serialize(new { Version = "0.1.0", BaseTreeSha256 = "", ViewTreeSha256 = "", ViewDirectory = oldView }));

        try
        {
            using var store = new ResourceStore(Path.Combine(root, "appdata"));
            await store.InitializeAsync(bundled);
            Assert.Equal(UpdateVersionInfo.CurrentVersion, store.Active.Version);

            store.RemoveUnused();
            Assert.Equal([store.ActiveCompositeBaseDirectory], Directory.GetDirectories(Path.Combine(resources, "views")));
            Assert.Equal([UpdateVersionInfo.CurrentVersion], Directory.GetDirectories(Path.Combine(resources, "bases")).Select(Path.GetFileName));
            Assert.Equal("new", await File.ReadAllTextAsync(store.Resolve("resource/config.json")));
            Assert.Equal("mine", await File.ReadAllTextAsync(store.Resolve("resource/mine.json")));
        }
        finally
        {
            ResourcePathRuntime.SetBaseDirectory(AppContext.BaseDirectory);
            if (Directory.Exists(root)) Directory.Delete(root, true);
        }
    }

    private static string ReadNativeUpdater()
    {
        for (var directory = new DirectoryInfo(AppContext.BaseDirectory); directory is not null; directory = directory.Parent)
        {
            var path = Path.Combine(directory.FullName, "src", "UmamusumeAssUpdater", "main.cpp");
            if (File.Exists(path)) return File.ReadAllText(path);
        }
        throw new DirectoryNotFoundException($"Could not locate the sources from {AppContext.BaseDirectory}");
    }

    [GeneratedRegex(@"plan(?:\.value\(|\.contains\(|\[)""(\w+)""")]
    private static partial Regex PlanField();

    [GeneratedRegex(@"(?:inventory|item)\.value\(""(\w+)""")]
    private static partial Regex InventoryField();
}
