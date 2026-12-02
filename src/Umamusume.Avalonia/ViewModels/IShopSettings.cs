namespace Umamusume.Avalonia.ViewModels;

/// <summary>Shop options edited by the shared <c>ShopSettingsView</c>.</summary>
public interface IShopSettings
{
    bool ShopEnabled { get; set; }
    bool ShopSelectAll { get; set; }
    bool BuyStarPieces { get; set; }
    bool BuyAlarmClock { get; set; }
    bool BuyPleasingParfait { get; set; }
    bool BuyShoes { get; set; }
    bool BuySupportPoints { get; set; }
    bool BuyFlags { get; set; }
}
