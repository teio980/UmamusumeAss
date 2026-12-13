using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using Umamusume.AppCore.Services;
using UmamusumeWpfGui.Services;

namespace UmamusumeWpfGui.Controls;

/// <summary>
/// An official in-game icon. Collapsed when Kind is null. Only use one where the game shows
/// this exact icon for the same thing; otherwise keep a Fluent SymbolIcon.
/// </summary>
public sealed class GameIcon : Image
{
    public static readonly DependencyProperty KindProperty = DependencyProperty.Register(
        nameof(Kind), typeof(GameIconKind?), typeof(GameIcon),
        new PropertyMetadata(null, (d, _) => ((GameIcon)d).Refresh()));

    static GameIcon()
    {
        StretchProperty.OverrideMetadata(typeof(GameIcon), new FrameworkPropertyMetadata(Stretch.Uniform));
    }

    public GameIcon()
    {
        RenderOptions.SetBitmapScalingMode(this, BitmapScalingMode.HighQuality);
        Refresh();
    }

    public GameIconKind? Kind
    {
        get => (GameIconKind?)GetValue(KindProperty);
        set => SetValue(KindProperty, value);
    }

    private void Refresh()
    {
        Source = GameIcons.GetOrNull(Kind);
        Visibility = Kind is null ? Visibility.Collapsed : Visibility.Visible;
    }
}

/// <summary>Icon followed by text, for a checkbox or list option that names a game item.</summary>
public sealed class GameLabel : StackPanel
{
    public static readonly DependencyProperty KindProperty = DependencyProperty.Register(
        nameof(Kind), typeof(GameIconKind?), typeof(GameLabel),
        new PropertyMetadata(null, (d, e) => ((GameLabel)d)._icon.Kind = (GameIconKind?)e.NewValue));

    public static readonly DependencyProperty TextProperty = DependencyProperty.Register(
        nameof(Text), typeof(string), typeof(GameLabel),
        new PropertyMetadata(string.Empty, (d, e) => ((GameLabel)d)._text.Text = (string?)e.NewValue ?? string.Empty));

    private readonly GameIcon _icon = new() { Width = 20, Height = 20, Margin = new Thickness(0, 0, 6, 0), VerticalAlignment = VerticalAlignment.Center };
    private readonly TextBlock _text = new() { VerticalAlignment = VerticalAlignment.Center };

    public GameLabel()
    {
        Orientation = Orientation.Horizontal;
        Children.Add(_icon);
        Children.Add(_text);
    }

    public GameIconKind? Kind
    {
        get => (GameIconKind?)GetValue(KindProperty);
        set => SetValue(KindProperty, value);
    }

    public string Text
    {
        get => (string)GetValue(TextProperty);
        set => SetValue(TextProperty, value);
    }
}
