using Avalonia.Controls;
using Avalonia.Interactivity;
using Umamusume.Avalonia.Services;
using Umamusume.Avalonia.ViewModels;

namespace Umamusume.Avalonia.Views.Pages;

public partial class TaskSettingsEditorView : UserControl
{
    public TaskSettingsEditorView()
    {
        InitializeComponent();
    }

    private void OnAddSupportCardClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is TaskSettingsViewModel vm && sender is Control { DataContext: SupportCardCatalogItem card })
            vm.AddSupportCard(card);
    }

    private void OnRemoveSupportCardClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is TaskSettingsViewModel vm && sender is Control { DataContext: SupportCardCatalogItem card })
            vm.RemoveSupportCard(card);
    }
}
