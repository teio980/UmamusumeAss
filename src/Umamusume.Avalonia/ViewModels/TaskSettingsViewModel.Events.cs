using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json.Nodes;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using Umamusume.AppCore.Platform;
using Umamusume.AppCore.Services;
using Umamusume.Avalonia.Services;

namespace Umamusume.Avalonia.ViewModels;

/// <summary>One training event and the option the Career task picks for it.</summary>
public sealed partial class EventChoiceItemViewModel : ObservableObject
{
    private readonly Action<EventChoiceItemViewModel> _changed;
    private readonly string _changedText;
    private TaskSettingOption _selectedOption;
    private bool _syncing;

    public EventChoiceItemViewModel(CareerEventInfo info, string changedText, Action<EventChoiceItemViewModel> changed)
    {
        Info = info;
        _changedText = changedText;
        _changed = changed;
        Options = info.Options.Select(option => new TaskSettingOption(
            option.Number.ToString(System.Globalization.CultureInfo.InvariantCulture), option.Label)).ToList();
        _selectedOption = Options[Math.Clamp(info.RecommendedOption, 1, Options.Count) - 1];
    }

    public CareerEventInfo Info { get; }
    public List<TaskSettingOption> Options { get; }
    public string Title => Info.Name;
    public string Subtitle => IsChanged ? $"{Info.Owner} · {_changedText}" : Info.Owner;
    public int SelectedNumber => Options.IndexOf(_selectedOption) + 1;
    public bool IsChanged => SelectedNumber != Info.RecommendedOption;

    public TaskSettingOption SelectedOption
    {
        get => _selectedOption;
        set
        {
            if (value is null || !SetProperty(ref _selectedOption, value)) return;
            OnPropertyChanged(nameof(IsChanged));
            OnPropertyChanged(nameof(Subtitle));
            if (!_syncing) _changed(this);
        }
    }

    /// <summary>Shows the saved option without writing it back.</summary>
    internal void Sync(int option)
    {
        _syncing = true;
        SelectedOption = Options[(option >= 1 && option <= Options.Count ? option : Info.RecommendedOption) - 1];
        _syncing = false;
    }
}

public sealed partial class TaskSettingsViewModel
{
    private List<EventChoiceItemViewModel>? _eventChoiceItems;
    private bool _eventChoiceItemsEnglish;
    private IReadOnlyList<EventChoiceItemViewModel> _filteredEventChoices = [];
    private string _eventChoiceSearchText = string.Empty;
    private bool _showOnlyRelevantEvents = true;
    private bool _showOnlyChangedEvents;
    private string _eventChoiceScope = string.Empty;

    public IReadOnlyList<EventChoiceItemViewModel> FilteredEventChoices
    {
        get
        {
            // Built on first use: the editor opens without any setting change.
            if (_eventChoiceItems is null) SyncEventChoices();
            return _filteredEventChoices;
        }
    }

    public string EventChoiceSearchText
    {
        get => _eventChoiceSearchText;
        set
        {
            if (SetProperty(ref _eventChoiceSearchText, value ?? string.Empty)) FilterEventChoices();
        }
    }

    /// <summary>Only events this trainee, deck and scenario can meet.</summary>
    public bool ShowOnlyRelevantEvents
    {
        get => _showOnlyRelevantEvents;
        set
        {
            if (SetProperty(ref _showOnlyRelevantEvents, value)) FilterEventChoices();
        }
    }

    public bool ShowOnlyChangedEvents
    {
        get => _showOnlyChangedEvents;
        set
        {
            if (SetProperty(ref _showOnlyChangedEvents, value)) FilterEventChoices();
        }
    }

    public string EventChoiceSummaryText
    {
        get
        {
            var changed = ReadEventChoices().Count;
            return changed == 0
                ? T("所有事件都使用推荐选项（按事件效果估算的最佳选项），可在下方逐个修改。",
                    "Every event uses its recommended option (the best expected effects). Change any of them below.")
                : T($"已修改 {changed} 个事件，其余事件使用推荐选项。",
                    $"{changed} event(s) changed; the rest use their recommended option.");
        }
    }

    [RelayCommand]
    private void ResetEventChoices() => UpdateSetting(CareerEventChoiceCatalog.SettingKey, null);

    private List<EventChoiceItemViewModel> EventChoiceItems()
    {
        if (_eventChoiceItems is not null && _eventChoiceItemsEnglish == IsEnglish) return _eventChoiceItems;
        _eventChoiceItemsEnglish = IsEnglish;
        var changedText = T("已修改", "changed");
        _eventChoiceItems = CareerEventChoiceCatalog.Load(PlatformPaths.ResolveActiveResourcePath, IsEnglish)
            .Select(info => new EventChoiceItemViewModel(info, changedText, OnEventChoiceChanged))
            .ToList();
        _eventChoiceScope = string.Empty;
        return _eventChoiceItems;
    }

    private Dictionary<string, int> ReadEventChoices()
    {
        var result = new Dictionary<string, int>(StringComparer.Ordinal);
        if (_task.Settings[CareerEventChoiceCatalog.SettingKey] is not JsonObject saved) return result;
        foreach (var (key, value) in saved)
        {
            try
            {
                if (value is not null) result[key] = value.GetValue<int>();
            }
            catch (Exception ex) when (ex is InvalidOperationException or FormatException)
            {
                // A malformed entry falls back to the recommendation.
            }
        }
        return result;
    }

    private void OnEventChoiceChanged(EventChoiceItemViewModel item)
    {
        var saved = ReadEventChoices();
        if (item.IsChanged) saved[item.Info.Key] = item.SelectedNumber;
        else saved.Remove(item.Info.Key);
        var node = new JsonObject();
        foreach (var (key, option) in saved.OrderBy(pair => pair.Key, StringComparer.Ordinal))
            node[key] = option;
        UpdateSetting(CareerEventChoiceCatalog.SettingKey, saved.Count == 0 ? null : node);
    }

    /// <summary>Shows saved choices and refilters when the trainee, deck or scenario changed.</summary>
    private void SyncEventChoices()
    {
        if (!IsCareerTraining) return;
        var items = EventChoiceItems();
        var saved = ReadEventChoices();
        foreach (var item in items)
            item.Sync(saved.TryGetValue(item.Info.Key, out var option) ? option : item.Info.RecommendedOption);
        var scope = $"{TraineeIdText}|{SupportDeckMode}|{SupportCardIdsText}|{FriendSupportCardIdText}|{ManifestPath}";
        if (scope != _eventChoiceScope || _showOnlyChangedEvents)
        {
            _eventChoiceScope = scope;
            FilterEventChoices();
        }
        OnPropertyChanged(nameof(EventChoiceSummaryText));
    }

    private void FilterEventChoices()
    {
        var items = EventChoiceItems();
        int? trainee = int.TryParse(TraineeIdText, out var id) ? id : null;
        var deck = new List<int>();
        if (SupportDeckMode == "selected")
            deck.AddRange(ParseParts(SupportCardIdsText).Select(part => int.TryParse(part, out var card) ? card : 0)
                .Where(card => card > 0));
        if (deck.Count > 0 && int.TryParse(FriendSupportCardIdText, out var friend)) deck.Add(friend);
        var scenario = CareerScenarioCatalog.ScenarioIdForManifest(ManifestPath);
        var query = _eventChoiceSearchText.Trim();
        _filteredEventChoices = items
            .Where(item => !_showOnlyRelevantEvents || CareerEventChoiceCatalog.AppliesTo(item.Info, trainee, deck, scenario))
            .Where(item => !_showOnlyChangedEvents || item.IsChanged)
            .Where(item => query.Length == 0
                || item.Info.Name.Contains(query, StringComparison.OrdinalIgnoreCase)
                || item.Info.Owner.Contains(query, StringComparison.OrdinalIgnoreCase)
                || item.Info.Options.Any(option => option.Effects.Contains(query, StringComparison.OrdinalIgnoreCase)))
            .OrderBy(item => item.Info.Source switch { "trainee" => 0, "support_card" => 1, "scenario" => 2, _ => 3 })
            .ThenBy(item => item.Info.Owner, StringComparer.OrdinalIgnoreCase)
            .ToList();
        OnPropertyChanged(nameof(FilteredEventChoices));
    }
}
