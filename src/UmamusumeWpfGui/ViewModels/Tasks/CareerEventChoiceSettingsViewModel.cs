using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Windows.Input;
using Umamusume.AppCore.Services;
using UmamusumeWpfGui.Helper;
using UmamusumeWpfGui.Services;

namespace UmamusumeWpfGui.ViewModels.Tasks;

public sealed record CareerEventOptionItem(int Number, string Label);

/// <summary>One training event and the option the Career task picks for it.</summary>
public sealed class CareerEventChoiceItemViewModel : INotifyPropertyChanged
{
    private readonly Action<CareerEventChoiceItemViewModel> _changed;
    private readonly string _changedText;
    private CareerEventOptionItem _selectedOption;
    private bool _syncing;

    public CareerEventChoiceItemViewModel(CareerEventInfo info, string changedText, Action<CareerEventChoiceItemViewModel> changed)
    {
        Info = info;
        _changedText = changedText;
        _changed = changed;
        Options = info.Options.Select(option => new CareerEventOptionItem(option.Number, option.Label)).ToList();
        _selectedOption = Options[Math.Clamp(info.RecommendedOption, 1, Options.Count) - 1];
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    public CareerEventInfo Info { get; }
    public IReadOnlyList<CareerEventOptionItem> Options { get; }
    public string Title => Info.Name;
    public string Subtitle => IsChanged ? $"{Info.Owner} · {_changedText}" : Info.Owner;
    public int SelectedNumber => _selectedOption.Number;
    public bool IsChanged => SelectedNumber != Info.RecommendedOption;

    public CareerEventOptionItem SelectedOption
    {
        get => _selectedOption;
        set
        {
            if (value is null || ReferenceEquals(value, _selectedOption)) return;
            _selectedOption = value;
            Notify();
            Notify(nameof(IsChanged));
            Notify(nameof(Subtitle));
            if (!_syncing) _changed(this);
        }
    }

    internal void Sync(int option)
    {
        _syncing = true;
        SelectedOption = Options[(option >= 1 && option <= Options.Count ? option : Info.RecommendedOption) - 1];
        _syncing = false;
    }

    private void Notify([CallerMemberName] string? name = null) => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
}

/// <summary>
/// Which option the Career task picks in each training event. Every event starts
/// on its recommended option; only changed events are saved (<c>eventChoices</c>).
/// </summary>
public sealed class CareerEventChoiceSettingsViewModel : INotifyPropertyChanged
{
    private readonly ILocalizationService? _localization;
    private readonly Dictionary<string, int> _choices = new(StringComparer.Ordinal);
    private List<CareerEventChoiceItemViewModel>? _items;
    private IReadOnlyList<CareerEventChoiceItemViewModel> _filteredItems = [];
    private string _searchText = string.Empty;
    private bool _showOnlyRelevant = true;
    private bool _showOnlyChanged;
    private int? _traineeId;
    private IReadOnlyCollection<int> _deck = [];
    private string? _scenario;

    public CareerEventChoiceSettingsViewModel(ILocalizationService? localization = null)
    {
        _localization = localization;
        ResetCommand = new RelayCommand(_ => SetChoices(new Dictionary<string, int>()), _ => true);
        if (_localization is not null) _localization.LanguageChanged += OnLanguageChanged;
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    public ICommand ResetCommand { get; }

    /// <summary>Changed events only: event key to 1-based option.</summary>
    public IReadOnlyDictionary<string, int> Choices => _choices;

    public IReadOnlyList<CareerEventChoiceItemViewModel> FilteredItems
    {
        get
        {
            if (_items is null) Filter();
            return _filteredItems;
        }
    }

    public string SearchText
    {
        get => _searchText;
        set
        {
            if (_searchText == (value ?? string.Empty)) return;
            _searchText = value ?? string.Empty;
            Notify();
            Filter();
        }
    }

    public bool ShowOnlyRelevant
    {
        get => _showOnlyRelevant;
        set
        {
            if (_showOnlyRelevant == value) return;
            _showOnlyRelevant = value;
            Notify();
            Filter();
        }
    }

    public bool ShowOnlyChanged
    {
        get => _showOnlyChanged;
        set
        {
            if (_showOnlyChanged == value) return;
            _showOnlyChanged = value;
            Notify();
            Filter();
        }
    }

    public string SummaryText => _choices.Count == 0
        ? Text("所有事件都使用推荐选项（按事件效果估算的最佳选项），可在下方逐个修改。",
            "Every event uses its recommended option (the best expected effects). Change any of them below.")
        : Text($"已修改 {_choices.Count} 个事件，其余事件使用推荐选项。",
            $"{_choices.Count} event(s) changed; the rest use their recommended option.");

    private bool English => _localization?.CurrentCulture.StartsWith("en", StringComparison.OrdinalIgnoreCase) == true;

    private string Text(string chinese, string english) => English ? english : chinese;

    public void SetChoices(IReadOnlyDictionary<string, int> choices)
    {
        _choices.Clear();
        foreach (var (key, option) in choices)
            if (option >= 1) _choices[key] = option;
        SyncItems();
        Filter();
        Notify(nameof(Choices));
        Notify(nameof(SummaryText));
    }

    /// <summary>The trainee, deck and scenario that decide which events are relevant.</summary>
    public void SetScope(int? traineeId, IReadOnlyCollection<int> deck, string? scenario)
    {
        if (_traineeId == traineeId && _scenario == scenario && _deck.SequenceEqual(deck)) return;
        _traineeId = traineeId;
        _deck = deck;
        _scenario = scenario;
        Filter();
    }

    private List<CareerEventChoiceItemViewModel> Items()
    {
        if (_items is not null) return _items;
        var changedText = Text("已修改", "changed");
        _items = CareerEventChoiceCatalog.Load(ResourcePathRuntime.Resolve, English)
            .Select(info => new CareerEventChoiceItemViewModel(info, changedText, OnItemChanged))
            .ToList();
        SyncItems();
        return _items;
    }

    private void SyncItems()
    {
        if (_items is null) return;
        foreach (var item in _items)
            item.Sync(_choices.TryGetValue(item.Info.Key, out var option) ? option : item.Info.RecommendedOption);
    }

    private void OnItemChanged(CareerEventChoiceItemViewModel item)
    {
        if (item.IsChanged) _choices[item.Info.Key] = item.SelectedNumber;
        else _choices.Remove(item.Info.Key);
        Notify(nameof(Choices));
        Notify(nameof(SummaryText));
    }

    private void Filter()
    {
        var query = _searchText.Trim();
        _filteredItems = Items()
            .Where(item => !_showOnlyRelevant || CareerEventChoiceCatalog.AppliesTo(item.Info, _traineeId, _deck, _scenario))
            .Where(item => !_showOnlyChanged || item.IsChanged)
            .Where(item => query.Length == 0
                || item.Info.Name.Contains(query, StringComparison.OrdinalIgnoreCase)
                || item.Info.Owner.Contains(query, StringComparison.OrdinalIgnoreCase)
                || item.Info.Options.Any(option => option.Effects.Contains(query, StringComparison.OrdinalIgnoreCase)))
            .OrderBy(item => item.Info.Source switch { "trainee" => 0, "support_card" => 1, "scenario" => 2, _ => 3 })
            .ThenBy(item => item.Info.Owner, StringComparer.OrdinalIgnoreCase)
            .ToList();
        Notify(nameof(FilteredItems));
    }

    private void OnLanguageChanged(object? sender, string culture)
    {
        _items = null;
        Filter();
        Notify(nameof(SummaryText));
    }

    private void Notify([CallerMemberName] string? name = null) => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
}
