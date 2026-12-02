using Avalonia;
using Avalonia.Controls;
using Umamusume.Avalonia.Services;
using Umamusume.Avalonia.ViewModels;

namespace Umamusume.Avalonia.Controls;

public partial class TraineePicker : UserControl
{
    public static readonly StyledProperty<string?> DescriptionProperty =
        AvaloniaProperty.Register<TraineePicker, string?>(nameof(Description));

    public string? Description { get => GetValue(DescriptionProperty); set => SetValue(DescriptionProperty, value); }

    public TraineePicker() => InitializeComponent();

    // One-way selection: searching must not clear a trainee that is merely filtered out.
    private void OnTraineeSelected(object? sender, SelectionChangedEventArgs e)
    {
        if (sender is ListBox { DataContext: TaskSettingsViewModel vm }
            && e.AddedItems is [TraineeCatalogItem trainee]
            && !Equals(vm.SelectedTraineeItem, trainee))
            vm.SelectedTraineeItem = trainee;
    }
}
