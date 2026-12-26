#pragma once

#include "UmaAssistantCore/CareerDomain/Scenarios/Ura/UraScenarioModule.hpp"
#include "ClimaxPolicy.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace UmaAssistant::CareerDomain
{

// Trackblazer (Make a New Track / Climax): inherits URA's turn, training,
// calendar, and race execution infrastructure, and patches only what differs:
// 1. Universal Grade Point quotas instead of character-specific goal chains.
// 2. Proactive optional racing for Grade Points and Shop Coins.
// 3. Special Shop purchases and Training Goods (Item Bag) usage.
// 4. Twinkle Star Climax 3-leg point-ranking finale with training turns between legs.
class ClimaxScenarioModule : public UraScenarioModule
{
public:
    [[nodiscard]] std::string GetScenarioId() const override { return "climax"; }
    [[nodiscard]] std::string GetDisplayName() const override { return "Trackblazer"; }

    void OnRunStart(CareerState& state, bool continueExistingCareer = false) override;
    void OnObserve(CareerState& state, const CareerObservation& observation) override;
    void OnTurnActionSubmitted(
        CareerState& state,
        const ActionIntent& intent,
        const CareerObservation& source) override;
    CareerRaceResultApplication OnRaceResultConfirmed(
        CareerState& state,
        const CareerRaceResultObservation& result) override;
    [[nodiscard]] bool MustRaceNow() const override;
    [[nodiscard]] bool ShouldDeferRace(const CareerState& state) const override;
    [[nodiscard]] std::optional<ActionIntent> GetScreenIntent(
        const CareerState& state,
        const CareerObservation& observation) const override;
    [[nodiscard]] std::optional<ActionIntent> GetTrainingOverride(
        const CareerState& state,
        int restThreshold,
        bool smartStrategy) const override;

    [[nodiscard]] std::optional<int> GradePointsRemaining() const noexcept { return m_gradePointsRemaining; }
    [[nodiscard]] std::optional<int> ShopCoins() const noexcept { return m_shopCoins; }
    [[nodiscard]] int ClimaxVictoryPoints() const noexcept { return m_climaxVictoryPoints; }

    static void Register();

private:
    void ResetTurnVisits();
    [[nodiscard]] Climax::RacePacingContext BuildRacePacingContext(
        const CareerState& state,
        int restThreshold) const;
    [[nodiscard]] Climax::ItemUseContext BuildItemUseContext(const CareerState& state) const;
    [[nodiscard]] Climax::ShopContext BuildShopContext(const CareerState& state) const;
    [[nodiscard]] bool ShouldOpenShopOnMain(const CareerObservation& observation) const;
    [[nodiscard]] bool ShouldOpenItemsOnMain(
        const CareerState& state,
        const CareerObservation& observation) const;
    [[nodiscard]] ActionIntent DecideShopList(const CareerState& state, const CareerObservation& observation) const;
    [[nodiscard]] ActionIntent DecideItemPage(
        const CareerState& state,
        const CareerObservation& observation) const;

    // Hard per-visit limits so OCR misreads on shop/item screens can never loop.
    static constexpr int kMaxShopActionsPerVisit = 40;
    static constexpr int kMaxItemActionsPerVisit = 16;
    static constexpr int kMaxTapsPerTitle = 2;
    // The cheapest item worth buying.
    static constexpr int kMinimumShopCoins = 10;

    std::optional<int> m_gradePointsRemaining;
    std::optional<int> m_shopCoins;
    std::optional<int> m_shopRefreshTurns;
    int m_climaxVictoryPoints{0};
    bool m_recreationUnavailable{false};
    bool m_hasBadCondition{false};
    bool m_rivalRaceAvailable{false};

    bool m_shopVisitedThisTurn{false};
    bool m_itemsVisitedThisTurn{false};
    // GetScreenIntent is const; remember shop/item selections until confirmed.
    mutable int m_shopActionsThisVisit{0};
    mutable int m_itemActionsThisVisit{0};
    mutable std::unordered_map<std::string, int> m_titleTaps;
    // Shop visit: read the whole list, plan, then check the planned rows.
    mutable std::vector<Climax::ShopItem> m_shopCatalog;
    mutable std::vector<std::string> m_shopPlan;
    mutable std::vector<std::string> m_shopChecked;
    // The rows seen before the last scroll; unchanged rows mean the list's end.
    mutable std::optional<std::string> m_shopBeforeScroll;
    mutable bool m_shopPlanned{false};
    mutable bool m_shopDone{false};
    mutable std::vector<std::string> m_blockedItemTitles;

    // Coins and turn at the last shop visit, to skip visits that change nothing.
    std::optional<int> m_lastShopCoins;
    int m_lastShopTurn{-1};
    // Items held, by title. Unknown until a page listing the bag was read.
    std::unordered_map<std::string, int> m_inventory;
    bool m_inventoryKnown{false};
    std::vector<std::string> m_selectedItems;
    int m_megaphoneEndTurn{0};
};

} // namespace UmaAssistant::CareerDomain
