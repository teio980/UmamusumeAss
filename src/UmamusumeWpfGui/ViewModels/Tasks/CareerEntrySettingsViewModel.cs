using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Globalization;
using System.IO;
using System.Runtime.CompilerServices;
using System.Windows.Media.Imaging;
using Umamusume.AppCore.Services;
using UmamusumeWpfGui.Models;
using UmamusumeWpfGui.Services;

namespace UmamusumeWpfGui.ViewModels.Tasks;

/// <summary>
/// Settings that describe the common Career entry flow. This view model does
/// not know which Career mode will run after entry.
/// </summary>
public sealed class CareerEntrySettingsViewModel : INotifyPropertyChanged, IDisposable
{
    private readonly IUmaDatabaseService? _umaDatabase;
    private string _manifestPath = CareerTrainingTaskSettingsViewModel.DefaultManifestPath;
    private int? _traineeId = 100601;
    private bool _deleteExistingCareerData;
    private bool _autoRestoreTp;
    private bool _allowMidCareerTakeover = true;
    private string _legacySelectionMode = "auto";
    private bool _useLegacyGuest;
    private bool _useCachedLegacy = true;
    private string _traineeSearchText = string.Empty;
    private bool _isTraineeDropDownOpen;
    private bool _databaseLoadedSubscribed;
    private bool _disposed;
    private readonly List<CareerTraineeOption> _allTraineeOptions = [];

    public CareerEntrySettingsViewModel(IUmaDatabaseService? umaDatabase = null)
    {
        _umaDatabase = umaDatabase;
        SubscribeToDatabaseLoadedIfNeeded();

        RefreshTrainees();
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    public ObservableCollection<CareerTraineeOption> TraineeOptions { get; } = [];

    public ObservableCollection<CareerTraineeOption> FilteredTraineeOptions { get; } = [];

    public IReadOnlyList<CareerLegacySelectionModeOption> LegacySelectionModes { get; } =
    [
        new("auto", "Auto-Select"),
        new("manual", "Select Legacy 1 and Legacy 2"),
    ];

    public ObservableCollection<CareerSparkOption> AttributeSparkOptions { get; } =
    [
        new("Speed", "Speed"),
        new("Stamina", "Stamina"),
        new("Power", "Power"),
        new("Guts", "Guts"),
        new("Wit", "Wit"),
    ];

    public ObservableCollection<CareerSparkOption> AptitudeSparkOptions { get; } =
    [
        new("Turf", "Turf"),
        new("Dirt", "Dirt"),
        new("Sprint", "Sprint"),
        new("Mile", "Mile"),
        new("Medium", "Medium"),
        new("Long", "Long"),
        new("Front", "Front"),
        new("Pace", "Pace"),
        new("Late", "Late"),
        new("End", "End"),
    ];

    public string ManifestPath
    {
        get => _manifestPath;
        set
        {
            if (!Set(ref _manifestPath, value?.Trim() ?? string.Empty))
                return;
            OnPropertyChanged(nameof(ScenarioId));
            OnPropertyChanged(nameof(IsScenarioInDevelopment));
            OnPropertyChanged(nameof(IsCustomScenarioPackage));
        }
    }

    private IReadOnlyList<CareerScenario>? _scenarios;

    /// <summary>Scenarios on the game's Scenario Select page; read from the entry profile.</summary>
    public IReadOnlyList<CareerScenario> Scenarios =>
        _scenarios ??= CareerScenarioCatalog.Load(ResourcePathRuntime.Resolve);

    public IReadOnlyList<CareerModeOption> ScenarioOptions => Scenarios
        .Select(item => new CareerModeOption(item.Id, item.DisplayName))
        .ToList();

    private CareerScenario? SelectedScenario => Scenarios.FirstOrDefault(item =>
        item.Id == CareerScenarioCatalog.ScenarioIdForManifest(ManifestPath));

    // The scenario is stored only as ManifestPath; a custom path selects nothing.
    public string? ScenarioId
    {
        get => SelectedScenario?.Id;
        set
        {
            if (!string.IsNullOrWhiteSpace(value))
                ManifestPath = CareerScenarioCatalog.ManifestPathFor(value);
        }
    }

    public bool IsScenarioInDevelopment => SelectedScenario is { IsAvailable: false };
    public bool IsCustomScenarioPackage => SelectedScenario is null;

    public int? TraineeId
    {
        get => _traineeId;
        set
        {
            var normalized = value is > 0 ? value : null;
            if (Set(ref _traineeId, normalized))
                OnPropertyChanged(nameof(SelectedTrainee));
        }
    }

    public CareerTraineeOption? SelectedTrainee
    {
        get => TraineeOptions.FirstOrDefault(item => item.TraineeId == TraineeId)
            ?? TraineeOptions.FirstOrDefault();
        set => TraineeId = value?.TraineeId;
    }

    public bool DeleteExistingCareerData
    {
        get => _deleteExistingCareerData;
        set => Set(ref _deleteExistingCareerData, value);
    }

    public bool AllowMidCareerTakeover
    {
        get => _allowMidCareerTakeover;
        set => Set(ref _allowMidCareerTakeover, value);
    }

    public bool AutoRestoreTp
    {
        get => _autoRestoreTp;
        set => Set(ref _autoRestoreTp, value);
    }

    public string TraineeSearchText
    {
        get => _traineeSearchText;
        set
        {
            var normalized = value ?? string.Empty;
            if (_traineeSearchText == normalized)
                return;
            _traineeSearchText = normalized;
            OnPropertyChanged();
            ApplyTraineeSearch();
        }
    }

    public bool IsTraineeDropDownOpen
    {
        get => _isTraineeDropDownOpen;
        set => Set(ref _isTraineeDropDownOpen, value);
    }

    public string LegacySelectionMode
    {
        get => _legacySelectionMode;
        set
        {
            var normalized = string.Equals(value, "manual", StringComparison.OrdinalIgnoreCase)
                ? "manual"
                : "auto";
            if (!Set(ref _legacySelectionMode, normalized))
                return;
            OnPropertyChanged(nameof(IsManualLegacySelection));
        }
    }

    public bool IsManualLegacySelection =>
        string.Equals(LegacySelectionMode, "manual", StringComparison.OrdinalIgnoreCase);

    public bool UseLegacyGuest
    {
        get => _useLegacyGuest;
        set => Set(ref _useLegacyGuest, value);
    }

    public bool UseCachedLegacy
    {
        get => _useCachedLegacy;
        set => Set(ref _useCachedLegacy, value);
    }

    public IReadOnlyList<string> ParseLegacyAttributeSparks() =>
        AttributeSparkOptions.Where(item => item.IsSelected).Select(item => item.Key).ToArray();

    public IReadOnlyList<string> ParseLegacyAptitudeSparks() =>
        AptitudeSparkOptions.Where(item => item.IsSelected).Select(item => item.Key).ToArray();

    public void SetLegacySparkSelections(
        IEnumerable<string> attributeSparks,
        IEnumerable<string> aptitudeSparks)
    {
        SetSelections(AttributeSparkOptions, attributeSparks);
        SetSelections(AptitudeSparkOptions, aptitudeSparks);
    }

    public bool IsManifestValid()
    {
        if (string.IsNullOrWhiteSpace(ManifestPath))
            return false;
        try
        {
            return File.Exists(ResourcePathRuntime.Resolve(ManifestPath));
        }
        catch (ArgumentException)
        {
            return false;
        }
        catch (NotSupportedException)
        {
            return false;
        }
    }

    public void RefreshTrainees()
    {
        var selectedId = TraineeId;
        TraineeOptions.Clear();
        _allTraineeOptions.Clear();

        if (_umaDatabase is not null)
        {
            foreach (var trainee in _umaDatabase.Trainees
                         .Where(item => item.Available && HasRunnerTemplate(item))
                         .OrderBy(item => item.NameEn, StringComparer.OrdinalIgnoreCase)
                         .ThenBy(item => item.TraineeId))
            {
                var label = string.IsNullOrWhiteSpace(trainee.NameEn)
                    ? "Unknown trainee"
                    : trainee.NameEn;
                BitmapSource? thumbnail = null;
                var imagePath = _umaDatabase.GetTraineeImagePath(trainee.TraineeId);
                if (File.Exists(imagePath))
                {
                    try
                    {
                        thumbnail = UmaImageCodec.Load(imagePath, maxDimension: 72);
                    }
                    catch (Exception)
                    {
                        // The image is optional; keep the trainee selectable.
                    }
                }

                var option = new CareerTraineeOption(trainee.TraineeId, label, thumbnail);
                _allTraineeOptions.Add(option);
                TraineeOptions.Add(option);
            }
        }

        if (selectedId is not null
            && !_allTraineeOptions.Any(item => item.TraineeId == selectedId))
        {
            TraineeId = null;
        }

        OnPropertyChanged(nameof(TraineeOptions));
        ApplyTraineeSearch();
    }

    private bool HasRunnerTemplate(UmaTraineeRecord trainee) =>
        File.Exists(_umaDatabase!.GetMaintenanceTraineeReferenceImagePath(trainee.TraineeId))
        || File.Exists(_umaDatabase.GetTraineeReferenceImagePath(trainee.TraineeId))
        || File.Exists(_umaDatabase.GetTraineeImagePath(trainee.TraineeId))
        || File.Exists(_umaDatabase.GetTraineeLiveOutfitReferenceImagePath(trainee.BaseCharacterId))
        || File.Exists(_umaDatabase.GetTraineeLiveOutfitImagePath(trainee.BaseCharacterId));

    public void Dispose()
    {
        if (_disposed)
            return;

        _disposed = true;
        UnsubscribeFromDatabaseLoaded();
    }

    private void SubscribeToDatabaseLoadedIfNeeded()
    {
        if (_umaDatabase is null || _databaseLoadedSubscribed)
            return;

        _umaDatabase.DatabaseLoaded += OnDatabaseLoaded;
        _databaseLoadedSubscribed = true;
    }

    private void UnsubscribeFromDatabaseLoaded()
    {
        if (!_databaseLoadedSubscribed || _umaDatabase is null)
            return;

        _umaDatabase.DatabaseLoaded -= OnDatabaseLoaded;
        _databaseLoadedSubscribed = false;
    }

    private void OnDatabaseLoaded(object? sender, EventArgs e)
    {
        // Catalog updates also arrive after initial startup. Keep the cached
        // picker options aligned with each replacement until this editor closes.
        if (!_disposed)
            RefreshTrainees();
    }

    private void ApplyTraineeSearch()
    {
        var query = TraineeSearchText.Trim();
        FilteredTraineeOptions.Clear();
        foreach (var option in _allTraineeOptions)
        {
            if (string.IsNullOrWhiteSpace(query)
                || option.TraineeId == TraineeId
                || option.Label.Contains(query, StringComparison.OrdinalIgnoreCase)
                || option.TraineeId.ToString(CultureInfo.InvariantCulture)
                    .Contains(query, StringComparison.OrdinalIgnoreCase))
            {
                FilteredTraineeOptions.Add(option);
            }
        }

        OnPropertyChanged(nameof(SelectedTrainee));
    }

    private static void SetSelections(
        IEnumerable<CareerSparkOption> options,
        IEnumerable<string> selectedKeys)
    {
        var selected = selectedKeys
            .Where(key => !string.IsNullOrWhiteSpace(key))
            .ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (var option in options)
            option.IsSelected = selected.Contains(option.Key);
    }

    private bool Set<T>(ref T field, T value, [CallerMemberName] string? propertyName = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value))
            return false;
        field = value;
        OnPropertyChanged(propertyName);
        return true;
    }

    private void OnPropertyChanged([CallerMemberName] string? propertyName = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(propertyName));
}
