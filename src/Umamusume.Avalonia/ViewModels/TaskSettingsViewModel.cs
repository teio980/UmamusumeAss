using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.Json.Nodes;
using Avalonia.Media.Imaging;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using Umamusume.AppCore.Platform;
using Umamusume.CoreBridge;
using Umamusume.AppCore.Services;
using Umamusume.Avalonia.Services;

namespace Umamusume.Avalonia.ViewModels;

public sealed partial class IndependentAgendaRaceItemViewModel : ObservableObject
{
    private readonly Action<string, bool> _onToggled;
    private readonly string? _raceCardImagePath;
    private Bitmap? _raceCardImage;
    private bool _attemptedRaceCardLoad;
    public IndependentRaceCatalogItem Race { get; }
    public bool IsExecutable { get; }
    public bool HasRaceCardImage => !string.IsNullOrWhiteSpace(_raceCardImagePath);
    public string Label => IsExecutable ? Race.DisplayName : $"{Race.DisplayName} · no Race ID card asset";
    public string CardMatchHint => HasRaceCardImage
        ? $"Card match · Race ID {Race.RaceId}"
        : $"Card unavailable · Race ID {Race.RaceId}";
    public Bitmap? RaceCardImage
    {
        get
        {
            if (_attemptedRaceCardLoad)
                return _raceCardImage;
            _attemptedRaceCardLoad = true;
            try
            {
                if (_raceCardImagePath is not null)
                    _raceCardImage = DeveloperToolsImageCodec.LoadBitmap(_raceCardImagePath, 136);
            }
            catch
            {
                _raceCardImage = null;
            }
            return _raceCardImage;
        }
    }

    [ObservableProperty]
    private bool _isSelected;

    public IndependentAgendaRaceItemViewModel(
        IndependentRaceCatalogItem race,
        bool isSelected,
        bool isExecutable,
        string? raceCardImagePath,
        Action<string, bool> onToggled)
    {
        Race = race;
        IsExecutable = isExecutable;
        _raceCardImagePath = raceCardImagePath;
        _isSelected = isSelected && isExecutable;
        _onToggled = onToggled;
    }

    partial void OnIsSelectedChanged(bool value)
    {
        if (value && !IsExecutable)
        {
            IsSelected = false;
            return;
        }
        _onToggled(Race.Key, value);
    }
}

public sealed partial class IndependentSkillOptionViewModel : ObservableObject
{
    private readonly Action _onToggled;

    public SkillCatalogItem Skill { get; }
    public bool IsExecutable { get; }
    public string Label => IsExecutable
        ? Skill.IndependentDisplayName
        : $"{Skill.IndependentDisplayName} · unavailable in Add Skills";

    [ObservableProperty]
    private bool _isSelected;

    public IndependentSkillOptionViewModel(
        SkillCatalogItem skill,
        bool isExecutable,
        bool isSelected,
        Action onToggled)
    {
        Skill = skill;
        IsExecutable = isExecutable;
        _isSelected = isSelected && isExecutable;
        _onToggled = onToggled;
    }

    partial void OnIsSelectedChanged(bool value)
    {
        if (value && !IsExecutable)
        {
            IsSelected = false;
            return;
        }
        _onToggled();
    }
}

public sealed partial class FriendSupportCardOptionViewModel : ObservableObject
{
    private readonly Action<int, bool> _onToggled;

    public SupportCardCatalogItem Card { get; }
    public int SupportCardId => Card.SupportCardId;
    public string Label => string.IsNullOrWhiteSpace(Card.NameEn)
        ? $"Support card {Card.SupportCardId.ToString(CultureInfo.InvariantCulture)}"
        : Card.NameEn;
    public string Type => string.IsNullOrWhiteSpace(Card.Type) ? "type unknown" : Card.Type.Trim();

    [ObservableProperty]
    private bool _isSelected;

    public FriendSupportCardOptionViewModel(
        SupportCardCatalogItem card,
        bool isSelected,
        Action<int, bool> onToggled)
    {
        Card = card;
        _isSelected = isSelected;
        _onToggled = onToggled;
    }

    partial void OnIsSelectedChanged(bool value) => _onToggled(SupportCardId, value);
}

/// <summary>
/// Typed controls for the settings used by the WPF task modules, backed by the
/// same JSON payload so unknown/newer fields survive edits and round trips.
/// </summary>
public sealed partial class TaskSettingsViewModel : ObservableObject
{
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };
    private static readonly string[] AgendaDistanceCategoryOrder = ["Sprint", "Mile", "Medium", "Long"];
    private static readonly TaskCatalogOption[] AllTraineeOptions = TaskCatalogData.LoadTrainees();
    private static readonly TaskCatalogOption[] AllSupportCardOptions = TaskCatalogData.LoadSupportCards();
    private static readonly TaskCatalogOption[] AllSkillOptions = TaskCatalogData.LoadSkills();
    private static readonly TaskCatalogOption[] AllIndependentRaceOptions = TaskCatalogData.LoadIndependentRaces();
    private readonly TaskQueueItemViewModel _task;
    private string _rawSettingsJson;
    private string _jsonErrorText = string.Empty;
    private bool _isUpdating;
    private bool _isSyncingIndependentSkills;
    private bool _isSyncingFriendCardOptions;

    private bool IsEnglish => _task.LocalizationService?.CurrentLanguage?.StartsWith("en", StringComparison.OrdinalIgnoreCase) == true;
    private string T(string chinese, string english) => UiText.Get(_task.LocalizationService, chinese, english);

    public IReadOnlyList<string> CareerModes { get; } = ["normal", "independent"];
    public IReadOnlyList<TaskSettingOption> CareerModeOptions => IsEnglish
        ? [new("independent", "Independent Agenda"), new("normal", "Normal Training")]
        : [new("independent", "独立日程育成"), new("normal", "经典属性育成")];

    private IReadOnlyList<CareerScenario>? _careerScenarios;
    public IReadOnlyList<CareerScenario> CareerScenarios =>
        _careerScenarios ??= CareerScenarioCatalog.Load(PlatformPaths.ResolveActiveResourcePath);
    public IReadOnlyList<TaskSettingOption> CareerScenarioOptions => CareerScenarios
        .Select(item => new TaskSettingOption(item.Id, item.IsAvailable
            ? item.DisplayName
            : $"{item.DisplayName} {T("（开发中）", "(in development)")}"))
        .ToList();

    public IReadOnlyList<string> DailyRaceModes { get; } = ["monies", "supportpoint"];
    public IReadOnlyList<TaskSettingOption> DailyRaceModeOptions => IsEnglish
        ? [new("monies", "Jupiter Cup (Monies)", GameIconKind.Monies), new("supportpoint", "Moonlight Prize (SP)", GameIconKind.SupportPoints)]
        : [new("monies", "木星杯·金币赛", GameIconKind.Monies), new("supportpoint", "月光赏·支援点数赛", GameIconKind.SupportPoints)];

    public IReadOnlyList<string> DailyRaceDifficulties { get; } = ["veryhard", "hard", "normal", "easy"];
    public IReadOnlyList<TaskSettingOption> DailyRaceDifficultyOptions => IsEnglish
        ? [new("veryhard", "Very Hard"), new("hard", "Hard"), new("normal", "Normal"), new("easy", "Easy")]
        : [new("veryhard", "极难 (Very Hard)"), new("hard", "困难 (Hard)"), new("normal", "普通 (Normal)"), new("easy", "简单 (Easy)")];

    public IReadOnlyList<string> SupportDeckModes { get; } = ["auto", "highest-star", "selected"];
    public IReadOnlyList<TaskSettingOption> SupportDeckModeOptions => IsEnglish
        ? [new("auto", "Auto Recommended"), new("highest-star", "Highest Star"), new("selected", "Manual Selected")]
        : [new("auto", "自动推荐配置"), new("highest-star", "最高星级优先"), new("selected", "手动精选卡组")];

    public IReadOnlyList<TaskSettingOption> SupportDeckPresets => SupportDeckMode == "highest-star"
        ? [new("by-type", T("自定义卡牌类型数量", "Custom Type Counts"))]
        : [new("custom", T("自定义选卡（不限类型）", "Custom (Any Types)")),
           new("by-type", T("自定义卡牌类型数量", "Custom Type Counts"))];

    public IReadOnlyList<string> LegacySelectionModes { get; } = ["auto", "manual"];
    public IReadOnlyList<TaskSettingOption> LegacySelectionModeOptions => IsEnglish
        ? [new("auto", "Auto"), new("manual", "Manual Sparks")]
        : [new("auto", "自动推荐最佳属性"), new("manual", "手动配置因子目标")];

    public IReadOnlyList<string> TrainingFocuses { get; } = ["balanced", "stamina", "sprint"];
    public IReadOnlyList<TaskSettingOption> TrainingFocusOptions => IsEnglish
        ? [new("balanced", "Balanced"), new("stamina", "Stamina Focus", GameIconKind.Stamina), new("sprint", "Sprint Focus", GameIconKind.Speed)]
        : [new("balanced", "均衡集训"), new("stamina", "长距离耐力专注", GameIconKind.Stamina), new("sprint", "短距离速度爆发", GameIconKind.Speed)];

    public IReadOnlyList<string> LineupStrategies { get; } = ["front", "pace", "late", "end"];
    public IReadOnlyList<TaskSettingOption> LineupStrategyOptions => IsEnglish
        ? [new("front", "Runner (Front)"), new("pace", "Leader (Pace)"), new("late", "Betweener (Late)"), new("end", "Chaser (End)")]
        : [new("front", "逃马"), new("pace", "先行"), new("late", "差行"), new("end", "追马")];

    public IReadOnlyList<TaskSettingOption> NormalTrainingStrategyOptions => IsEnglish
        ? [
            new("smart-balanced-safe", "Smart balanced · safe"),
            new("default-speed-medium", "Speed focus", GameIconKind.Speed),
            new("default-stamina-medium", "Stamina focus", GameIconKind.Stamina),
            new("default-power-medium", "Power focus", GameIconKind.Power),
            new("default-guts-medium", "Guts focus", GameIconKind.Guts),
            new("default-wit-medium", "Wit focus", GameIconKind.Wit),
            new("custom-ratio", "Custom training ratio"),
          ]
        : [
            new("smart-balanced-safe", "智能均衡策略（推荐）"),
            new("default-speed-medium", "速度专注", GameIconKind.Speed),
            new("default-stamina-medium", "耐力专注", GameIconKind.Stamina),
            new("default-power-medium", "力量专注", GameIconKind.Power),
            new("default-guts-medium", "毅力专注", GameIconKind.Guts),
            new("default-wit-medium", "智力专注", GameIconKind.Wit),
            new("custom-ratio", "自定义训练比例"),
          ];

    public void RefreshLanguage()
    {
        OnPropertyChanged(nameof(CareerModeOptions));
        OnPropertyChanged(nameof(CareerScenarioOptions));
        OnPropertyChanged(nameof(SelectedCareerScenarioOption));
        OnPropertyChanged(nameof(CareerScenarioHint));
        OnPropertyChanged(nameof(DailyRaceModeOptions));
        OnPropertyChanged(nameof(DailyRaceDifficultyOptions));
        OnPropertyChanged(nameof(SupportDeckModeOptions));
        OnPropertyChanged(nameof(SupportDeckPresets));
        OnPropertyChanged(nameof(SupportTypeCountHint));
        OnPropertyChanged(nameof(LegacySelectionModeOptions));
        OnPropertyChanged(nameof(TrainingFocusOptions));
        OnPropertyChanged(nameof(LineupStrategyOptions));
        OnPropertyChanged(nameof(NormalTrainingStrategyOptions));
        OnPropertyChanged(nameof(SelectedCareerModeOption));
        OnPropertyChanged(nameof(SelectedDailyRaceModeOption));
        OnPropertyChanged(nameof(SelectedDailyRaceDifficultyOption));
        OnPropertyChanged(nameof(SelectedSupportDeckModeOption));
        OnPropertyChanged(nameof(SelectedSupportDeckPreset));
        OnPropertyChanged(nameof(SelectedLegacySelectionModeOption));
        OnPropertyChanged(nameof(SelectedIndependentTrainingFocusOption));
        OnPropertyChanged(nameof(SelectedIndependentLineupStrategyOption));
        OnPropertyChanged(nameof(SelectedNormalLineupStrategyOption));
        OnPropertyChanged(nameof(SelectedNormalTrainingStrategyOption));
        OnPropertyChanged(nameof(SupportCardTypeFilters));
        OnPropertyChanged(nameof(AgendaYearFilters));
        OnPropertyChanged(nameof(AgendaMonthFilters));
        OnPropertyChanged(nameof(AgendaTurnFilters));
        OnPropertyChanged(nameof(AgendaDayFilters));
        OnPropertyChanged(nameof(AgendaTimeFilters));
        OnPropertyChanged(nameof(AgendaHalfFilters));
        OnPropertyChanged(nameof(AgendaSurfaceFilters));
        OnPropertyChanged(nameof(AgendaDistanceFilters));
        OnPropertyChanged(nameof(AgendaTrackFilters));
        OnPropertyChanged(nameof(AgendaDirectionFilters));
        OnPropertyChanged(nameof(AgendaGradeFilters));
        OnPropertyChanged(nameof(RatioCyclePreview));
        OnPropertyChanged(nameof(SelectedSupportCardCountText));
        OnPropertyChanged(nameof(SelectedFriendSupportCardCountText));
        OnPropertyChanged(nameof(TargetNormalSkillCountText));
        OnPropertyChanged(nameof(SelectedIndependentSkillCountText));
        OnPropertyChanged(nameof(SelectedAgendaRaceCountText));
        OnPropertyChanged(nameof(ValidationMessage));
        OnPropertyChanged(nameof(IsValid));

        _friendCardTypeFilter = LocalizeAllFilter(_friendCardTypeFilter);
        _manualSupportCardTypeFilter = LocalizeAllFilter(_manualSupportCardTypeFilter);
        _agendaYearFilter = LocalizeAllFilter(_agendaYearFilter);
        _agendaMonthFilter = LocalizeAllFilter(_agendaMonthFilter);
        _agendaTurnFilter = LocalizeAllFilter(_agendaTurnFilter);
        _agendaDayFilter = LocalizeAllFilter(_agendaDayFilter);
        _agendaTimeFilter = LocalizeAllFilter(_agendaTimeFilter);
        _agendaHalfFilter = LocalizeAllFilter(_agendaHalfFilter);
        _agendaSurfaceFilter = LocalizeAllFilter(_agendaSurfaceFilter);
        _agendaDistanceFilter = LocalizeAllFilter(_agendaDistanceFilter);
        _agendaTrackFilter = LocalizeAllFilter(_agendaTrackFilter);
        _agendaDirectionFilter = LocalizeAllFilter(_agendaDirectionFilter);
        _agendaGradeFilter = LocalizeAllFilter(_agendaGradeFilter);
        OnPropertyChanged(nameof(FriendCardTypeFilter));
        OnPropertyChanged(nameof(ManualSupportCardTypeFilter));
        OnPropertyChanged(nameof(AgendaYearFilter));
        OnPropertyChanged(nameof(AgendaMonthFilter));
        OnPropertyChanged(nameof(AgendaTurnFilter));
        OnPropertyChanged(nameof(AgendaDayFilter));
        OnPropertyChanged(nameof(AgendaTimeFilter));
        OnPropertyChanged(nameof(AgendaHalfFilter));
        OnPropertyChanged(nameof(AgendaSurfaceFilter));
        OnPropertyChanged(nameof(AgendaDistanceFilter));
        OnPropertyChanged(nameof(AgendaTrackFilter));
        OnPropertyChanged(nameof(AgendaDirectionFilter));
        OnPropertyChanged(nameof(AgendaGradeFilter));
        FilterRichSupportCards();
        FilterRichFriendCards();
        FilterRichAgendaRaces();
        OnPropertyChanged(nameof(RichFilteredSupportCards));
        OnPropertyChanged(nameof(RichFilteredFriendCards));
        OnPropertyChanged(nameof(RichFilteredAgendaRaces));
    }

    private string LocalizeAllFilter(string current) => current is "全部" or "All"
        ? (IsEnglish ? "All" : "全部")
        : current;

    private static bool IsAllFilter(string value) => value is "全部" or "All";

    private string[] BuildAgendaFilters(Func<IndependentRaceCatalogItem, string> selector)
    {
        var all = IsEnglish ? "All" : "全部";
        return new[] { all }.Concat(UmaCatalogService.IndependentRaces
                .Select(selector)
                .Where(value => !string.IsNullOrWhiteSpace(value))
                .Distinct(StringComparer.OrdinalIgnoreCase)
                .OrderBy(value => value, StringComparer.OrdinalIgnoreCase))
            .ToArray();
    }

    private string[] BuildAgendaNumericFilters(Func<IndependentRaceCatalogItem, int> selector)
    {
        var all = IsEnglish ? "All" : "全部";
        return new[] { all }.Concat(UmaCatalogService.IndependentRaces
                .Select(selector)
                .Where(value => value > 0)
                .Distinct()
                .OrderBy(value => value)
                .Select(value => value.ToString(CultureInfo.InvariantCulture)))
            .ToArray();
    }

    public IReadOnlyList<string> EventHandlingModes { get; } = ["default"];

    public IReadOnlyList<TaskCatalogOption> TraineeOptions { get; } = AllTraineeOptions;
    public IReadOnlyList<TaskCatalogOption> SupportCardOptions { get; } = AllSupportCardOptions;
    public IReadOnlyList<TaskCatalogOption> SkillOptions { get; } = AllSkillOptions;
    public IReadOnlyList<TaskCatalogOption> IndependentRaceOptions { get; } = AllIndependentRaceOptions;

    public IReadOnlyList<string> SupportCardTypeFilters => new[] { IsEnglish ? "All" : "全部" }
        .Concat(UmaCatalogService.SupportCards
            .Where(card => card.IsAvailable && !string.IsNullOrWhiteSpace(card.Type))
            .Select(card => card.Type.Trim())
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .OrderBy(type => type, StringComparer.OrdinalIgnoreCase))
        .ToArray();

    public IReadOnlyList<string> AgendaYearFilters => BuildAgendaFilters(race => race.Year);

    public IReadOnlyList<string> AgendaMonthFilters => BuildAgendaNumericFilters(race => race.Month);
    public IReadOnlyList<string> AgendaTurnFilters => BuildAgendaFilters(race => race.Turn);
    public IReadOnlyList<string> AgendaDayFilters => BuildAgendaNumericFilters(race => race.Day);
    public IReadOnlyList<string> AgendaTimeFilters => BuildAgendaFilters(race => race.TimeName);
    public IReadOnlyList<string> AgendaHalfFilters => BuildAgendaFilters(race => race.Half);

    public IReadOnlyList<string> AgendaSurfaceFilters => BuildAgendaFilters(race => race.EffectiveSurface);

    public IReadOnlyList<string> AgendaDistanceFilters
    {
        get
        {
            var available = UmaCatalogService.IndependentRaces
                .Select(race => race.Distance)
                .ToHashSet(StringComparer.OrdinalIgnoreCase);
            var all = IsEnglish ? "All" : "全部";
            return new[] { all }.Concat(AgendaDistanceCategoryOrder.Where(available.Contains))
                .ToArray();
        }
    }

    public IReadOnlyList<string> AgendaTrackFilters => BuildAgendaFilters(race => race.Track);
    public IReadOnlyList<string> AgendaDirectionFilters => BuildAgendaFilters(race => race.Direction);

    public IReadOnlyList<string> AgendaGradeFilters => BuildAgendaFilters(race => race.Grade);

    private TaskCatalogOption[] _filteredTraineeOptions = [];
    private TaskCatalogOption[] _filteredSupportCardOptions = [];
    private TaskCatalogOption[] _filteredSkillOptions = [];
    private TaskCatalogOption[] _filteredIndependentRaceOptions = [];

    private string _traineeSearchText = string.Empty;
    private string _supportCardSearchText = string.Empty;
    private string _skillSearchText = string.Empty;
    private string _independentRaceSearchText = string.Empty;

    private string _friendCardSearchText = string.Empty;
    private string _friendCardTypeFilter = "All";
    private string _manualSupportCardTypeFilter = "All";

    private string _normalSkillSearchText = string.Empty;
    private string _independentSkillSearchText = string.Empty;

    private string _agendaYearFilter = "All";
    private string _agendaMonthFilter = "All";
    private string _agendaTurnFilter = "All";
    private string _agendaDayFilter = "All";
    private string _agendaTimeFilter = "All";
    private string _agendaHalfFilter = "All";
    private string _agendaSurfaceFilter = "All";
    private string _agendaDistanceFilter = "All";
    private string _agendaTrackFilter = "All";
    private string _agendaDirectionFilter = "All";
    private string _agendaGradeFilter = "All";
    private string _agendaSearchText = string.Empty;

    [ObservableProperty]
    private bool _isAgendaFilterOpen;

    private List<TraineeCatalogItem> _richFilteredTrainees = [];
    private List<SupportCardCatalogItem> _richFilteredSupportCards = [];
    private List<FriendSupportCardOptionViewModel> _richFilteredFriendCards = [];
    private List<SkillCatalogItem> _richFilteredNormalSkills = [];
    private List<IndependentSkillOptionViewModel> _richFilteredIndependentSkills = [];
    private List<IndependentAgendaRaceItemViewModel> _richFilteredAgendaRaces = [];
    private readonly List<IndependentSkillOptionViewModel> _allIndependentSkillOptions = [];
    private readonly List<FriendSupportCardOptionViewModel> _allFriendCardOptions = [];

    public ObservableCollection<SupportCardCatalogItem> SelectedSupportCards { get; } = [];
    public ObservableCollection<SkillCatalogItem> TargetNormalSkills { get; } = [];

    [ObservableProperty]
    private SkillCatalogItem? _selectedAvailableNormalSkill;

    [ObservableProperty]
    private SkillCatalogItem? _selectedTargetNormalSkill;

    public string TaskId => _task.TaskId;
    public bool IsCareerTraining => TaskId == "career-training";
    public bool IsDailyRace => TaskId == "daily-race";
    public bool IsTeamRace => TaskId == "team-race";
    public bool IsDefinitionTask => IsDailyRace || IsTeamRace || TaskId is "mail-collection" or "mission-collection";
    public bool IsMailCollection => TaskId == "mail-collection";
    public bool IsMissionCollection => TaskId == "mission-collection";
    public bool IsNormalCareer => IsCareerTraining && CareerMode == "normal";
    public bool IsIndependentCareer => IsCareerTraining && CareerMode == "independent";

    public IReadOnlyList<TaskCatalogOption> FilteredTraineeOptions => _filteredTraineeOptions;
    public IReadOnlyList<TaskCatalogOption> FilteredSupportCardOptions => _filteredSupportCardOptions;
    public IReadOnlyList<TaskCatalogOption> FilteredSkillOptions => _filteredSkillOptions;
    public IReadOnlyList<TaskCatalogOption> FilteredIndependentRaceOptions => _filteredIndependentRaceOptions;

    public IReadOnlyList<TraineeCatalogItem> RichFilteredTrainees => _richFilteredTrainees;
    public IReadOnlyList<SupportCardCatalogItem> RichFilteredSupportCards => _richFilteredSupportCards;
    public IReadOnlyList<FriendSupportCardOptionViewModel> RichFilteredFriendCards => _richFilteredFriendCards;
    public IReadOnlyList<SkillCatalogItem> RichFilteredNormalSkills => _richFilteredNormalSkills;
    public IReadOnlyList<IndependentSkillOptionViewModel> RichFilteredIndependentSkills => _richFilteredIndependentSkills;
    public IReadOnlyList<IndependentAgendaRaceItemViewModel> RichFilteredAgendaRaces => _richFilteredAgendaRaces;

    public string TraineeSearchText
    {
        get => _traineeSearchText;
        set
        {
            if (!SetProperty(ref _traineeSearchText, value ?? string.Empty)) return;
            _filteredTraineeOptions = Filter(TraineeOptions, _traineeSearchText);
            FilterRichTrainees();
            OnPropertyChanged(nameof(FilteredTraineeOptions));
            OnPropertyChanged(nameof(RichFilteredTrainees));
        }
    }

    public string SupportCardSearchText
    {
        get => _supportCardSearchText;
        set
        {
            if (!SetProperty(ref _supportCardSearchText, value ?? string.Empty)) return;
            _filteredSupportCardOptions = Filter(SupportCardOptions, _supportCardSearchText);
            FilterRichSupportCards();
            OnPropertyChanged(nameof(FilteredSupportCardOptions));
            OnPropertyChanged(nameof(RichFilteredSupportCards));
        }
    }

    public string ManualSupportCardTypeFilter
    {
        get => _manualSupportCardTypeFilter;
        set
        {
            if (!SetProperty(ref _manualSupportCardTypeFilter, value ?? (IsEnglish ? "All" : "全部"))) return;
            FilterRichSupportCards();
            OnPropertyChanged(nameof(RichFilteredSupportCards));
        }
    }

    public string FriendCardSearchText
    {
        get => _friendCardSearchText;
        set
        {
            if (!SetProperty(ref _friendCardSearchText, value ?? string.Empty)) return;
            FilterRichFriendCards();
            OnPropertyChanged(nameof(RichFilteredFriendCards));
        }
    }

    public string FriendCardTypeFilter
    {
        get => _friendCardTypeFilter;
        set
        {
            if (!SetProperty(ref _friendCardTypeFilter, value ?? (IsEnglish ? "All" : "全部"))) return;
            FilterRichFriendCards();
            OnPropertyChanged(nameof(RichFilteredFriendCards));
        }
    }

    public string NormalSkillSearchText
    {
        get => _normalSkillSearchText;
        set
        {
            if (!SetProperty(ref _normalSkillSearchText, value ?? string.Empty)) return;
            FilterRichNormalSkills();
            OnPropertyChanged(nameof(RichFilteredNormalSkills));
        }
    }

    public string IndependentSkillSearchText
    {
        get => _independentSkillSearchText;
        set
        {
            if (!SetProperty(ref _independentSkillSearchText, value ?? string.Empty)) return;
            FilterRichIndependentSkills();
            OnPropertyChanged(nameof(RichFilteredIndependentSkills));
        }
    }

    public string SkillSearchText
    {
        get => _skillSearchText;
        set
        {
            if (!SetProperty(ref _skillSearchText, value ?? string.Empty)) return;
            _filteredSkillOptions = Filter(SkillOptions, _skillSearchText);
            OnPropertyChanged(nameof(FilteredSkillOptions));
        }
    }

    public string IndependentRaceSearchText
    {
        get => _independentRaceSearchText;
        set
        {
            if (!SetProperty(ref _independentRaceSearchText, value ?? string.Empty)) return;
            _filteredIndependentRaceOptions = Filter(IndependentRaceOptions, _independentRaceSearchText);
            OnPropertyChanged(nameof(FilteredIndependentRaceOptions));
        }
    }

    public string AgendaSearchText
    {
        get => _agendaSearchText;
        set
        {
            if (!SetProperty(ref _agendaSearchText, value ?? string.Empty)) return;
            FilterRichAgendaRaces();
            OnPropertyChanged(nameof(RichFilteredAgendaRaces));
        }
    }

    public string AgendaYearFilter
    {
        get => _agendaYearFilter;
        set => SetAgendaFilter(ref _agendaYearFilter, value, nameof(AgendaYearFilter));
    }

    public string AgendaMonthFilter
    {
        get => _agendaMonthFilter;
        set => SetAgendaFilter(ref _agendaMonthFilter, value, nameof(AgendaMonthFilter));
    }

    public string AgendaTurnFilter
    {
        get => _agendaTurnFilter;
        set => SetAgendaFilter(ref _agendaTurnFilter, value, nameof(AgendaTurnFilter));
    }

    public string AgendaDayFilter
    {
        get => _agendaDayFilter;
        set => SetAgendaFilter(ref _agendaDayFilter, value, nameof(AgendaDayFilter));
    }

    public string AgendaTimeFilter
    {
        get => _agendaTimeFilter;
        set => SetAgendaFilter(ref _agendaTimeFilter, value, nameof(AgendaTimeFilter));
    }

    public string AgendaHalfFilter
    {
        get => _agendaHalfFilter;
        set => SetAgendaFilter(ref _agendaHalfFilter, value, nameof(AgendaHalfFilter));
    }

    public string AgendaSurfaceFilter
    {
        get => _agendaSurfaceFilter;
        set => SetAgendaFilter(ref _agendaSurfaceFilter, value, nameof(AgendaSurfaceFilter));
    }

    public string AgendaDistanceFilter
    {
        get => _agendaDistanceFilter;
        set => SetAgendaFilter(ref _agendaDistanceFilter, value, nameof(AgendaDistanceFilter));
    }

    public string AgendaTrackFilter
    {
        get => _agendaTrackFilter;
        set => SetAgendaFilter(ref _agendaTrackFilter, value, nameof(AgendaTrackFilter));
    }

    public string AgendaDirectionFilter
    {
        get => _agendaDirectionFilter;
        set => SetAgendaFilter(ref _agendaDirectionFilter, value, nameof(AgendaDirectionFilter));
    }

    public string AgendaGradeFilter
    {
        get => _agendaGradeFilter;
        set => SetAgendaFilter(ref _agendaGradeFilter, value, nameof(AgendaGradeFilter));
    }

    private void SetAgendaFilter(ref string field, string? value, string propertyName)
    {
        if (!SetProperty(ref field, value ?? (IsEnglish ? "All" : "全部"), propertyName))
            return;
        FilterRichAgendaRaces();
        OnPropertyChanged(nameof(RichFilteredAgendaRaces));
    }

    public string RawSettingsJson
    {
        get => _rawSettingsJson;
        set
        {
            if (!SetProperty(ref _rawSettingsJson, value ?? string.Empty) || _isUpdating)
                return;

            try
            {
                if (JsonNode.Parse(_rawSettingsJson) is not JsonObject parsed)
                    throw new JsonException("The task settings must be a JSON object.");
                _jsonErrorText = string.Empty;
                OnPropertyChanged(nameof(JsonErrorText));
                _task.ReplaceSettings(parsed);
                NotifyAllTypedProperties();
                NotifyValidationChanged();
            }
            catch (JsonException exception)
            {
                _jsonErrorText = exception.Message;
                OnPropertyChanged(nameof(JsonErrorText));
                NotifyValidationChanged();
                SettingsChanged?.Invoke(this, EventArgs.Empty);
            }
        }
    }

    public string JsonErrorText => _jsonErrorText;
    public bool HasJsonError => !string.IsNullOrEmpty(_jsonErrorText);
    public bool IsValid => string.IsNullOrEmpty(ValidationMessage);
    public string ValidationMessage => HasJsonError
        ? $"{T("JSON 格式错误", "Invalid JSON")}: {JsonErrorText}"
        : GetValidationMessage();
    public event EventHandler? SettingsChanged;

    public string PackageId
    {
        get => ReadString("packageId", "com.cygames.umamusume");
        set => SetString("packageId", value);
    }

    public string ActivityName
    {
        get => ReadString("activityName", string.Empty);
        set => SetString("activityName", value);
    }

    public string DefinitionPath
    {
        get => ReadString("definitionPath", string.Empty);
        set => SetString("definitionPath", value);
    }

    public string RaceCountText
    {
        get => ReadInt("raceCount", IsDailyRace ? 1 : 3).ToString(CultureInfo.InvariantCulture);
        set => SetInt("raceCount", value, IsDailyRace ? 1 : 3, IsDailyRace ? 6 : 5);
    }

    public bool StopWhenTicketsEmpty
    {
        get => ReadBool("stopWhenTicketsEmpty", true);
        set => SetBool("stopWhenTicketsEmpty", value);
    }

    public string DailyRaceMode
    {
        get => ReadString("mode", "monies");
        set
        {
            SetString("mode", value);
            OnPropertyChanged(nameof(SelectedDailyRaceModeOption));
        }
    }

    public TaskSettingOption? SelectedDailyRaceModeOption
    {
        get => DailyRaceModeOptions.FirstOrDefault(opt => opt.Value.Equals(DailyRaceMode, StringComparison.OrdinalIgnoreCase));
        set
        {
            if (value is not null)
                DailyRaceMode = value.Value;
        }
    }

    public string DailyRaceDifficulty
    {
        get => ReadString("difficulty", "veryhard");
        set
        {
            SetString("difficulty", value);
            OnPropertyChanged(nameof(SelectedDailyRaceDifficultyOption));
        }
    }

    public TaskSettingOption? SelectedDailyRaceDifficultyOption
    {
        get => DailyRaceDifficultyOptions.FirstOrDefault(opt => opt.Value.Equals(DailyRaceDifficulty, StringComparison.OrdinalIgnoreCase));
        set
        {
            if (value is not null)
                DailyRaceDifficulty = value.Value;
        }
    }

    public string TraineeIdText
    {
        get => ReadNullableInt("traineeId");
        set
        {
            SetNullableInt("traineeId", value);
            OnPropertyChanged(nameof(SelectedTraineeItem));
            OnPropertyChanged(nameof(SelectedTraineeOption));
        }
    }

    public TraineeCatalogItem? SelectedTraineeItem
    {
        get => UmaCatalogService.FindTrainee(TraineeIdText) is { IsAvailable: true, HasRunnerTemplate: true } trainee
            ? trainee
            : null;
        set
        {
            TraineeIdText = value?.TraineeId.ToString(CultureInfo.InvariantCulture) ?? string.Empty;
            OnPropertyChanged(nameof(SelectedTraineeItem));
            OnPropertyChanged(nameof(SelectedTraineeOption));
        }
    }

    public TaskCatalogOption? SelectedTraineeOption
    {
        get => TraineeOptions.FirstOrDefault(option => option.Id == TraineeIdText);
        set
        {
            if (value is not null)
                TraineeIdText = value.Id;
        }
    }

    public TaskSettingOption? SelectedSupportDeckPreset
    {
        get => SupportDeckPresets.FirstOrDefault(option => option.Value ==
            (SupportDeckPreset.Equals("custom", StringComparison.OrdinalIgnoreCase) ? "custom" : "by-type"));
        set
        {
            if (value is null) return;
            if (value.Value == "custom")
                SupportDeckPreset = "custom";
            else if (SupportDeckComposition.Parse(SupportDeckPreset) is null)
                SupportDeckPreset = SupportDeckComposition.Default;
        }
    }

    public TaskCatalogOption? SelectedSupportCardOption
    {
        get => null;
        set
        {
            if (value is null)
                return;
            SupportDeckMode = "selected";
            SupportCardIdsText = AppendId(SupportCardIdsText, value.Id);
        }
    }

    public TaskCatalogOption? SelectedFriendSupportCardOption
    {
        get => SupportCardOptions.FirstOrDefault(option => option.Id == FriendSupportCardIdText);
        set
        {
            if (value is not null)
                FriendSupportCardIdText = value.Id;
        }
    }

    public SupportCardCatalogItem? SelectedFriendCard
    {
        get => UmaCatalogService.FindSupportCard(FriendSupportCardIdText) is { IsAvailable: true } card ? card : null;
        set
        {
            FriendSupportCardIdText = value?.SupportCardId.ToString(CultureInfo.InvariantCulture) ?? string.Empty;
            OnPropertyChanged(nameof(SelectedFriendCard));
            OnPropertyChanged(nameof(SelectedFriendSupportCardOption));
        }
    }

    public string ManifestPath
    {
        get => ReadString("manifestPath", CareerScenarioCatalog.DefaultManifestPath);
        set
        {
            SetString("manifestPath", value);
            OnPropertyChanged(nameof(SelectedCareerScenarioOption));
            OnPropertyChanged(nameof(CareerScenarioHint));
        }
    }

    private CareerScenario? SelectedCareerScenario => CareerScenarios.FirstOrDefault(item =>
        item.Id == CareerScenarioCatalog.ScenarioIdForManifest(ManifestPath));

    // The scenario is stored only as manifestPath; a custom path selects nothing.
    public TaskSettingOption? SelectedCareerScenarioOption
    {
        get => SelectedCareerScenario is { } scenario
            ? CareerScenarioOptions.FirstOrDefault(opt => opt.Value == scenario.Id)
            : null;
        set
        {
            if (value is not null)
                ManifestPath = CareerScenarioCatalog.ManifestPathFor(value.Value);
        }
    }

    public string CareerScenarioHint => SelectedCareerScenario switch
    {
        null => T("当前使用自定义剧本包：", "Using a custom scenario package: ") + ManifestPath,
        { IsAvailable: false } scenario => T($"{scenario.DisplayName} 的育成资源包还在开发中，暂时不能运行。",
            $"The {scenario.DisplayName} Career package is still in development and cannot run yet."),
        _ => T("育成开始时在剧本选择页切换到这个剧本。", "Career entry switches to this scenario on Scenario Select."),
    };

    public string CareerMode
    {
        get => ReadString("careerMode", "independent");
        set
        {
            SetString("careerMode", value);
            OnPropertyChanged(nameof(IsNormalCareer));
            OnPropertyChanged(nameof(IsIndependentCareer));
            OnPropertyChanged(nameof(SelectedCareerModeOption));
        }
    }

    public TaskSettingOption? SelectedCareerModeOption
    {
        get => CareerModeOptions.FirstOrDefault(opt => opt.Value.Equals(CareerMode, StringComparison.OrdinalIgnoreCase));
        set
        {
            if (value is not null)
                CareerMode = value.Value;
        }
    }

    public string RunCountText
    {
        get => ReadInt("runCount", 1).ToString(CultureInfo.InvariantCulture);
        set => SetInt("runCount", value, 1, int.MaxValue);
    }

    public string StrategyId
    {
        get => ReadString("strategyId", "default-speed-medium");
        set => SetString("strategyId", value);
    }

    public string NormalLineupStrategy
    {
        get => ReadString("normalLineupStrategy", "front");
        set
        {
            SetString("normalLineupStrategy", value);
            OnPropertyChanged(nameof(SelectedNormalLineupStrategyOption));
        }
    }

    public TaskSettingOption? SelectedNormalLineupStrategyOption
    {
        get => LineupStrategyOptions.FirstOrDefault(opt => opt.Value.Equals(NormalLineupStrategy, StringComparison.OrdinalIgnoreCase));
        set
        {
            if (value is not null)
                NormalLineupStrategy = value.Value;
        }
    }

    public string NormalTrainingStrategy
    {
        get => StrategyId;
        set => StrategyId = value;
    }

    public TaskSettingOption? SelectedNormalTrainingStrategyOption
    {
        get => NormalTrainingStrategyOptions.FirstOrDefault(opt => opt.Value.Equals(NormalTrainingStrategy, StringComparison.OrdinalIgnoreCase));
        set
        {
            if (value is not null)
                NormalTrainingStrategy = value.Value;
        }
    }

    public bool IsCustomNormalTrainingStrategy => NormalTrainingStrategy == "custom-ratio";

    public string NormalTrainingSpeedText
    {
        get => ReadRatio("speed", 2).ToString(CultureInfo.InvariantCulture);
        set { SetRatio("speed", value); NotifyRatioUpdated(); }
    }

    public string NormalTrainingStaminaText
    {
        get => ReadRatio("stamina", 1).ToString(CultureInfo.InvariantCulture);
        set { SetRatio("stamina", value); NotifyRatioUpdated(); }
    }

    public string NormalTrainingPowerText
    {
        get => ReadRatio("power", 0).ToString(CultureInfo.InvariantCulture);
        set { SetRatio("power", value); NotifyRatioUpdated(); }
    }

    public string NormalTrainingGutsText
    {
        get => ReadRatio("guts", 0).ToString(CultureInfo.InvariantCulture);
        set { SetRatio("guts", value); NotifyRatioUpdated(); }
    }

    public string NormalTrainingWitText
    {
        get => ReadRatio("wit", 0).ToString(CultureInfo.InvariantCulture);
        set { SetRatio("wit", value); NotifyRatioUpdated(); }
    }

    public int SpeedRatio => int.TryParse(NormalTrainingSpeedText, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v) ? v : 0;
    public int StaminaRatio => int.TryParse(NormalTrainingStaminaText, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v) ? v : 0;
    public int PowerRatio => int.TryParse(NormalTrainingPowerText, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v) ? v : 0;
    public int GutsRatio => int.TryParse(NormalTrainingGutsText, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v) ? v : 0;
    public int WitRatio => int.TryParse(NormalTrainingWitText, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v) ? v : 0;
    public int TotalRatio => SpeedRatio + StaminaRatio + PowerRatio + GutsRatio + WitRatio;
    public bool IsRatioInvalid => TotalRatio == 0;

    public string SpeedPercentage => TotalRatio > 0 ? $"{Math.Round((double)SpeedRatio / TotalRatio * 100, 1):0.#}%" : "0%";
    public string StaminaPercentage => TotalRatio > 0 ? $"{Math.Round((double)StaminaRatio / TotalRatio * 100, 1):0.#}%" : "0%";
    public string PowerPercentage => TotalRatio > 0 ? $"{Math.Round((double)PowerRatio / TotalRatio * 100, 1):0.#}%" : "0%";
    public string GutsPercentage => TotalRatio > 0 ? $"{Math.Round((double)GutsRatio / TotalRatio * 100, 1):0.#}%" : "0%";
    public string WitPercentage => TotalRatio > 0 ? $"{Math.Round((double)WitRatio / TotalRatio * 100, 1):0.#}%" : "0%";

    public string RatioCyclePreview
    {
        get
        {
            if (IsRatioInvalid) return "—";
            var weights = new[] { SpeedRatio, StaminaRatio, PowerRatio, GutsRatio, WitRatio };
            var divisor = weights.Aggregate(0, GreatestCommonDivisor);
            if (divisor <= 0) return "—";
            string[] labels = IsEnglish
                ? ["Speed", "Stamina", "Power", "Guts", "Wit"]
                : ["速度", "耐力", "力量", "根性", "智力"];
            var preview = new List<string>();
            for (var i = 0; i < weights.Length; i++)
            {
                var count = weights[i] / divisor;
                if (count > 0)
                    preview.Add($"{labels[i]} ({count})");
            }
            return string.Join(" · ", preview);
        }
    }

    private static int GreatestCommonDivisor(int a, int b)
    {
        while (b != 0)
        {
            var temp = a % b;
            a = b;
            b = temp;
        }
        return a;
    }

    private void NotifyRatioUpdated()
    {
        OnPropertyChanged(nameof(SpeedRatio));
        OnPropertyChanged(nameof(StaminaRatio));
        OnPropertyChanged(nameof(PowerRatio));
        OnPropertyChanged(nameof(GutsRatio));
        OnPropertyChanged(nameof(WitRatio));
        OnPropertyChanged(nameof(TotalRatio));
        OnPropertyChanged(nameof(IsRatioInvalid));
        OnPropertyChanged(nameof(SpeedPercentage));
        OnPropertyChanged(nameof(StaminaPercentage));
        OnPropertyChanged(nameof(PowerPercentage));
        OnPropertyChanged(nameof(GutsPercentage));
        OnPropertyChanged(nameof(WitPercentage));
        OnPropertyChanged(nameof(RatioCyclePreview));
    }

    public bool RetryFailedRaceWithAlarmClock
    {
        get => ReadBool("retryFailedRaceWithAlarmClock", false);
        set => SetBool("retryFailedRaceWithAlarmClock", value);
    }

    public string NormalEventHandling
    {
        get => ReadString("normalEventHandling", "default");
        set => SetString("normalEventHandling", value);
    }

    public string NormalSkillIdsText
    {
        get => ReadIntArray("normalSkillIds");
        set
        {
            SetIntArray("normalSkillIds", value);
            SyncTargetNormalSkills();
        }
    }

    public TaskCatalogOption? SelectedNormalSkillOption
    {
        get => null;
        set
        {
            if (value is not null)
                NormalSkillIdsText = AppendId(NormalSkillIdsText, value.Id);
        }
    }

    public string IndependentTrainingFocus
    {
        get => ReadString("independentTrainingFocus", "balanced");
        set
        {
            SetString("independentTrainingFocus", value);
            OnPropertyChanged(nameof(SelectedIndependentTrainingFocusOption));
        }
    }

    public TaskSettingOption? SelectedIndependentTrainingFocusOption
    {
        get => TrainingFocusOptions.FirstOrDefault(opt => opt.Value.Equals(IndependentTrainingFocus, StringComparison.OrdinalIgnoreCase));
        set
        {
            if (value is not null)
                IndependentTrainingFocus = value.Value;
        }
    }

    public string IndependentLineupStrategy
    {
        get => ReadString("independentLineupStrategy", "pace");
        set
        {
            SetString("independentLineupStrategy", value);
            OnPropertyChanged(nameof(SelectedIndependentLineupStrategyOption));
        }
    }

    public TaskSettingOption? SelectedIndependentLineupStrategyOption
    {
        get => LineupStrategyOptions.FirstOrDefault(opt => opt.Value.Equals(IndependentLineupStrategy, StringComparison.OrdinalIgnoreCase));
        set
        {
            if (value is not null)
                IndependentLineupStrategy = value.Value;
        }
    }

    public string IndependentAgendaSelectionsText
    {
        get => ReadStringArray("independentAgendaSelections");
        set
        {
            SetStringArray("independentAgendaSelections", value);
            OnPropertyChanged(nameof(SelectedAgendaRaceCountText));
            RefreshAgendaRaceSelection();
        }
    }

    public string SelectedAgendaRaceCountText => IsEnglish
        ? $"Agenda races selected: {ParseParts(IndependentAgendaSelectionsText).Length}"
        : $"已安排日程赛事：{ParseParts(IndependentAgendaSelectionsText).Length} 场";

    public string IndependentSkillIdsText
    {
        get => ReadIntArray("independentSkillIds");
        set
        {
            SetIntArray("independentSkillIds", value);
            SyncIndependentSkillOptions();
        }
    }

    public TaskCatalogOption? SelectedIndependentSkillOption
    {
        get => null;
        set
        {
            if (value is not null)
                IndependentSkillIdsText = AppendId(IndependentSkillIdsText, value.Id);
        }
    }

    public TaskCatalogOption? SelectedIndependentAgendaRaceOption
    {
        get => null;
        set
        {
            if (value is null)
                return;
            var current = ParseParts(IndependentAgendaSelectionsText).ToHashSet(StringComparer.OrdinalIgnoreCase);
            if (current.Add(value.Id))
                IndependentAgendaSelectionsText = string.Join(Environment.NewLine, current);
        }
    }

    public bool DeleteExistingCareerData
    {
        get => ReadBool("deleteExistingCareerData", false);
        set => SetBool("deleteExistingCareerData", value);
    }

    public bool AllowMidCareerTakeover
    {
        get => ReadBool("allowMidCareerTakeover", true);
        set => SetBool("allowMidCareerTakeover", value);
    }

    public bool AutoRestoreTp
    {
        get => ReadBool("autoRestoreTp", false);
        set => SetBool("autoRestoreTp", value);
    }

    public string SupportDeckMode
    {
        get => ReadString("supportDeckMode", "auto");
        set
        {
            var normalized = SupportDeckModeOptions.Any(option => option.Value.Equals(value, StringComparison.OrdinalIgnoreCase))
                ? value
                : "auto";
            if (SupportDeckMode.Equals(normalized, StringComparison.OrdinalIgnoreCase))
                return;
            SetString("supportDeckMode", normalized);
            if (!IsManualSupportDeck && ParseParts(SupportCardIdsText).Length > 0)
                SupportCardIdsText = string.Empty;
            if (SupportDeckMode == "highest-star"
                && SupportDeckPreset.Equals("custom", StringComparison.OrdinalIgnoreCase))
            {
                SupportDeckPreset = SupportDeckComposition.Default;
            }
            OnPropertyChanged(nameof(SupportDeckPresets));
            OnPropertyChanged(nameof(SelectedSupportDeckPreset));
            OnPropertyChanged(nameof(IsManualSupportDeck));
            OnPropertyChanged(nameof(IsSupportPresetMode));
            OnPropertyChanged(nameof(SelectedSupportDeckModeOption));
        }
    }

    public TaskSettingOption? SelectedSupportDeckModeOption
    {
        get => SupportDeckModeOptions.FirstOrDefault(opt => opt.Value.Equals(SupportDeckMode, StringComparison.OrdinalIgnoreCase));
        set
        {
            if (value is not null)
                SupportDeckMode = value.Value;
        }
    }

    public bool IsManualSupportDeck => SupportDeckMode == "selected";
    public bool IsSupportPresetMode => SupportDeckMode != "auto";

    public string SupportDeckPreset
    {
        get => ReadString("supportDeckPreset", "custom");
        set
        {
            var normalized = value.Trim().ToLowerInvariant();
            if (SupportDeckPreset.Equals(normalized, StringComparison.OrdinalIgnoreCase)) return;
            SetString("supportDeckPreset", normalized);
            OnPropertyChanged(nameof(SelectedSupportDeckPreset));
        }
    }

    public bool IsSupportTypeComposition => IsSupportPresetMode
        && !SupportDeckPreset.Equals("custom", StringComparison.OrdinalIgnoreCase);
    public int SupportSpeedCount { get => ReadSupportCount("Speed"); set => SetSupportCount("Speed", value); }
    public int SupportStaminaCount { get => ReadSupportCount("Stamina"); set => SetSupportCount("Stamina", value); }
    public int SupportPowerCount { get => ReadSupportCount("Power"); set => SetSupportCount("Power", value); }
    public int SupportGutsCount { get => ReadSupportCount("Guts"); set => SetSupportCount("Guts", value); }
    public int SupportWitCount { get => ReadSupportCount("Wit"); set => SetSupportCount("Wit", value); }
    public int SupportFriendCount { get => ReadSupportCount("Friend"); set => SetSupportCount("Friend", value); }
    public int SupportTypeTotal => SupportDeckComposition.Parse(SupportDeckPreset)?.Values.Sum() ?? 0;
    public string SupportTypeCountHint => T(
        $"已分配 {SupportTypeTotal} / 6 张（包含借用卡）；友人为卡牌类型。总数必须为 6。",
        $"Assigned {SupportTypeTotal} / 6 cards (including the borrowed card). Friend is a card type. Total must be 6.");

    private int ReadSupportCount(string type) => SupportDeckComposition.Parse(SupportDeckPreset)?.GetValueOrDefault(type) ?? 0;

    private void SetSupportCount(string type, int value)
    {
        var counts = SupportDeckComposition.Parse(SupportDeckPreset) ?? new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        counts[type] = Math.Clamp(value, 0, 6);
        SupportDeckPreset = SupportDeckComposition.Encode(counts);
    }

    public string FriendSupportCardIdText
    {
        get => ReadNullableInt("friendSupportCardId");
        set
        {
            SetNullableInt("friendSupportCardId", value);
            SyncFriendCardOptions();
            OnPropertyChanged(nameof(SelectedFriendCard));
            OnPropertyChanged(nameof(SelectedFriendSupportCardOption));
        }
    }

    public string SupportCardIdsText
    {
        get => ReadIntArray("supportCardIds");
        set
        {
            SetIntArray("supportCardIds", value);
            SyncSelectedSupportCards();
        }
    }

    public string SelectedSupportCardCountText => IsEnglish
        ? $"Support cards selected: {SelectedSupportCards.Count} / 5"
        : $"已选支援卡：{SelectedSupportCards.Count} / 5";

    public string SelectedFriendSupportCardCountText => IsEnglish
        ? $"Selected {(_allFriendCardOptions.Any(option => option.IsSelected) ? 1 : 0)}/1"
        : $"已选好友支援卡：{(_allFriendCardOptions.Any(option => option.IsSelected) ? 1 : 0)}/1";

    public bool PauseOnUnknownOutcome
    {
        get => ReadBool("pauseOnUnknownOutcome", true);
        set => SetBool("pauseOnUnknownOutcome", value);
    }

    public bool AllowOptionalRaces
    {
        get => ReadBool("allowOptionalRaces", false);
        set => SetBool("allowOptionalRaces", value);
    }

    public string LegacySelectionMode
    {
        get => ReadString("legacySelectionMode", "auto");
        set
        {
            SetString("legacySelectionMode", value);
            OnPropertyChanged(nameof(IsManualLegacySelection));
            OnPropertyChanged(nameof(SelectedLegacySelectionModeOption));
        }
    }

    public TaskSettingOption? SelectedLegacySelectionModeOption
    {
        get => LegacySelectionModeOptions.FirstOrDefault(opt => opt.Value.Equals(LegacySelectionMode, StringComparison.OrdinalIgnoreCase));
        set
        {
            if (value is not null)
                LegacySelectionMode = value.Value;
        }
    }

    public bool IsManualLegacySelection => LegacySelectionMode == "manual";

    public bool UseLegacyGuest
    {
        get => ReadBool("useLegacyGuest", false);
        set => SetBool("useLegacyGuest", value);
    }

    public bool UseCachedLegacy
    {
        get => ReadBool("useCachedLegacy", true);
        set => SetBool("useCachedLegacy", value);
    }

    public string LegacyAttributeSparksText
    {
        get => ReadStringArray("legacyAttributeSparks");
        set
        {
            SetStringArray("legacyAttributeSparks", value);
            NotifyAttributeSparksChanged();
        }
    }

    public string LegacyAptitudeSparksText
    {
        get => ReadStringArray("legacyAptitudeSparks");
        set
        {
            SetStringArray("legacyAptitudeSparks", value);
            NotifyAptitudeSparksChanged();
        }
    }

    // Legacy Attribute Sparks (5)
    public bool SparkSpeed { get => HasSpark("legacyAttributeSparks", "speed"); set => ToggleSpark("legacyAttributeSparks", "speed", value); }
    public bool SparkStamina { get => HasSpark("legacyAttributeSparks", "stamina"); set => ToggleSpark("legacyAttributeSparks", "stamina", value); }
    public bool SparkPower { get => HasSpark("legacyAttributeSparks", "power"); set => ToggleSpark("legacyAttributeSparks", "power", value); }
    public bool SparkGuts { get => HasSpark("legacyAttributeSparks", "guts"); set => ToggleSpark("legacyAttributeSparks", "guts", value); }
    public bool SparkWit { get => HasSpark("legacyAttributeSparks", "wit"); set => ToggleSpark("legacyAttributeSparks", "wit", value); }

    // Legacy Aptitude Sparks (10)
    public bool SparkTurf { get => HasSpark("legacyAptitudeSparks", "turf"); set => ToggleSpark("legacyAptitudeSparks", "turf", value); }
    public bool SparkDirt { get => HasSpark("legacyAptitudeSparks", "dirt"); set => ToggleSpark("legacyAptitudeSparks", "dirt", value); }
    public bool SparkShort { get => HasSpark("legacyAptitudeSparks", "short"); set => ToggleSpark("legacyAptitudeSparks", "short", value); }
    public bool SparkMile { get => HasSpark("legacyAptitudeSparks", "mile"); set => ToggleSpark("legacyAptitudeSparks", "mile", value); }
    public bool SparkMedium { get => HasSpark("legacyAptitudeSparks", "medium"); set => ToggleSpark("legacyAptitudeSparks", "medium", value); }
    public bool SparkLong { get => HasSpark("legacyAptitudeSparks", "long"); set => ToggleSpark("legacyAptitudeSparks", "long", value); }
    public bool SparkRunner { get => HasSpark("legacyAptitudeSparks", "runner"); set => ToggleSpark("legacyAptitudeSparks", "runner", value); }
    public bool SparkLeader { get => HasSpark("legacyAptitudeSparks", "leader"); set => ToggleSpark("legacyAptitudeSparks", "leader", value); }
    public bool SparkBetweener { get => HasSpark("legacyAptitudeSparks", "betweener"); set => ToggleSpark("legacyAptitudeSparks", "betweener", value); }
    public bool SparkChaser { get => HasSpark("legacyAptitudeSparks", "chaser"); set => ToggleSpark("legacyAptitudeSparks", "chaser", value); }

    private bool HasSpark(string key, string spark)
    {
        if (_task.Settings[key] is not JsonArray array) return false;
        return array.Any(item => string.Equals(item?.GetValue<string>(), spark, StringComparison.OrdinalIgnoreCase));
    }

    private void ToggleSpark(string key, string spark, bool enabled)
    {
        var raw = key == "legacyAttributeSparks" ? LegacyAttributeSparksText : LegacyAptitudeSparksText;
        var current = ParseParts(raw).ToHashSet(StringComparer.OrdinalIgnoreCase);
        if (enabled) current.Add(spark);
        else current.Remove(spark);

        if (key == "legacyAttributeSparks")
        {
            LegacyAttributeSparksText = string.Join(Environment.NewLine, current);
        }
        else
        {
            LegacyAptitudeSparksText = string.Join(Environment.NewLine, current);
        }
    }

    private void NotifyAttributeSparksChanged()
    {
        OnPropertyChanged(nameof(SparkSpeed));
        OnPropertyChanged(nameof(SparkStamina));
        OnPropertyChanged(nameof(SparkPower));
        OnPropertyChanged(nameof(SparkGuts));
        OnPropertyChanged(nameof(SparkWit));
    }

    private void NotifyAptitudeSparksChanged()
    {
        OnPropertyChanged(nameof(SparkTurf));
        OnPropertyChanged(nameof(SparkDirt));
        OnPropertyChanged(nameof(SparkShort));
        OnPropertyChanged(nameof(SparkMile));
        OnPropertyChanged(nameof(SparkMedium));
        OnPropertyChanged(nameof(SparkLong));
        OnPropertyChanged(nameof(SparkRunner));
        OnPropertyChanged(nameof(SparkLeader));
        OnPropertyChanged(nameof(SparkBetweener));
        OnPropertyChanged(nameof(SparkChaser));
    }

    private void MigrateLegacyNormalTrainingStrategySetting()
    {
        if (!_task.Settings.ContainsKey("normalTrainingStrategy"))
            return;

        var legacyStrategy = ReadString("normalTrainingStrategy", string.Empty);
        var currentStrategy = ReadString("strategyId", "default-speed-medium");
        var strategyIdWasUnsetOrDefault = !_task.Settings.ContainsKey("strategyId")
            || currentStrategy.Equals("default-speed-medium", StringComparison.OrdinalIgnoreCase);
        if (strategyIdWasUnsetOrDefault
            && NormalTrainingStrategyOptions.Any(option => option.Value.Equals(legacyStrategy, StringComparison.OrdinalIgnoreCase)))
        {
            _task.Settings["strategyId"] = JsonValue.Create(legacyStrategy);
        }

        _task.Settings.Remove("normalTrainingStrategy");
    }

    public TaskSettingsViewModel(TaskQueueItemViewModel task)
    {
        _task = task;
        MigrateLegacyNormalTrainingStrategySetting();
        _friendCardTypeFilter = IsEnglish ? "All" : "全部";
        _manualSupportCardTypeFilter = IsEnglish ? "All" : "全部";
        _agendaYearFilter = IsEnglish ? "All" : "全部";
        _agendaSurfaceFilter = IsEnglish ? "All" : "全部";
        _agendaDistanceFilter = IsEnglish ? "All" : "全部";
        _agendaGradeFilter = IsEnglish ? "All" : "全部";
        _agendaMonthFilter = IsEnglish ? "All" : "全部";
        _agendaTurnFilter = IsEnglish ? "All" : "全部";
        _agendaDayFilter = IsEnglish ? "All" : "全部";
        _agendaTimeFilter = IsEnglish ? "All" : "全部";
        _agendaHalfFilter = IsEnglish ? "All" : "全部";
        _agendaTrackFilter = IsEnglish ? "All" : "全部";
        _agendaDirectionFilter = IsEnglish ? "All" : "全部";
        _rawSettingsJson = task.Settings.ToJsonString(JsonOptions);
        _filteredTraineeOptions = AllTraineeOptions;
        _filteredSupportCardOptions = AllSupportCardOptions;
        _filteredSkillOptions = AllSkillOptions;
        _filteredIndependentRaceOptions = AllIndependentRaceOptions;

        FilterRichTrainees();
        FilterRichSupportCards();
        InitializeFriendCardOptions();
        FilterRichFriendCards();
        FilterRichNormalSkills();
        InitializeIndependentSkillOptions();
        FilterRichIndependentSkills();
        FilterRichAgendaRaces();
        SyncSelectedSupportCards();
        SyncTargetNormalSkills();
        NormalizeTraineeSelection();
    }

    public void Refresh()
    {
        _isUpdating = true;
        _rawSettingsJson = _task.Settings.ToJsonString(JsonOptions);
        OnPropertyChanged(nameof(RawSettingsJson));
        NotifyAllTypedProperties();
        SyncSelectedSupportCards();
        SyncFriendCardOptions();
        SyncTargetNormalSkills();
        SyncIndependentSkillOptions();
        RefreshAgendaRaceSelection();
        _isUpdating = false;
    }

    // Support Deck commands
    [RelayCommand]
    public void AddSupportCard(SupportCardCatalogItem card)
    {
        if (!card.IsAvailable)
            return;
        var currentIds = ParseParts(SupportCardIdsText)
            .Where(id => SupportCardOptions.Any(option => option.Id.Equals(id, StringComparison.OrdinalIgnoreCase)))
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .ToList();
        if (currentIds.Count < 5
            && !currentIds.Contains(card.SupportCardId.ToString(CultureInfo.InvariantCulture), StringComparer.OrdinalIgnoreCase))
        {
            currentIds.Add(card.SupportCardId.ToString(CultureInfo.InvariantCulture));
            SupportCardIdsText = string.Join(", ", currentIds);
        }
    }

    [RelayCommand]
    public void RemoveSupportCard(SupportCardCatalogItem card)
    {
        var currentIds = ParseParts(SupportCardIdsText).ToList();
        currentIds.RemoveAll(id => id.Equals(card.SupportCardId.ToString(CultureInfo.InvariantCulture), StringComparison.OrdinalIgnoreCase));
        SupportCardIdsText = string.Join(", ", currentIds);
    }

    [RelayCommand]
    public void ClearTrainee()
    {
        SelectedTraineeItem = null;
    }

    private void SyncSelectedSupportCards()
    {
        SelectedSupportCards.Clear();
        var currentIds = ParseParts(SupportCardIdsText);
        foreach (var id in currentIds)
        {
            var card = UmaCatalogService.FindSupportCard(id);
            if (card is { IsAvailable: true })
                SelectedSupportCards.Add(card);
        }
        OnPropertyChanged(nameof(SelectedSupportCardCountText));
    }

    // Normal Skills commands
    [RelayCommand]
    public void AddSelectedNormalSkill()
    {
        if (SelectedAvailableNormalSkill is not { IsIndependentSelectable: true } skill) return;
        var current = ParseParts(NormalSkillIdsText).ToList();
        if (!current.Contains(skill.SkillId.ToString(CultureInfo.InvariantCulture), StringComparer.OrdinalIgnoreCase))
        {
            current.Add(skill.SkillId.ToString(CultureInfo.InvariantCulture));
            NormalSkillIdsText = string.Join(", ", current);
        }
    }

    [RelayCommand]
    public void RemoveSelectedNormalSkill()
    {
        if (SelectedTargetNormalSkill is not { } skill) return;
        var current = ParseParts(NormalSkillIdsText).ToList();
        current.RemoveAll(id => id.Equals(skill.SkillId.ToString(CultureInfo.InvariantCulture), StringComparison.OrdinalIgnoreCase));
        NormalSkillIdsText = string.Join(", ", current);
    }

    [RelayCommand]
    public void MoveNormalSkillUp()
    {
        if (SelectedTargetNormalSkill is not { } skill) return;
        var idx = TargetNormalSkills.IndexOf(skill);
        if (idx > 0)
        {
            var current = ParseParts(NormalSkillIdsText).ToList();
            var item = current[idx];
            current.RemoveAt(idx);
            current.Insert(idx - 1, item);
            NormalSkillIdsText = string.Join(", ", current);
            SelectedTargetNormalSkill = skill;
        }
    }

    [RelayCommand]
    public void MoveNormalSkillDown()
    {
        if (SelectedTargetNormalSkill is not { } skill) return;
        var idx = TargetNormalSkills.IndexOf(skill);
        if (idx >= 0 && idx < TargetNormalSkills.Count - 1)
        {
            var current = ParseParts(NormalSkillIdsText).ToList();
            var item = current[idx];
            current.RemoveAt(idx);
            current.Insert(idx + 1, item);
            NormalSkillIdsText = string.Join(", ", current);
            SelectedTargetNormalSkill = skill;
        }
    }

    private void SyncTargetNormalSkills()
    {
        TargetNormalSkills.Clear();
        var currentIds = ParseParts(NormalSkillIdsText);
        foreach (var id in currentIds)
        {
            var skill = UmaCatalogService.FindSkill(id) ??
                (int.TryParse(id, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsedId)
                    ? new SkillCatalogItem(parsedId, IsEnglish ? $"Skill #{parsedId}" : $"技能 #{parsedId}", T("常规", "Career"), 120, string.Empty)
                      { AvailableInGlobal = true, SingleModeEnabled = true, NeedSkillPoint = 120 }
                    : null);
            if (skill is { IsIndependentSelectable: true })
                TargetNormalSkills.Add(skill);
        }
        OnPropertyChanged(nameof(TargetNormalSkillCountText));
    }

    public string TargetNormalSkillCountText => IsEnglish
        ? $"Target skills selected: {TargetNormalSkills.Count}"
        : $"已选目标技能：{TargetNormalSkills.Count}";

    // Independent Skills commands
    [RelayCommand]
    public void ResetIndependentSkills()
    {
        IndependentSkillIdsText = string.Empty;
        IndependentSkillSearchText = string.Empty;
    }

    private void InitializeIndependentSkillOptions()
    {
        _allIndependentSkillOptions.Clear();
        foreach (var skill in UmaCatalogService.Skills
                     .Where(item => item.SkillId > 0 && !string.IsNullOrWhiteSpace(item.Name))
                     .OrderBy(item => item.Name, StringComparer.OrdinalIgnoreCase)
                     .ThenBy(item => item.SkillId))
        {
            _allIndependentSkillOptions.Add(new IndependentSkillOptionViewModel(
                skill,
                skill.IsIndependentSelectable,
                false,
                OnIndependentSkillToggled));
        }
        SyncIndependentSkillOptions();
    }

    private void OnIndependentSkillToggled()
    {
        if (_isSyncingIndependentSkills)
            return;

        IndependentSkillIdsText = string.Join(", ", _allIndependentSkillOptions
            .Where(item => item.IsSelected)
            .Select(item => item.Skill.SkillId.ToString(CultureInfo.InvariantCulture)));
    }

    private void SyncIndependentSkillOptions()
    {
        var selectedIds = ParseParts(IndependentSkillIdsText)
            .Select(id => int.TryParse(id, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsedId) ? parsedId : 0)
            .Where(id => id > 0)
            .ToHashSet();

        _isSyncingIndependentSkills = true;
        foreach (var option in _allIndependentSkillOptions)
            option.IsSelected = selectedIds.Contains(option.Skill.SkillId) && option.IsExecutable;
        _isSyncingIndependentSkills = false;
        OnPropertyChanged(nameof(SelectedIndependentSkillCountText));
    }

    public string SelectedIndependentSkillCountText => IsEnglish
        ? $"Skills to add: {_allIndependentSkillOptions.Count(item => item.IsSelected)}"
        : $"待添加技能：{_allIndependentSkillOptions.Count(item => item.IsSelected)}";

    // Independent Agenda commands
    [RelayCommand]
    public void ResetAgenda()
    {
        IndependentAgendaSelectionsText = string.Empty;
    }

    [RelayCommand]
    public void ResetAgendaFilters()
    {
        var all = IsEnglish ? "All" : "全部";
        AgendaYearFilter = all;
        AgendaMonthFilter = all;
        AgendaTurnFilter = all;
        AgendaDayFilter = all;
        AgendaTimeFilter = all;
        AgendaHalfFilter = all;
        AgendaSurfaceFilter = all;
        AgendaDistanceFilter = all;
        AgendaTrackFilter = all;
        AgendaDirectionFilter = all;
        AgendaGradeFilter = all;
    }

    private void OnAgendaRaceToggled(string raceKey, bool isSelected)
    {
        var current = ParseParts(IndependentAgendaSelectionsText).ToHashSet(StringComparer.OrdinalIgnoreCase);
        if (isSelected) current.Add(raceKey);
        else current.Remove(raceKey);
        IndependentAgendaSelectionsText = string.Join(Environment.NewLine, current);
    }

    private void RefreshAgendaRaceSelection()
    {
        var current = ParseParts(IndependentAgendaSelectionsText).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (var item in _richFilteredAgendaRaces)
        {
            item.IsSelected = current.Contains(item.Race.Key);
        }
    }

    // Filter Helpers
    private void FilterRichTrainees()
    {
        var query = TraineeSearchText.Trim();
        _richFilteredTrainees = UmaCatalogService.Trainees
            .Where(t => t.IsAvailable && t.HasRunnerTemplate)
            .Where(t => string.IsNullOrWhiteSpace(query)
                || t.DisplayName.Contains(query, StringComparison.OrdinalIgnoreCase)
                || t.NameJp.Contains(query, StringComparison.OrdinalIgnoreCase))
            .OrderBy(t => t.NameEn, StringComparer.OrdinalIgnoreCase)
            .ThenBy(t => t.TraineeId)
            .ToList();
    }

    private void FilterRichSupportCards()
    {
        var query = SupportCardSearchText.Trim();
        var type = ManualSupportCardTypeFilter;
        _richFilteredSupportCards = UmaCatalogService.SupportCards
            .Where(c => c.IsAvailable)
            .Where(c => (string.IsNullOrWhiteSpace(query) || c.DisplayName.Contains(query, StringComparison.OrdinalIgnoreCase))
                && (IsAllFilter(type) || c.Type.Equals(type, StringComparison.OrdinalIgnoreCase)))
            .OrderBy(c => c.Type, StringComparer.OrdinalIgnoreCase)
            .ThenBy(c => c.NameEn, StringComparer.OrdinalIgnoreCase)
            .ThenBy(c => c.SupportCardId)
            .ToList();
    }

    private void FilterRichFriendCards()
    {
        var query = FriendCardSearchText.Trim();
        var type = FriendCardTypeFilter;
        _richFilteredFriendCards = _allFriendCardOptions
            .Where(option => (string.IsNullOrWhiteSpace(query)
                    || option.Label.Contains(query, StringComparison.OrdinalIgnoreCase)
                    || option.SupportCardId.ToString(CultureInfo.InvariantCulture).Contains(query, StringComparison.OrdinalIgnoreCase))
                && (IsAllFilter(type) || option.Type.Equals(type, StringComparison.OrdinalIgnoreCase)))
            .ToList();
    }

    private void InitializeFriendCardOptions()
    {
        _allFriendCardOptions.Clear();
        foreach (var card in UmaCatalogService.SupportCards
                     .Where(item => item.IsAvailable)
                     .OrderBy(item => item.Type, StringComparer.OrdinalIgnoreCase)
                     .ThenBy(item => item.NameEn, StringComparer.OrdinalIgnoreCase)
                     .ThenBy(item => item.SupportCardId))
        {
            _allFriendCardOptions.Add(new FriendSupportCardOptionViewModel(
                card,
                false,
                OnFriendCardOptionToggled));
        }
        if (!string.IsNullOrWhiteSpace(FriendSupportCardIdText)
            && !_allFriendCardOptions.Any(option => option.SupportCardId.ToString(CultureInfo.InvariantCulture) == FriendSupportCardIdText))
        {
            FriendSupportCardIdText = string.Empty;
        }
        else
        {
            SyncFriendCardOptions();
        }
    }

    private void NormalizeTraineeSelection()
    {
        if (!IsCareerTraining && !IsDailyRace)
            return;
        if (!string.IsNullOrWhiteSpace(TraineeIdText)
            && !UmaCatalogService.Trainees.Any(item => item.TraineeId.ToString(CultureInfo.InvariantCulture) == TraineeIdText
                && item.IsAvailable && item.HasRunnerTemplate))
        {
            TraineeIdText = string.Empty;
        }
    }

    private void OnFriendCardOptionToggled(int supportCardId, bool isSelected)
    {
        if (_isSyncingFriendCardOptions)
            return;

        if (isSelected)
        {
            FriendSupportCardIdText = supportCardId.ToString(CultureInfo.InvariantCulture);
        }
        else if (int.TryParse(FriendSupportCardIdText, NumberStyles.Integer, CultureInfo.InvariantCulture, out var selectedId)
                 && selectedId == supportCardId)
        {
            FriendSupportCardIdText = string.Empty;
        }
    }

    private void SyncFriendCardOptions()
    {
        var hasSelection = int.TryParse(FriendSupportCardIdText, NumberStyles.Integer, CultureInfo.InvariantCulture, out var selectedId)
            && selectedId > 0
            && _allFriendCardOptions.Any(option => option.SupportCardId == selectedId);
        _isSyncingFriendCardOptions = true;
        foreach (var option in _allFriendCardOptions)
            option.IsSelected = hasSelection && option.SupportCardId == selectedId;
        _isSyncingFriendCardOptions = false;
        OnPropertyChanged(nameof(SelectedFriendSupportCardCountText));
    }

    private void FilterRichNormalSkills()
    {
        var query = NormalSkillSearchText.Trim();
        _richFilteredNormalSkills = UmaCatalogService.Skills
            .Where(s => s.IsIndependentSelectable)
            .Where(s => string.IsNullOrWhiteSpace(query)
                || s.IndependentDisplayName.Contains(query, StringComparison.OrdinalIgnoreCase)
                || s.SkillId.ToString(CultureInfo.InvariantCulture).Contains(query, StringComparison.OrdinalIgnoreCase)
                || s.SearchTerms.Any(term => term.Contains(query, StringComparison.OrdinalIgnoreCase)))
            .OrderBy(s => s.Name, StringComparer.OrdinalIgnoreCase)
            .ThenBy(s => s.SkillId)
            .ToList();
    }

    private void FilterRichIndependentSkills()
    {
        var query = IndependentSkillSearchText.Trim();
        _richFilteredIndependentSkills = _allIndependentSkillOptions
            .Where(option => string.IsNullOrWhiteSpace(query)
                || option.Skill.IndependentDisplayName.Contains(query, StringComparison.OrdinalIgnoreCase)
                || option.Skill.SkillId.ToString(CultureInfo.InvariantCulture).Contains(query, StringComparison.OrdinalIgnoreCase)
                || option.Skill.SearchTerms.Any(term => term.Contains(query, StringComparison.OrdinalIgnoreCase)))
            .ToList();
    }

    private void FilterRichAgendaRaces()
    {
        var query = AgendaSearchText.Trim();
        var selectedKeys = ParseParts(IndependentAgendaSelectionsText).ToHashSet(StringComparer.OrdinalIgnoreCase);

        _richFilteredAgendaRaces = UmaCatalogService.IndependentRaces
            .Where(r => MatchesAgendaSearch(r, query)
                && MatchesAgendaFilter(AgendaYearFilter, r.Year)
                && MatchesAgendaFilter(AgendaMonthFilter, r.Month.ToString(CultureInfo.InvariantCulture))
                && MatchesAgendaFilter(AgendaTurnFilter, r.Turn)
                && MatchesAgendaFilter(AgendaDayFilter, r.Day.ToString(CultureInfo.InvariantCulture))
                && MatchesAgendaFilter(AgendaTimeFilter, r.TimeName)
                && MatchesAgendaFilter(AgendaHalfFilter, r.Half)
                && MatchesAgendaFilter(AgendaSurfaceFilter, r.EffectiveSurface)
                && MatchesAgendaFilter(AgendaDistanceFilter, r.Distance)
                && MatchesAgendaFilter(AgendaTrackFilter, r.Track)
                && MatchesAgendaFilter(AgendaDirectionFilter, r.Direction)
                && MatchesAgendaFilter(AgendaGradeFilter, r.Grade))
            .OrderBy(r => r.Year, StringComparer.OrdinalIgnoreCase)
            .ThenBy(r => r.Turn, StringComparer.OrdinalIgnoreCase)
            .ThenBy(r => r.RaceName, StringComparer.OrdinalIgnoreCase)
            .Select(r =>
            {
                var hasPickerEntry = UmaCatalogService.IsIndependentRaceExecutable(r);
                var raceCardPath = hasPickerEntry ? UmaCatalogService.FindIndependentRaceCardPath(r) : null;
                var isExecutable = raceCardPath is not null;
                return new IndependentAgendaRaceItemViewModel(
                    r,
                    selectedKeys.Contains(r.Key),
                    isExecutable,
                    raceCardPath,
                    OnAgendaRaceToggled);
            })
            .ToList();
    }

    private static bool MatchesAgendaSearch(IndependentRaceCatalogItem race, string query)
    {
        if (string.IsNullOrWhiteSpace(query))
            return true;

        return new[]
            {
                race.DisplayName,
                race.Key,
                race.Month.ToString(CultureInfo.InvariantCulture),
                race.Distance,
                race.RaceId.ToString(CultureInfo.InvariantCulture),
                race.Day.ToString(CultureInfo.InvariantCulture),
                race.TimeName,
                race.EffectiveSurface,
                race.Direction,
                race.Track,
                race.LengthM,
                race.Grade,
                race.Half,
            }
            .Any(value => value.Contains(query, StringComparison.OrdinalIgnoreCase));
    }

    private static bool MatchesAgendaFilter(string selected, string actual) =>
        IsAllFilter(selected)
        || actual.Equals(selected, StringComparison.OrdinalIgnoreCase);

    private static string AppendId(string existing, string id)
    {
        var values = ParseParts(existing).ToList();
        if (!values.Contains(id, StringComparer.OrdinalIgnoreCase))
            values.Add(id);
        return string.Join(", ", values);
    }

    private void SetString(string key, string? value) => UpdateSetting(key, JsonValue.Create(value ?? string.Empty));

    private void SetBool(string key, bool value) => UpdateSetting(key, JsonValue.Create(value));

    private void SetNullableInt(string key, string? value)
    {
        var normalized = value?.Trim();
        if (string.IsNullOrEmpty(normalized))
            UpdateSetting(key, null);
        else if (int.TryParse(normalized, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed) && parsed > 0)
            UpdateSetting(key, JsonValue.Create(parsed));
    }

    private void SetInt(string key, string? value, int minimum, int maximum)
    {
        if (int.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed))
            UpdateSetting(key, JsonValue.Create(Math.Clamp(parsed, minimum, maximum)));
    }

    private void SetRatio(string key, string? value)
    {
        if (!int.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed))
            return;
        var ratio = _task.Settings["normalTrainingRatio"] as JsonObject ?? new JsonObject();
        ratio[key] = JsonValue.Create(Math.Clamp(parsed, 0, 100));
        UpdateSetting("normalTrainingRatio", ratio);
    }

    private void SetIntArray(string key, string? value)
    {
        var values = ParseParts(value)
            .Select(part => int.TryParse(part, NumberStyles.Integer, CultureInfo.InvariantCulture, out var id) ? id : 0)
            .Where(id => id > 0)
            .Distinct()
            .Select(id => (JsonNode?)JsonValue.Create(id));
        UpdateSetting(key, new JsonArray(values.ToArray()));
    }

    private void SetStringArray(string key, string? value)
    {
        var values = ParseParts(value)
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .Select(item => (JsonNode?)JsonValue.Create(item));
        UpdateSetting(key, new JsonArray(values.ToArray()));
    }

    private void UpdateSetting(string key, JsonNode? value)
    {
        if (_isUpdating)
            return;
        _task.Settings[key] = value?.DeepClone();
        RefreshRawJson();
        NotifyAllTypedProperties();
        NotifyValidationChanged();
        SettingsChanged?.Invoke(this, EventArgs.Empty);
    }

    private string ReadString(string key, string fallback)
    {
        try { return _task.Settings[key]?.GetValue<string>() ?? fallback; }
        catch (InvalidOperationException) { return fallback; }
        catch (FormatException) { return fallback; }
    }

    private bool ReadBool(string key, bool fallback)
    {
        try { return _task.Settings[key]?.GetValue<bool>() ?? fallback; }
        catch (InvalidOperationException) { return fallback; }
        catch (FormatException) { return fallback; }
    }

    private int ReadInt(string key, int fallback)
    {
        try { return _task.Settings[key]?.GetValue<int>() ?? fallback; }
        catch (InvalidOperationException) { return fallback; }
        catch (FormatException) { return fallback; }
    }

    private string ReadNullableInt(string key)
    {
        try { return _task.Settings[key]?.GetValue<int>().ToString(CultureInfo.InvariantCulture) ?? string.Empty; }
        catch (InvalidOperationException) { return string.Empty; }
        catch (FormatException) { return string.Empty; }
    }

    private int ReadRatio(string key, int fallback)
    {
        try { return (_task.Settings["normalTrainingRatio"] as JsonObject)?[key]?.GetValue<int>() ?? fallback; }
        catch (InvalidOperationException) { return fallback; }
        catch (FormatException) { return fallback; }
    }

    private string ReadIntArray(string key)
    {
        if (_task.Settings[key] is not JsonArray array)
            return string.Empty;
        return string.Join(", ", array.Select(item =>
        {
            try { return item?.GetValue<int>().ToString(CultureInfo.InvariantCulture); }
            catch (InvalidOperationException) { return null; }
            catch (FormatException) { return null; }
        }).Where(item => !string.IsNullOrWhiteSpace(item)));
    }

    private string ReadStringArray(string key)
    {
        if (_task.Settings[key] is not JsonArray array)
            return string.Empty;
        return string.Join(Environment.NewLine, array.Select(item =>
        {
            try { return item?.GetValue<string>(); }
            catch (InvalidOperationException) { return null; }
            catch (FormatException) { return null; }
        }).Where(item => !string.IsNullOrWhiteSpace(item)));
    }

    private static string[] ParseParts(string? value) => (value ?? string.Empty)
        .Split([',', ';', '\r', '\n'], StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);

    private static TaskCatalogOption[] Filter(IReadOnlyList<TaskCatalogOption> options, string query)
    {
        if (string.IsNullOrWhiteSpace(query))
            return options.ToArray();
        return options.Where(option => option.DisplayName.Contains(query, StringComparison.OrdinalIgnoreCase)
            || option.Id.Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray();
    }

    private void NotifyValidationChanged()
    {
        OnPropertyChanged(nameof(ValidationMessage));
        OnPropertyChanged(nameof(IsValid));
    }

    private string GetValidationMessage()
    {
        if (!HasValidFieldTypes())
            return T("配置中有字段类型不正确，请检查高级 JSON。", "A setting has an invalid type. Check the advanced JSON.");
        if (IsDefinitionTask && !IsResourceFile(DefinitionPath))
            return T("管线文件不存在或路径无效。", "The pipeline file does not exist or the path is invalid.");

        if (IsDailyRace)
        {
            if (!int.TryParse(RaceCountText, NumberStyles.Integer, CultureInfo.InvariantCulture, out var dailyRaceCount) || dailyRaceCount is < 1 or > 6)
                return T("每日竞赛数量必须是 1 到 6。", "Daily Race count must be between 1 and 6.");
            if (!DailyRaceModes.Contains(DailyRaceMode, StringComparer.OrdinalIgnoreCase))
                return T("每日竞赛奖励类型不受支持。", "The selected Daily Race reward type is not supported.");
            if (!DailyRaceDifficulties.Contains(DailyRaceDifficulty, StringComparer.OrdinalIgnoreCase))
                return T("每日竞赛难度不受支持。", "The selected Daily Race difficulty is not supported.");
            if (!string.IsNullOrWhiteSpace(TraineeIdText) && !TraineeOptions.Any(option => option.Id == TraineeIdText))
                return T("所选马娘 ID 不在当前可用数据库中。", "The selected trainee ID is not in the available database.");
        }

        if (IsTeamRace && (!int.TryParse(RaceCountText, NumberStyles.Integer, CultureInfo.InvariantCulture, out var teamRaceCount) || teamRaceCount is < 1 or > 5))
            return T("队伍竞技场数量必须是 1 到 5。", "Team Race count must be between 1 and 5.");

        if (!IsCareerTraining)
            return string.Empty;

        if (SelectedCareerScenario is { IsAvailable: false } pendingScenario)
            return T($"{pendingScenario.DisplayName} 的育成资源包还在开发中，暂时不能运行。",
                $"The {pendingScenario.DisplayName} Career package is still in development and cannot run yet.");
        if (!IsResourceFile(ManifestPath)) return T("育成剧本 Manifest 文件不存在或路径无效。", "The Career scenario manifest does not exist or the path is invalid.");
        if (!CareerModes.Contains(CareerMode, StringComparer.OrdinalIgnoreCase)) return T("育成模式不受支持。", "The selected Career mode is not supported.");
        if (!int.TryParse(RunCountText, NumberStyles.Integer, CultureInfo.InvariantCulture, out var runCount) || runCount < 1)
            return T("育成轮数必须是正整数。", "Run count must be a positive whole number.");

        if (CareerMode.Equals("normal", StringComparison.OrdinalIgnoreCase))
        {
            if (string.IsNullOrWhiteSpace(StrategyId)) return T("请输入策略 ID。", "Enter a strategy ID.");
            if (!LineupStrategies.Contains(NormalLineupStrategy, StringComparer.OrdinalIgnoreCase)) return T("所选跑法不受支持。", "The selected running style is not supported.");
            if (SpeedRatio + StaminaRatio + PowerRatio + GutsRatio + WitRatio <= 0)
                return T("训练权重总和必须大于 0。", "The training weight total must be greater than 0.");
            if (NormalTrainingStrategy.Equals("custom-ratio", StringComparison.OrdinalIgnoreCase) && TotalRatio <= 0)
                return T("自定义训练比例总和必须大于 0。", "The custom training ratio total must be greater than 0.");
        }

        if (CareerMode.Equals("independent", StringComparison.OrdinalIgnoreCase))
        {
            if (!TrainingFocuses.Contains(IndependentTrainingFocus, StringComparer.OrdinalIgnoreCase)) return T("训练侧重不受支持。", "The selected training focus is not supported.");
            if (!LineupStrategies.Contains(IndependentLineupStrategy, StringComparer.OrdinalIgnoreCase)) return T("独立育成跑法不受支持。", "The selected Independent Training running style is not supported.");
        }

        if (SupportDeckMode.Equals("auto", StringComparison.OrdinalIgnoreCase))
            return string.Empty;

        var requiredTypes = SupportDeckComposition.Parse(SupportDeckPreset);
        if (IsSupportTypeComposition && (requiredTypes is null || requiredTypes.Values.Sum() != 6))
            return T("支援卡各类型数量总和必须为 6。", "Support card type counts must total 6.");
        if (SupportDeckMode == "highest-star" && requiredTypes is null)
            return T("请配置支援卡类型数量。", "Configure the support card type counts.");
        var legacyFriendSlot = SupportDeckPreset.Equals("speed2-stamina1-power1-wit1-friend1", StringComparison.OrdinalIgnoreCase);
        if (SupportDeckMode.Equals("highest-star", StringComparison.OrdinalIgnoreCase))
        {
            if (!string.IsNullOrWhiteSpace(FriendSupportCardIdText))
            {
                var friend = SupportCardOptions.FirstOrDefault(option => option.Id == FriendSupportCardIdText);
                if (friend is null) return T("好友支援卡 ID 无效或不可用。", "The friend support card ID is invalid or unavailable.");
                if (requiredTypes is not null && !legacyFriendSlot
                    && (!requiredTypes.TryGetValue(friend.Category ?? string.Empty, out var required) || required == 0))
                    return T("好友支援卡类型与当前类型配置不匹配。", "The borrowed support card type does not match the configured composition.");
            }
            return string.Empty;
        }

        var ids = ParseParts(SupportCardIdsText).ToArray();
        var friendId = FriendSupportCardIdText;
        if (ids.Distinct(StringComparer.OrdinalIgnoreCase).Count() != ids.Length)
            return T("支援卡列表中有重复 ID。", "The support card list contains duplicate IDs.");
        if (ids.Length is not (5 or 6) || (!string.IsNullOrWhiteSpace(friendId) && ids.Length != 5))
            return T("自选卡组需要 5 张卡加可选好友卡，或不带好友卡时使用 6 张卡。", "A manual deck needs five cards plus an optional friend card, or six cards without a friend card.");

        var selected = ids.Select(id => SupportCardOptions.FirstOrDefault(option => option.Id == id)).ToArray();
        if (selected.Any(option => option is null)) return T("支援卡列表包含无效或不可用的 ID。", "The support card list contains invalid or unavailable IDs.");
        var deckTypes = selected.Select(option => option!.Category ?? string.Empty).ToList();
        if (!string.IsNullOrWhiteSpace(friendId))
        {
            if (ids.Contains(friendId, StringComparer.OrdinalIgnoreCase)) return T("好友支援卡不能与卡组中的支援卡重复。", "The friend support card cannot duplicate a card in the deck.");
            var friend = SupportCardOptions.FirstOrDefault(option => option.Id == friendId);
            if (friend is null) return T("好友支援卡 ID 无效或不可用。", "The friend support card ID is invalid or unavailable.");
            if (requiredTypes is not null && !legacyFriendSlot
                && (!requiredTypes.TryGetValue(friend.Category ?? string.Empty, out var required) || required == 0))
                return T("好友支援卡类型与当前类型配置不匹配。", "The borrowed support card type does not match the configured composition.");
            deckTypes.Add(legacyFriendSlot ? "Friend" : friend.Category ?? string.Empty);
        }

        if (requiredTypes is not null)
        {
            var actual = deckTypes.GroupBy(type => type, StringComparer.OrdinalIgnoreCase)
                .ToDictionary(group => group.Key, group => group.Count(), StringComparer.OrdinalIgnoreCase);
            if (!requiredTypes.All(pair => actual.GetValueOrDefault(pair.Key) == pair.Value)
                || actual.Values.Sum() != 6)
                return T("所选支援卡类型不符合当前卡组类型配置。", "The selected support cards do not match the configured type counts.");
        }
        return string.Empty;
    }

    private void RefreshRawJson()
    {
        _isUpdating = true;
        _rawSettingsJson = _task.Settings.ToJsonString(JsonOptions);
        OnPropertyChanged(nameof(RawSettingsJson));
        _isUpdating = false;
    }

    private void NotifyAllTypedProperties()
    {
        foreach (var property in new[]
        {
            nameof(PackageId), nameof(ActivityName), nameof(DefinitionPath), nameof(RaceCountText),
            nameof(StopWhenTicketsEmpty), nameof(DailyRaceMode), nameof(DailyRaceDifficulty),
            nameof(TraineeIdText), nameof(SelectedTraineeItem), nameof(ManifestPath), nameof(CareerMode),
            nameof(SelectedCareerScenarioOption), nameof(CareerScenarioHint), nameof(IsNormalCareer), nameof(IsIndependentCareer), nameof(RunCountText),
            nameof(StrategyId), nameof(NormalLineupStrategy), nameof(NormalTrainingStrategy),
            nameof(IsCustomNormalTrainingStrategy), nameof(NormalTrainingSpeedText),
            nameof(NormalTrainingStaminaText), nameof(NormalTrainingPowerText), nameof(NormalTrainingGutsText),
            nameof(NormalTrainingWitText), nameof(RetryFailedRaceWithAlarmClock), nameof(NormalEventHandling),
            nameof(NormalSkillIdsText), nameof(IndependentTrainingFocus), nameof(IndependentLineupStrategy),
            nameof(IndependentAgendaSelectionsText), nameof(IndependentSkillIdsText),
            nameof(DeleteExistingCareerData), nameof(AllowMidCareerTakeover), nameof(AutoRestoreTp), nameof(SupportDeckMode),
            nameof(IsManualSupportDeck), nameof(IsSupportPresetMode), nameof(SupportDeckPreset),
            nameof(SupportDeckPresets), nameof(IsSupportTypeComposition), nameof(SupportSpeedCount),
            nameof(SupportStaminaCount), nameof(SupportPowerCount), nameof(SupportGutsCount),
            nameof(SupportWitCount), nameof(SupportFriendCount), nameof(SupportTypeTotal), nameof(SupportTypeCountHint),
            nameof(FriendSupportCardIdText), nameof(SelectedFriendCard), nameof(SupportCardIdsText),
            nameof(PauseOnUnknownOutcome), nameof(AllowOptionalRaces), nameof(LegacySelectionMode),
            nameof(IsManualLegacySelection), nameof(UseLegacyGuest), nameof(UseCachedLegacy),
            nameof(LegacyAttributeSparksText), nameof(LegacyAptitudeSparksText),
            nameof(IsCareerTraining), nameof(IsDailyRace), nameof(IsTeamRace), nameof(IsDefinitionTask),
            nameof(SelectedTraineeOption), nameof(SelectedNormalSkillOption),
            nameof(SelectedIndependentSkillOption), nameof(SelectedSupportCardOption),
            nameof(SelectedFriendSupportCardOption), nameof(SelectedIndependentAgendaRaceOption),
            nameof(SelectedSupportDeckPreset), nameof(FilteredTraineeOptions),
            nameof(FilteredSupportCardOptions), nameof(FilteredSkillOptions),
            nameof(FilteredIndependentRaceOptions), nameof(RichFilteredTrainees),
            nameof(RichFilteredSupportCards), nameof(RichFilteredFriendCards),
            nameof(RichFilteredNormalSkills), nameof(RichFilteredIndependentSkills),
            nameof(RichFilteredAgendaRaces), nameof(SelectedSupportCardCountText), nameof(SelectedFriendSupportCardCountText),
            nameof(TargetNormalSkillCountText), nameof(SelectedIndependentSkillCountText),
            nameof(SelectedAgendaRaceCountText), nameof(SelectedCareerModeOption),
            nameof(SelectedSupportDeckModeOption), nameof(SelectedLegacySelectionModeOption),
            nameof(SelectedNormalTrainingStrategyOption), nameof(SelectedNormalLineupStrategyOption),
            nameof(SelectedIndependentLineupStrategyOption), nameof(SelectedIndependentTrainingFocusOption),
            nameof(SelectedDailyRaceModeOption), nameof(SelectedDailyRaceDifficultyOption),
        })
        {
            OnPropertyChanged(property);
        }

        NotifyRatioUpdated();
        NotifyAttributeSparksChanged();
        NotifyAptitudeSparksChanged();
    }

    private bool HasValidFieldTypes()
    {
        try
        {
            _ = PackageId;
            _ = ActivityName;
            _ = DefinitionPath;
            _ = RaceCountText;
            _ = StopWhenTicketsEmpty;
            _ = DailyRaceMode;
            _ = DailyRaceDifficulty;
            _ = TraineeIdText;
            _ = ManifestPath;
            _ = CareerMode;
            _ = RunCountText;
            _ = StrategyId;
            _ = NormalLineupStrategy;
            _ = NormalTrainingSpeedText;
            _ = NormalTrainingStaminaText;
            _ = NormalTrainingPowerText;
            _ = NormalTrainingGutsText;
            _ = NormalTrainingWitText;
            _ = RetryFailedRaceWithAlarmClock;
            _ = NormalEventHandling;
            _ = NormalSkillIdsText;
            _ = IndependentTrainingFocus;
            _ = IndependentLineupStrategy;
            _ = IndependentAgendaSelectionsText;
            _ = IndependentSkillIdsText;
            _ = DeleteExistingCareerData;
            _ = AllowMidCareerTakeover;
            _ = AutoRestoreTp;
            _ = SupportDeckMode;
            _ = SupportDeckPreset;
            _ = FriendSupportCardIdText;
            _ = SupportCardIdsText;
            _ = PauseOnUnknownOutcome;
            _ = AllowOptionalRaces;
            _ = LegacySelectionMode;
            _ = UseLegacyGuest;
            _ = UseCachedLegacy;
            _ = LegacyAttributeSparksText;
            _ = LegacyAptitudeSparksText;
            return true;
        }
        catch (Exception)
        {
            return false;
        }
    }

    private static bool IsResourceFile(string path)
    {
        if (string.IsNullOrWhiteSpace(path)) return false;
        var full = PlatformPaths.ResolveActiveResourcePath(path);
        return File.Exists(full);
    }
}

public sealed record TaskCatalogOption(string Id, string DisplayName, string? Category = null);
public sealed record TaskSettingOption(string Value, string Label, GameIconKind? Icon = null);

internal static class TaskCatalogData
{
    public static TaskCatalogOption[] LoadTrainees() => LoadRows(
        Path.Combine("uma", "database", "global", "trainees.json"),
        null,
        item => (ReadString(item, "trainee_id"), ReadString(item, "name_en")),
        availableOnly: true);

    public static TaskCatalogOption[] LoadSupportCards() => LoadRawRows(
            Path.Combine("uma", "database", "global", "support_cards.json"), null)
        .Where(item => ReadBool(item, "available", true))
        .Select(item => new TaskCatalogOption(
            ReadString(item, "support_card_id"),
            $"{ReadString(item, "name_en")}  (#{ReadString(item, "support_card_id")})",
            ReadString(item, "type")))
        .Where(item => !string.IsNullOrWhiteSpace(item.Id) && !string.IsNullOrWhiteSpace(item.DisplayName))
        .ToArray();

    public static TaskCatalogOption[] LoadSkills() => LoadRows(
        Path.Combine("uma", "database", "global", "skills.json"),
        "skills",
        item => (ReadString(item, "skillId"), ReadString(item, "skillName")),
        availableOnly: true,
        singleModeOnly: true);

    public static TaskCatalogOption[] LoadIndependentRaces()
    {
        var rows = LoadRawRows(Path.Combine("hachimi", "ura", "independent_training", "races.global.json"), "races");
        return rows.Where(item => ReadBool(item, "gameAvailable", true)).Select(item =>
        {
            var year = ReadString(item, "year");
            var turn = ReadString(item, "turn");
            var name = ReadString(item, "raceName");
            var key = string.Join("|", year, turn, name);
            var display = $"{year} · {turn} · {name} ({ReadString(item, "grade")}, {ReadString(item, "lengthM")})";
            return new TaskCatalogOption(key, display);
        }).ToArray();
    }

    private static TaskCatalogOption[] LoadRows(
        string relativePath,
        string? arrayProperty,
        Func<JsonElement, (string Id, string Name)> read,
        bool availableOnly,
        bool singleModeOnly = false)
    {
        var rows = LoadRawRows(relativePath, arrayProperty);
        return rows
            .Where(item => !availableOnly || ReadBool(item, "availableInGlobal", ReadBool(item, "available", true)))
            .Where(item => !singleModeOnly || ReadBool(item, "singleModeEnabled", false))
            .Select(read)
            .Where(item => !string.IsNullOrWhiteSpace(item.Id) && !string.IsNullOrWhiteSpace(item.Name))
            .Select(item => new TaskCatalogOption(item.Id, $"{item.Name}  (#{item.Id})"))
            .ToArray();
    }

    private static JsonElement[] LoadRawRows(string relativePath, string? arrayProperty)
    {
        try
        {
            var resourceRoot = PlatformPaths.GetActiveResourceDirectory();
            var filePath = Path.Combine(resourceRoot, relativePath);
            if (!File.Exists(filePath))
                return [];
            using var document = JsonDocument.Parse(File.ReadAllText(filePath));
            var root = document.RootElement;
            if (arrayProperty is not null && root.ValueKind == JsonValueKind.Object
                && root.TryGetProperty(arrayProperty, out var array))
                root = array;
            return root.ValueKind == JsonValueKind.Array
                ? root.EnumerateArray().Where(item => item.ValueKind == JsonValueKind.Object).Select(item => item.Clone()).ToArray()
                : [];
        }
        catch (Exception)
        {
            return [];
        }
    }

    private static string ReadString(JsonElement item, string key)
    {
        if (!item.TryGetProperty(key, out var value))
            return string.Empty;
        return value.ValueKind switch
        {
            JsonValueKind.String => value.GetString() ?? string.Empty,
            JsonValueKind.Number => value.GetRawText(),
            _ => string.Empty,
        };
    }

    private static bool ReadBool(JsonElement item, string key, bool fallback)
    {
        if (item.TryGetProperty(key, out var value)
            && (value.ValueKind is JsonValueKind.True or JsonValueKind.False))
            return value.GetBoolean();
        return fallback;
    }
}
