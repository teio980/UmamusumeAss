using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using Umamusume.AppCore.Services;
using UmamusumeWpfGui.Models;
using UmamusumeWpfGui.Services.Tasks;

namespace UmamusumeWpfGui.ViewModels;

public sealed class HachimiTaskLogGroupViewModel : INotifyPropertyChanged
{
    private HachimiTaskLogStatus _status;
    private string _statusText;
    private GrassTaskExecutionProgress? _executionProgress;

    internal HachimiTaskLogGroupViewModel(
        int order,
        string taskId,
        string taskName,
        string pendingStatus)
    {
        Order = order;
        TaskId = taskId;
        TaskName = taskName;
        _status = HachimiTaskLogStatus.Pending;
        _statusText = pendingStatus;
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    public int Order { get; }

    public string TaskId { get; }

    public string TaskName { get; }

    public GameIconKind? IconKind => GameIconMap.KindForTask(TaskId);

    public HachimiTaskLogStatus Status
    {
        get => _status;
        internal set
        {
            if (_status == value)
                return;
            _status = value;
            OnPropertyChanged();
        }
    }

    public string StatusText
    {
        get => _statusText;
        internal set
        {
            if (_statusText == value)
                return;
            _statusText = value;
            OnPropertyChanged();
            OnPropertyChanged(nameof(DisplayStatus));
        }
    }

    public string DisplayStatus => _executionProgress is { } progress
        ? $"{StatusText} · {progress.DisplayText}"
        : StatusText;

    internal void SetExecutionProgress(GrassTaskExecutionProgress progress)
    {
        if (_executionProgress == progress)
            return;
        _executionProgress = progress;
        OnPropertyChanged(nameof(DisplayStatus));
    }

    public ObservableCollection<HachimiTaskLogEntry> Entries { get; } = [];

    public bool HasEntries => Entries.Count > 0;

    public bool IsWaiting => Entries.Count == 0;

    internal void AddEntry(HachimiTaskLogEntry entry)
    {
        Entries.Add(entry);
        OnPropertyChanged(nameof(HasEntries));
        OnPropertyChanged(nameof(IsWaiting));
    }

    private void OnPropertyChanged([CallerMemberName] string? propertyName = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(propertyName));
}
