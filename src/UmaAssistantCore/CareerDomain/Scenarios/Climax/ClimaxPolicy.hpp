#pragma once

#include "UmaAssistantCore/CareerDomain/CareerObservation.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace UmaAssistant::CareerDomain::Climax
{

// Maximum copies of any single item allowed in the Trackblazer item bag.
inline constexpr int kMaxCopiesPerItem = 5;
// Special Shop automatically refreshes its lineup every 6 turns.
inline constexpr int kShopRefreshIntervalTurns = 6;
// Conservative expected Grade Points per optional race when estimating
// deadline urgency (G3 = 60, OP = 40; assume 40 so deadlines are never missed).
inline constexpr int kConservativePointsPerRace = 40;

struct GradePointsProgress
{
    std::optional<int> current;
    std::optional<int> target;
    std::optional<int> remaining;

    [[nodiscard]] bool HasProgress() const noexcept
    {
        return remaining.has_value() || (current.has_value() && target.has_value());
    }

    [[nodiscard]] int RemainingPoints() const noexcept
    {
        if (remaining.has_value())
            return *remaining < 0 ? 0 : *remaining;
        if (current.has_value() && target.has_value())
            return *target > *current ? (*target - *current) : 0;
        return 0;
    }
};

enum class RacePacingKind
{
    None,
    ProactiveRace,
    MandatoryRace
};

struct RacePacingContext
{
    std::optional<int> turnIndex;
    std::optional<int> turnsToDeadline;
    std::optional<int> gradePointsRemaining;
    std::optional<int> energy;
    std::optional<int> shopCoins;
    int consecutiveRaceTurns{0};
    bool wouldBeThirdRace{false};
    bool isSummerCamp{false};
    bool isPreDebut{false};
    bool rivalRaceAvailable{false};
    bool raceUnavailableThisTurn{false};
    int restThreshold{50};
};

struct RacePacingDecision
{
    RacePacingKind kind{RacePacingKind::None};
    std::string reason;
};

enum class ShopItemCategory
{
    Unknown,
    StatScroll,
    EnergyRecovery,
    MoodRecovery,
    ConditionCure,
    TrainingMegaphone,
    AnkleWeight,
    Whistle,
    GoodLuckCharm,
    RaceHammer,
    BondItem,
    FacilityManual
};

struct ShopItem
{
    int slot{0}; // 1-based visible slot index
    std::string title;
    std::string effect;
    std::optional<int> price;
    int ownedCount{0};
    bool discounted{false};
    std::optional<bool> affordable;
    bool soldOut{false};
};

struct SpecialShopView
{
    std::optional<int> coins;
    std::optional<int> turnsToRefresh;
    std::vector<ShopItem> items;
};

struct ShopContext
{
    std::optional<int> turnIndex;
    std::optional<int> energy;
    bool approachingSummerCamp{false};
    bool approachingClimax{false};
    std::vector<std::string> blockedTitles;
};

struct ShopDecision
{
    // 1-based slot to select, or empty to leave the Special Shop.
    std::optional<int> slot;
    std::string reason;
};

struct HeldItem
{
    int slot{0}; // 1-based visible slot index
    std::string title;
    std::string effect;
    int quantity{0};
};

struct ItemBagView
{
    std::vector<HeldItem> items;
};

struct ItemUseContext
{
    std::optional<int> energy;
    std::string mood;
    bool hasBadCondition{false};
    bool preparingForClimaxRace{false};
    bool isSummerCamp{false};
    std::vector<std::string> blockedTitles;
};

struct ItemUseDecision
{
    // 1-based slot to use, or empty to leave the item bag.
    std::optional<int> slot;
    std::string reason;
};

// Twinkle Star Climax point-ranking table (1st=10, 2nd=8, 3rd=6, 4th=4,
// 5th-6th=3, 7th-9th=2, 10th-13th=1, 14th+=0).
[[nodiscard]] int VictoryPointsForPlacement(int placement) noexcept;

// Normalizes item / goal strings for resilient OCR matching.
[[nodiscard]] std::string NormalizeTitle(std::string_view title);

// Parses Grade Point / Score goal progress text from the Trackblazer goal banner.
[[nodiscard]] std::optional<GradePointsProgress> ParseGradePointsProgress(std::string_view text);

// Decides whether Trackblazer should proactively race or force a race to meet
// the Grade Point quota while respecting fatigue and Summer Camp.
[[nodiscard]] RacePacingDecision DecideRacePacing(const RacePacingContext& context);

// Classifies and scores Special Shop / Training Goods items by title and effect text.
[[nodiscard]] ShopItemCategory ClassifyShopItem(std::string_view title, std::string_view effect);
[[nodiscard]] int ScoreShopItem(const ShopItem& item, const ShopContext& context);
[[nodiscard]] SpecialShopView ReadSpecialShop(const CareerObservation& observation);
[[nodiscard]] ShopDecision DecideShopPurchase(const SpecialShopView& shop, const ShopContext& context);

// Reads and selects consumable items from the Trackblazer item bag.
[[nodiscard]] ItemBagView ReadItemBag(const CareerObservation& observation);
[[nodiscard]] ItemUseDecision DecideItemUsage(const ItemBagView& bag, const ItemUseContext& context);

} // namespace UmaAssistant::CareerDomain::Climax
