using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Metadata;
using FluentAvalonia.UI.Controls;

namespace Umamusume.Avalonia.Controls;

// The only building blocks for settings UI. Usage rules: docs/ui-settings-design.md.
// The FluentAvalonia style keys are kept, so shared styles match on the classes set here.

/// <summary>Expandable settings card; expanded by default.</summary>
public sealed class SettingGroup : SettingsExpander
{
    public static readonly StyledProperty<Symbol?> IconProperty =
        AvaloniaProperty.Register<SettingGroup, Symbol?>(nameof(Icon));

    protected override Type StyleKeyOverride => typeof(SettingsExpander);

    public Symbol? Icon { get => GetValue(IconProperty); set => SetValue(IconProperty, value); }

    public SettingGroup()
    {
        Classes.Add("setting-group");
        IsExpanded = true;
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == IconProperty)
            IconSource = Icon is { } symbol ? new SymbolIconSource { Symbol = symbol } : null;
    }
}

/// <summary>One setting: label (and optional description) on the left, its control on the right.</summary>
public sealed class SettingRow : SettingsExpanderItem
{
    public static readonly StyledProperty<string?> LabelProperty =
        AvaloniaProperty.Register<SettingRow, string?>(nameof(Label));

    public static readonly StyledProperty<Control?> FieldProperty =
        AvaloniaProperty.Register<SettingRow, Control?>(nameof(Field));

    protected override Type StyleKeyOverride => typeof(SettingsExpanderItem);

    public string? Label { get => GetValue(LabelProperty); set => SetValue(LabelProperty, value); }

    [Content]
    public Control? Field { get => GetValue(FieldProperty); set => SetValue(FieldProperty, value); }

    public SettingRow() => Classes.Add("setting-row");

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == LabelProperty) Content = Label;
        else if (change.Property == FieldProperty) Footer = Field;
    }
}

/// <summary>Full-width content inside a group: search lists, multi-choice options, previews.</summary>
public sealed class SettingBlock : SettingsExpanderItem
{
    public static readonly StyledProperty<Control?> FieldProperty =
        AvaloniaProperty.Register<SettingBlock, Control?>(nameof(Field));

    protected override Type StyleKeyOverride => typeof(SettingsExpanderItem);

    [Content]
    public Control? Field { get => GetValue(FieldProperty); set => SetValue(FieldProperty, value); }

    public SettingBlock() => Classes.Add("setting-block");

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == FieldProperty) Content = Field;
    }
}

/// <summary>Thumbnail + title + subtitle, used wherever a trainee, support card or race is shown.</summary>
public sealed class CatalogEntry : global::Avalonia.Controls.Primitives.TemplatedControl
{
    public static readonly StyledProperty<IImage?> ImageProperty =
        AvaloniaProperty.Register<CatalogEntry, IImage?>(nameof(Image));
    public static readonly StyledProperty<string?> TitleProperty =
        AvaloniaProperty.Register<CatalogEntry, string?>(nameof(Title));
    public static readonly StyledProperty<string?> SubtitleProperty =
        AvaloniaProperty.Register<CatalogEntry, string?>(nameof(Subtitle));

    public IImage? Image { get => GetValue(ImageProperty); set => SetValue(ImageProperty, value); }
    public string? Title { get => GetValue(TitleProperty); set => SetValue(TitleProperty, value); }
    public string? Subtitle { get => GetValue(SubtitleProperty); set => SetValue(SubtitleProperty, value); }
}
