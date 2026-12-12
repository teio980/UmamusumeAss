using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Styling;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using FluentAvalonia.UI.Controls;
using Umamusume.AppCore.Models;
using Umamusume.AppCore.Platform;
using Umamusume.AppCore.Services;
using Umamusume.Avalonia.Services;

namespace Umamusume.Avalonia.ViewModels;

public sealed partial class SettingsViewModel : ViewModelBase, IShopSettings
{
    private readonly ISettingsService _settingsService;
    private readonly ILogService _logService;
    private readonly ILocalizationService _localizationService;
    private readonly IUmaAutomationService _automationService;
    private CancellationTokenSource? _connectionCts;
    private bool _isUpdatingLanguage;
    private bool IsEnglish => _localizationService.CurrentLanguage.StartsWith("en", StringComparison.OrdinalIgnoreCase);

    [ObservableProperty] private IReadOnlyList<string> _availableThemes = [];
    [ObservableProperty] private IReadOnlyList<string> _availableLanguages = [];
    [ObservableProperty] private string _selectedTheme = string.Empty;
    [ObservableProperty] private string _selectedLanguage = string.Empty;
    [ObservableProperty] private string _adbPath = string.Empty;
    [ObservableProperty] private string _deviceAddress = string.Empty;
    [ObservableProperty] private string _selectedProfile = "General";
    [ObservableProperty] private bool _autoDetectConnection = true;
    [ObservableProperty] private bool _alwaysAutoDetectConnection;
    [ObservableProperty] private bool _autoStartEmulator;
    [ObservableProperty] private string _emulatorExecutablePath = string.Empty;
    [ObservableProperty] private int _autoStartEmulatorWaitSeconds = EmulatorConnectionStarter.MinWaitSeconds;
    [ObservableProperty] private int _timeoutSeconds = 15;
    [ObservableProperty] private string _targetPackageIds = string.Empty;
    [ObservableProperty] private string _targetActivityName = string.Empty;
    [ObservableProperty] private string _platformInfo = string.Empty;
    [ObservableProperty] private string _coreVersion = string.Empty;
    [ObservableProperty] private string _nativeCoreStatus = string.Empty;
    [ObservableProperty] private string _resourceDirectory = string.Empty;
    [ObservableProperty] private string _userDataDirectory = string.Empty;
    [ObservableProperty] private bool _isNotificationOpen;
    [ObservableProperty] private string _notificationTitle = string.Empty;
    [ObservableProperty] private string _notificationMessage = string.Empty;
    [ObservableProperty] private InfoBarSeverity _notificationSeverity;
    [ObservableProperty] private bool _isConnected;
    [ObservableProperty] private bool _isConnecting;
    [ObservableProperty] private bool _isConnectionBusy;
    [ObservableProperty] private string _connectionStatus = string.Empty;
    [ObservableProperty] private ConnectedDeviceInfo? _connectedDevice;
    [ObservableProperty] private string _connectedDeviceResolution = string.Empty;
    [ObservableProperty] private bool _shopEnabled = true;
    [ObservableProperty] private bool _shopSelectAll;
    [ObservableProperty] private bool _buyStarPieces;
    [ObservableProperty] private bool _buyAlarmClock;
    [ObservableProperty] private bool _buyPleasingParfait;
    [ObservableProperty] private bool _buyShoes;
    [ObservableProperty] private bool _buySupportPoints;
    [ObservableProperty] private bool _buyFlags;

    public IReadOnlyList<string> AvailableProfiles { get; } = ConnectionSettings.SupportedConnectConfigs;
    public event Action? ConnectionSettingsSaved;

    public UpdateViewModel Updates { get; }

    public SettingsViewModel(ISettingsService settingsService, ILogService logService,
        ILocalizationService localizationService, IUmaAutomationService automationService,
        UpdateViewModel? updates = null)
    {
        _settingsService = settingsService; _logService = logService;
        _localizationService = localizationService; _automationService = automationService;
        Updates = updates ?? new UpdateViewModel(settingsService, logService, localizationService, automationService);
        PlatformInfo = $"{RuntimeInformation.OSDescription} ({RuntimeInformation.ProcessArchitecture})";
        ResourceDirectory = PlatformPaths.GetDefaultResourceDirectory();
        UserDataDirectory = PlatformPaths.GetDefaultUserDataDirectory();
        RefreshConnectionSettings();

        var settings = settingsService.Load();
        _localizationService.CurrentLanguage = settings.Language;
        UiLocalization.Apply(settings.Language);
        LoadHachimiShopSettings(settings.Hachimi.Shop);

        RefreshConnectionStatus();
        automationService.StatusChanged += _ => RunOnUI(RefreshConnectionStatus);
        automationService.BusyChanged += _ => RunOnUI(RefreshConnectionStatus);

        UpdateLocalizedTexts(settings.Theme);
        ApplyTheme();

        TargetPackageIds = string.Join(Environment.NewLine, settings.TargetPackageIds);
        TargetActivityName = settings.TargetActivityName;

        automationService.StatusChanged += _ => RunOnUI(RefreshCoreStatus);
        automationService.ResourcesChanged += _ => RunOnUI(() => ResourceDirectory = automationService.ResourcePath ?? PlatformPaths.GetDefaultResourceDirectory());
        _localizationService.LanguageChanged += () => RunOnUI(() => UpdateLocalizedTexts());
    }

    private static void RunOnUI(Action action)
    {
        try
        {
            if (global::Avalonia.Threading.Dispatcher.UIThread.CheckAccess())
                action();
            else
                global::Avalonia.Threading.Dispatcher.UIThread.Post(action);
        }
        catch
        {
            action();
        }
    }

    private void UpdateLocalizedTexts(string? preferredTheme = null)
    {
        if (_isUpdatingLanguage) return;
        _isUpdatingLanguage = true;
        try
        {
            bool english = IsEnglish;
            string currentTheme;
            if (!string.IsNullOrEmpty(preferredTheme))
            {
                currentTheme = preferredTheme;
            }
            else
            {
                currentTheme = SelectedTheme.Contains("Dark", StringComparison.OrdinalIgnoreCase) ? "Dark"
                    : SelectedTheme.Contains("Light", StringComparison.OrdinalIgnoreCase) ? "Light" : "System";
            }

            AvailableThemes = english
                ? ["Dark", "Light", "System"]
                : ["深色模式 (Dark)", "浅色模式 (Light)", "跟随系统 (System)"];

            SelectedTheme = currentTheme switch
            {
                "Dark" => AvailableThemes[0],
                "Light" => AvailableThemes[1],
                _ => AvailableThemes[2]
            };

            AvailableLanguages = english
                ? ["Simplified Chinese (zh-CN)", "English (en-US)"]
                : ["简体中文 (zh-CN)", "English (en-US)"];

            SelectedLanguage = english ? AvailableLanguages[1] : AvailableLanguages[0];

            CoreVersion = english ? $"Version {MacAppBundle.CurrentVersion}" : $"程序 {MacAppBundle.CurrentVersion}";

            RefreshCoreStatus();
            Updates.RefreshTexts();
        }
        finally
        {
            _isUpdatingLanguage = false;
        }
    }

    private void RefreshCoreStatus()
    {
        bool english = IsEnglish;
        NativeCoreStatus = _automationService.IsInitialized
            ? (english
                ? $"Initialized · {_automationService.NativeCoreVersion ?? "unknown version"}"
                : $"已初始化 · {_automationService.NativeCoreVersion ?? "版本未知"}")
            : (english
                ? "Not initialized; loaded when connecting or running diagnostics"
                : "尚未初始化；连接或运行本机诊断时加载核心");
        ResourceDirectory = _automationService.ResourcePath ?? PlatformPaths.GetDefaultResourceDirectory();
    }

    public void RefreshConnectionSettings()
    {
        var settings = _settingsService.Load();
        AdbPath = PlatformPaths.FindAdbExecutable(settings.AdbPath);
        DeviceAddress = settings.ConnectAddress; SelectedProfile = settings.ConnectConfig;
        AutoDetectConnection = settings.AutoDetectConnection; AlwaysAutoDetectConnection = settings.AlwaysAutoDetectConnection;
        AutoStartEmulator = settings.AutoStartEmulator; EmulatorExecutablePath = PlatformPaths.FindEmulatorApplication(settings.EmulatorExecutablePath);
        AutoStartEmulatorWaitSeconds = Math.Max(settings.AutoStartEmulatorWaitSeconds, EmulatorConnectionStarter.MinWaitSeconds); TimeoutSeconds = settings.ConnectionTimeoutSeconds;
    }

    private void LoadHachimiShopSettings(HachimiShopSettings shop)
    {
        ShopEnabled = shop.Enabled;
        ShopSelectAll = shop.SelectAll;
        BuyStarPieces = shop.BuyStarPieces;
        BuyAlarmClock = shop.BuyAlarmClock;
        BuyPleasingParfait = shop.BuyPleasingParfait;
        BuyShoes = shop.BuyShoes;
        BuySupportPoints = shop.BuySupportPoints;
        BuyFlags = shop.BuyFlags;
    }

    private void RefreshConnectionStatus()
    {
        IsConnected = _automationService.IsConnected;
        IsConnectionBusy = _automationService.IsBusy;
        ConnectionStatus = _automationService.CurrentStatus;
        ConnectedDevice = _automationService.CurrentDevice;
        ConnectedDeviceResolution = ConnectedDevice is { } device ? $"{device.Width} × {device.Height}" : string.Empty;
    }

    [RelayCommand]
    private async Task ConnectDeviceAsync()
    {
        if (IsConnecting || _automationService.IsBusy) return;
        if (string.IsNullOrWhiteSpace(AdbPath) || string.IsNullOrWhiteSpace(DeviceAddress))
        {
            ShowNotification(
                IsEnglish ? "Connection settings required" : "请填写连接配置",
                IsEnglish ? "Enter an ADB path and device address before connecting." : "连接前请填写 ADB 路径和设备地址。",
                InfoBarSeverity.Warning);
            return;
        }

        using var cts = new CancellationTokenSource();
        _connectionCts = cts;
        IsConnecting = true;
        RefreshConnectionStatus();
        try
        {
            var error = await new EmulatorConnectionStarter(_automationService, _localizationService).ConnectAsync(
                new EmulatorConnectionOptions(AdbPath.Trim(), DeviceAddress.Trim(), SelectedProfile,
                    AutoStartEmulator, EmulatorExecutablePath, AutoStartEmulatorWaitSeconds),
                message => ConnectionStatus = message,
                cts.Token);
            RefreshConnectionStatus();
            if (error is not null)
                ShowNotification(IsEnglish ? "Connection failed" : "连接失败", error, InfoBarSeverity.Error);
        }
        catch (OperationCanceledException) when (cts.IsCancellationRequested)
        {
            // The user canceled; the status row already reflects it.
        }
        finally
        {
            if (ReferenceEquals(_connectionCts, cts)) _connectionCts = null;
            IsConnecting = false;
            RefreshConnectionStatus();
        }
    }

    [RelayCommand]
    private void CancelConnection()
    {
        _connectionCts?.Cancel();
        _automationService.CancelCurrentOperation();
    }

    [RelayCommand]
    private async Task DisconnectDeviceAsync()
    {
        await _automationService.DisconnectAsync();
        RefreshConnectionStatus();
    }

    partial void OnSelectedThemeChanged(string value)
    {
        if (_isUpdatingLanguage) return;
        ApplyTheme();
    }

    private void ApplyTheme()
    {
        if (Application.Current is { } app)
            app.RequestedThemeVariant = SelectedTheme.Contains("Dark", StringComparison.OrdinalIgnoreCase) ? ThemeVariant.Dark
                : SelectedTheme.Contains("Light", StringComparison.OrdinalIgnoreCase) ? ThemeVariant.Light : ThemeVariant.Default;
    }

    partial void OnSelectedLanguageChanged(string value)
    {
        if (_isUpdatingLanguage || string.IsNullOrWhiteSpace(value)) return;
        bool toEnglish = value.Contains("en-US", StringComparison.OrdinalIgnoreCase) ||
                         value.Contains("English", StringComparison.OrdinalIgnoreCase);
        var newLang = toEnglish ? "en-US" : "zh-CN";
        if (_localizationService.CurrentLanguage != newLang)
        {
            _localizationService.CurrentLanguage = newLang;
            UiLocalization.Apply(newLang);
        }
        UpdateLocalizedTexts();
    }

    [RelayCommand] private void AutoDetectAdb() => AdbPath = PlatformPaths.FindAdbExecutable();
    [RelayCommand] private async Task BrowseAdbAsync()
    {
        var title = IsEnglish ? "Select ADB executable" : "选择 ADB";
        if (await DesktopActions.PickFileAsync(title) is { } path) AdbPath = path;
    }
    [RelayCommand] private async Task BrowseEmulatorAsync()
    {
        var title = IsEnglish ? "Select emulator .app or executable" : "选择模拟器 .app 或可执行文件";
        if (await DesktopActions.PickFileAsync(title) is { } path) EmulatorExecutablePath = PlatformPaths.FindEmulatorApplication(path);
    }
    [RelayCommand] private void OpenResourceDirectory() => Open(ResourceDirectory);
    [RelayCommand] private void OpenUserDataDirectory() => Open(UserDataDirectory);
    [RelayCommand] private void OpenGitHub() => Open("https://github.com/amwx/FluentAvalonia");
    private void Open(string target)
    {
        try { DesktopActions.Open(target); }
        catch (Exception ex) { ShowNotification(IsEnglish ? "Failed to open" : "打开失败", ex.Message, InfoBarSeverity.Error); }
    }

    [RelayCommand]
    private void SaveSettings()
    {
        try
        {
            var settings = _settingsService.Load();
            settings.AdbPath = AdbPath.Trim(); settings.ConnectAddress = DeviceAddress.Trim(); settings.ConnectConfig = SelectedProfile;
            settings.Theme = SelectedTheme.Contains("Dark", StringComparison.OrdinalIgnoreCase) ? "Dark"
                : SelectedTheme.Contains("Light", StringComparison.OrdinalIgnoreCase) ? "Light" : "System";
            settings.Language = _localizationService.CurrentLanguage;
            settings.ConnectionTimeoutSeconds = TimeoutSeconds; settings.AutoDetectConnection = AutoDetectConnection;
            settings.AlwaysAutoDetectConnection = AlwaysAutoDetectConnection; settings.AutoStartEmulator = AutoStartEmulator;
            settings.EmulatorExecutablePath = EmulatorExecutablePath; settings.AutoStartEmulatorWaitSeconds = AutoStartEmulatorWaitSeconds;
            settings.TargetPackageIds = TargetPackageIds.Split(['\r', '\n', ',', ';'], StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).Distinct(StringComparer.Ordinal).ToList();
            settings.TargetActivityName = TargetActivityName.Trim();
            settings.Hachimi.Shop.Enabled = ShopEnabled;
            settings.Hachimi.Shop.SelectAll = ShopSelectAll;
            settings.Hachimi.Shop.BuyStarPieces = BuyStarPieces;
            settings.Hachimi.Shop.BuyAlarmClock = BuyAlarmClock;
            settings.Hachimi.Shop.BuyPleasingParfait = BuyPleasingParfait;
            settings.Hachimi.Shop.BuyShoes = BuyShoes;
            settings.Hachimi.Shop.BuySupportPoints = BuySupportPoints;
            settings.Hachimi.Shop.BuyFlags = BuyFlags;
            _settingsService.Save(settings);
            ConnectionSettingsSaved?.Invoke();
            ShowNotification(
                IsEnglish ? "Settings saved" : "设置已保存",
                IsEnglish ? "Connection, startup, appearance, and shop settings saved." : "连接、启动、外观和商店设置已保存。",
                InfoBarSeverity.Success);
        }
        catch (Exception ex) { ShowNotification(IsEnglish ? "Failed to save" : "保存失败", ex.Message, InfoBarSeverity.Error); }
    }

    [RelayCommand]
    private void ResetDefaults()
    {
        AdbPath = PlatformPaths.FindAdbExecutable(); DeviceAddress = "127.0.0.1:5555"; SelectedProfile = "General";
        TimeoutSeconds = 15; AutoDetectConnection = true; AlwaysAutoDetectConnection = false; AutoStartEmulator = false;
        EmulatorExecutablePath = PlatformPaths.FindEmulatorApplication(); AutoStartEmulatorWaitSeconds = EmulatorConnectionStarter.MinWaitSeconds; TargetPackageIds = ""; TargetActivityName = ""; Updates.CheckAtStartup = true;
        SelectedTheme = AvailableThemes.Count > 2 ? AvailableThemes[2] : (IsEnglish ? "System" : "跟随系统 (System)");
        ShopEnabled = true; ShopSelectAll = false;
        BuyStarPieces = false; BuyAlarmClock = false; BuyPleasingParfait = false;
        BuyShoes = false; BuySupportPoints = false; BuyFlags = false;
        ShowNotification(
            IsEnglish ? "Defaults restored" : "默认值已填入",
            IsEnglish ? "Click Save Settings to apply." : "点击保存配置后生效。",
            InfoBarSeverity.Informational);
    }

    [RelayCommand] private void DismissNotification() => IsNotificationOpen = false;
    private void ShowNotification(string title, string message, InfoBarSeverity severity)
    {
        NotificationTitle = title; NotificationMessage = message; NotificationSeverity = severity; IsNotificationOpen = true;
        _logService.Log($"{title}: {message}", severity == InfoBarSeverity.Error ? LogEntryKind.Error : LogEntryKind.Normal);
    }
}
