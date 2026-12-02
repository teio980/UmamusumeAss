using System.Runtime.CompilerServices;
using Xunit;

namespace Umamusume.Avalonia.Tests;

/// <summary>Keeps settings UI on the shared components (docs/ui-settings-design.md).</summary>
public sealed class SettingsDesignTests
{
    [Theory]
    [InlineData("Views/Pages/TaskSettingsEditorView.axaml")]
    [InlineData("Views/Pages/SettingsPage.axaml")]
    [InlineData("Controls/TraineePicker.axaml")]
    [InlineData("Controls/ShopSettingsView.axaml")]
    public void SettingsViewsUseSharedComponents(string path)
    {
        string xaml = File.ReadAllText(Path.Combine(SourceRoot(), path));
        // The Settings title and save bar are page chrome, outside the settings tabs.
        int start = xaml.IndexOf("<TabControl", StringComparison.Ordinal);
        int end = xaml.IndexOf("</TabControl>", StringComparison.Ordinal);
        if (path.EndsWith("SettingsPage.axaml", StringComparison.Ordinal)) xaml = xaml[start..end];

        Assert.Contains("<c:SettingGroup", xaml);
        foreach (string banned in new[]
                 {
                     "<ui:SettingsExpander", "<Border", " Width=\"", "FontSize=", "Foreground=\"#",
                     "Background=", "OnContent=", "<ComboBox.ItemTemplate", "<NumericUpDown",
                 })
            Assert.DoesNotContain(banned, xaml);
    }

    [Fact]
    public void PagesDoNotUseRawSettingsExpanders()
    {
        foreach (string file in Directory.GetFiles(Path.Combine(SourceRoot(), "Views"), "*.axaml", SearchOption.AllDirectories))
            Assert.DoesNotContain("<ui:SettingsExpander", File.ReadAllText(file));
    }

    private static string SourceRoot([CallerFilePath] string file = "") =>
        Path.GetFullPath(Path.Combine(Path.GetDirectoryName(file)!, "../../src/Umamusume.Avalonia"));
}
