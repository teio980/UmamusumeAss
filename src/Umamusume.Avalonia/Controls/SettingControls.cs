using Avalonia.Media.Imaging;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Metadata;
using FluentAvalonia.UI.Controls;
using Umamusume.AppCore.Services;
using Umamusume.Avalonia.Services;

namespace Umamusume.Avalonia.Controls;

// The only building blocks for settings UI. Usage rules: docs/ui-settings-design.md.
// The FluentAvalonia style keys are kept, so shared styles match on the classes set here.

/// <summary>Expandable settings card; expanded by default.</summary>
public sealed class SettingGroup : SettingsExpander
{
    public static readonly StyledProperty<Symbol?> IconProperty =
        AvaloniaProperty.Register<SettingGroup, Symbol?>(nameof(Icon));

    protected override Type StyleKeyOverride => typeof(SettingsExpander);

    /// <summary>Official game icon; use instead of <see cref="Icon"/> when the group is about a game item or stat.</summary>
    public static readonly StyledProperty<GameIconKind?> GameIconProperty =
        AvaloniaProperty.Register<SettingGroup, GameIconKind?>(nameof(GameIcon));

    public Symbol? Icon { get => GetValue(IconProperty); set => SetValue(IconProperty, value); }

    public GameIconKind? GameIcon { get => GetValue(GameIconProperty); set => SetValue(GameIconProperty, value); }

    public SettingGroup()
    {
        Classes.Add("setting-group");
        IsExpanded = true;
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == IconProperty || change.Property == GameIconProperty)
            IconSource = GameIcon is { } kind ? new ImageIconSource { Source = GameIcons.Get(kind) }
                : Icon is { } symbol ? new SymbolIconSource { Symbol = symbol }
                : null;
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

    /// <summary>Optional official game icon shown before the label.</summary>
    public static readonly StyledProperty<GameIconKind?> GameIconProperty =
        AvaloniaProperty.Register<SettingRow, GameIconKind?>(nameof(GameIcon));

    public string? Label { get => GetValue(LabelProperty); set => SetValue(LabelProperty, value); }

    public GameIconKind? GameIcon { get => GetValue(GameIconProperty); set => SetValue(GameIconProperty, value); }

    [Content]
    public Control? Field { get => GetValue(FieldProperty); set => SetValue(FieldProperty, value); }

    public SettingRow() => Classes.Add("setting-row");

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == LabelProperty) Content = Label;
        else if (change.Property == FieldProperty) Footer = Field;
        else if (change.Property == GameIconProperty)
            IconSource = GameIcon is { } kind ? new ImageIconSource { Source = GameIcons.Get(kind) } : null;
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
    /// <summary>Small official badge before the title (e.g. support card rarity).</summary>
    public static readonly StyledProperty<IImage?> BadgeProperty =
        AvaloniaProperty.Register<CatalogEntry, IImage?>(nameof(Badge));
    /// <summary>Small official icon before the subtitle (e.g. support card type).</summary>
    public static readonly StyledProperty<IImage?> SubtitleIconProperty =
        AvaloniaProperty.Register<CatalogEntry, IImage?>(nameof(SubtitleIcon));
    /// <summary>Optional control under the subtitle (e.g. an option drop-down for this entry).</summary>
    public static readonly StyledProperty<Control?> FieldProperty =
        AvaloniaProperty.Register<CatalogEntry, Control?>(nameof(Field));

    public IImage? Image { get => GetValue(ImageProperty); set => SetValue(ImageProperty, value); }
    public string? Title { get => GetValue(TitleProperty); set => SetValue(TitleProperty, value); }
    public string? Subtitle { get => GetValue(SubtitleProperty); set => SetValue(SubtitleProperty, value); }
    public IImage? Badge { get => GetValue(BadgeProperty); set => SetValue(BadgeProperty, value); }
    public IImage? SubtitleIcon { get => GetValue(SubtitleIconProperty); set => SetValue(SubtitleIconProperty, value); }
    public Control? Field { get => GetValue(FieldProperty); set => SetValue(FieldProperty, value); }
}

/// <summary>A small official game icon (item, stat type). Size comes from the shared style.</summary>
public sealed class GameIcon : Image
{
    public static readonly StyledProperty<GameIconKind?> KindProperty =
        AvaloniaProperty.Register<GameIcon, GameIconKind?>(nameof(Kind));

    public GameIconKind? Kind { get => GetValue(KindProperty); set => SetValue(KindProperty, value); }

    // The 64px icons are shown at 16-32px; the default interpolation leaves jagged edges.
    public GameIcon() => RenderOptions.SetBitmapInterpolationMode(this, BitmapInterpolationMode.HighQuality);

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == KindProperty)
        {
            Source = Kind is { } kind ? GameIcons.Get(kind) : null;
            IsVisible = Kind is not null;
        }
    }
}

/// <summary>Game icon + text, e.g. as CheckBox content for a stat option.</summary>
public sealed class GameLabel : global::Avalonia.Controls.Primitives.TemplatedControl
{
    public static readonly StyledProperty<GameIconKind?> KindProperty =
        AvaloniaProperty.Register<GameLabel, GameIconKind?>(nameof(Kind));
    public static readonly StyledProperty<string?> TextProperty =
        AvaloniaProperty.Register<GameLabel, string?>(nameof(Text));

    public GameIconKind? Kind { get => GetValue(KindProperty); set => SetValue(KindProperty, value); }
    public string? Text { get => GetValue(TextProperty); set => SetValue(TextProperty, value); }
}
