using System.Text.RegularExpressions;
using Umamusume.AppCore.Models;
using Umamusume.AppCore.Services;
using Umamusume.Avalonia.ViewModels;
using Xunit;

namespace Umamusume.Avalonia.Tests;

public sealed class SettingsViewModelTests
{
    private static readonly string[] EnglishThemes = ["Dark", "Light", "System"];
    private static readonly string[] ChineseThemes = ["深色模式 (Dark)", "浅色模式 (Light)", "跟随系统 (System)"];

    private static bool ContainsChinese(string text) =>
        Regex.IsMatch(text, @"[\u4e00-\u9fff]");

    [Fact]
    public void SettingsWhenEnglishHasZeroChineseInAllDisplayedProperties()
    {
        var settingsService = new MemorySettings(new ConnectionSettings { Language = "en-US", Theme = "System" });
        var logService = new LogService();
        var localizationService = new LocalizationService { CurrentLanguage = "en-US" };
        var automationService = new FakeAutomationService();

        var vm = new SettingsViewModel(settingsService, logService, localizationService, automationService);

        Assert.False(ContainsChinese(vm.SelectedTheme), $"SelectedTheme leaked Chinese: {vm.SelectedTheme}");
        Assert.Equal("System", vm.SelectedTheme);

        foreach (var theme in vm.AvailableThemes)
        {
            Assert.False(ContainsChinese(theme), $"AvailableThemes leaked Chinese: {theme}");
        }
        Assert.Equal(EnglishThemes, vm.AvailableThemes);

        Assert.False(ContainsChinese(vm.SelectedLanguage), $"SelectedLanguage leaked Chinese: {vm.SelectedLanguage}");
        Assert.Equal("English (en-US)", vm.SelectedLanguage);

        Assert.False(ContainsChinese(vm.CoreVersion), $"CoreVersion leaked Chinese: {vm.CoreVersion}");
        Assert.StartsWith("Version ", vm.CoreVersion);

        Assert.False(ContainsChinese(vm.NativeCoreStatus), $"NativeCoreStatus leaked Chinese: {vm.NativeCoreStatus}");
        Assert.Contains("Not initialized", vm.NativeCoreStatus);

        Assert.StartsWith("Version ", vm.Updates.StatusText);
        Assert.Equal("Calculating…", vm.Updates.CacheText);
    }

    [Fact]
    public void SettingsWhenChineseDisplaysChineseOptions()
    {
        var settingsService = new MemorySettings(new ConnectionSettings { Language = "zh-CN", Theme = "System" });
        var logService = new LogService();
        var localizationService = new LocalizationService { CurrentLanguage = "zh-CN" };
        var automationService = new FakeAutomationService();

        var vm = new SettingsViewModel(settingsService, logService, localizationService, automationService);

        Assert.Equal("跟随系统 (System)", vm.SelectedTheme);
        Assert.Equal(ChineseThemes, vm.AvailableThemes);
        Assert.Equal("简体中文 (zh-CN)", vm.SelectedLanguage);
        Assert.StartsWith("程序 ", vm.CoreVersion);
        Assert.Contains("尚未初始化", vm.NativeCoreStatus);
        Assert.StartsWith("当前版本 ", vm.Updates.StatusText);
    }

    [Fact]
    public void SettingsWhenSwitchingLanguageUpdatesAllPropertiesDynamically()
    {
        var settingsService = new MemorySettings(new ConnectionSettings { Language = "zh-CN", Theme = "Dark" });
        var logService = new LogService();
        var localizationService = new LocalizationService { CurrentLanguage = "zh-CN" };
        var automationService = new FakeAutomationService();

        var vm = new SettingsViewModel(settingsService, logService, localizationService, automationService);
        Assert.Equal("深色模式 (Dark)", vm.SelectedTheme);

        // Switch to English
        vm.SelectedLanguage = "English (en-US)";

        Assert.Equal("en-US", localizationService.CurrentLanguage);
        Assert.Equal("Dark", vm.SelectedTheme);
        Assert.False(ContainsChinese(vm.SelectedTheme));
        Assert.False(ContainsChinese(vm.NativeCoreStatus));
        Assert.False(ContainsChinese(vm.CoreVersion));
        Assert.StartsWith("Version ", vm.Updates.StatusText);
        Assert.StartsWith("Version ", vm.CoreVersion);

        // Switch back to Chinese
        vm.SelectedLanguage = "简体中文 (zh-CN)";

        Assert.Equal("zh-CN", localizationService.CurrentLanguage);
        Assert.Equal("深色模式 (Dark)", vm.SelectedTheme);
        Assert.Contains("尚未初始化", vm.NativeCoreStatus);
        Assert.StartsWith("程序 ", vm.CoreVersion);
        Assert.StartsWith("当前版本 ", vm.Updates.StatusText);
    }

    [Fact]
    public void SettingsSavingThemePersistsThemeVariant()
    {
        var settingsService = new MemorySettings(new ConnectionSettings { Language = "en-US", Theme = "System" });
        var logService = new LogService();
        var localizationService = new LocalizationService { CurrentLanguage = "en-US" };
        var automationService = new FakeAutomationService();

        var vm = new SettingsViewModel(settingsService, logService, localizationService, automationService);
        vm.SelectedTheme = "Dark";
        vm.SaveSettingsCommand.Execute(null);

        Assert.Equal("Dark", settingsService.Value.Theme);
        Assert.Equal("en-US", settingsService.Value.Language);
    }

    [Fact]
    public void SettingsSaveDoesNotOverwriteShopEditsFromTaskQueue()
    {
        var settingsService = new MemorySettings(new ConnectionSettings { Language = "en-US", Theme = "System" });
        var localizationService = new LocalizationService { CurrentLanguage = "en-US" };
        var shop = new ShopTaskSettingsViewModel(settingsService, localizationService);
        var vm = new SettingsViewModel(settingsService, new LogService(), localizationService, new FakeAutomationService(), shop: shop);

        Assert.Same(shop, vm.Shop);
        shop.BuyAlarmClock = true;
        vm.SelectedTheme = "Dark";
        vm.SaveSettingsCommand.Execute(null);

        Assert.True(settingsService.Value.Hachimi.Shop.BuyAlarmClock);
        Assert.Equal("Dark", settingsService.Value.Theme);
    }

    [Fact]
    public void SettingsResetDefaultsResetsSharedShopSettings()
    {
        var settingsService = new MemorySettings(new ConnectionSettings { Language = "en-US", Theme = "System" });
        var localizationService = new LocalizationService { CurrentLanguage = "en-US" };
        var shop = new ShopTaskSettingsViewModel(settingsService, localizationService) { BuyShoes = true, ShopEnabled = false };
        var vm = new SettingsViewModel(settingsService, new LogService(), localizationService, new FakeAutomationService(), shop: shop);

        vm.ResetDefaultsCommand.Execute(null);

        Assert.False(shop.BuyShoes);
        Assert.True(shop.ShopEnabled);
        Assert.False(settingsService.Value.Hachimi.Shop.BuyShoes);
        Assert.True(settingsService.Value.Hachimi.Shop.Enabled);
    }
}
