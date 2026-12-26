#include "ClimaxScenarioModule.hpp"

#include "UmaAssistantCore/CareerDomain/CareerCalendar.hpp"
#include "UmaAssistantCore/Common/Text.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

namespace UmaAssistant::CareerDomain
{
namespace
{

bool Flag(const CareerObservation& observation, const std::string& key)
{
    const auto it = observation.scenarioFlags.find(key);
    return it != observation.scenarioFlags.end() && it->second;
}

std::string ScenarioText(const CareerObservation& observation, const std::string& key)
{
    const auto it = observation.scenarioTexts.find(key);
    return it == observation.scenarioTexts.end() ? std::string{} : it->second;
}

std::optional<int> ScenarioValue(const CareerObservation& observation, const std::string& key)
{
    const auto it = observation.scenarioValues.find(key);
    if (it == observation.scenarioValues.end() || !it->second.IsReliable())
        return std::nullopt;
    return it->second.Value();
}

bool ConsumesTurn(ActionIntentKind kind)
{
    return kind == ActionIntentKind::Training || kind == ActionIntentKind::Rest
        || kind == ActionIntentKind::Infirmary || kind == ActionIntentKind::Recreation
        || kind == ActionIntentKind::Race;
}

bool IsSummerCampState(const CareerState& state)
{
    return state.turnPositionText && CareerCalendar::IsSummerCamp(*state.turnPositionText);
}

bool IsPreDebutState(const CareerState& state)
{
    if (!state.turnPositionText)
        return false;
    return Text::ToLower(*state.turnPositionText).find("pre-debut") != std::string::npos;
}

bool IsApproachingSummerCamp(std::optional<int> turnIndex)
{
    if (!turnIndex)
        return false;
    // Classic Summer Camp starts at turn 37 (Early July); Senior at turn 61.
    return (*turnIndex >= 31 && *turnIndex <= 40) || (*turnIndex >= 55 && *turnIndex <= 64);
}

bool IsApproachingClimax(std::optional<int> turnIndex, bool isFinale)
{
    return isFinale || (turnIndex && *turnIndex >= 64);
}

} // namespace

void ClimaxScenarioModule::OnRunStart(CareerState& state, bool continueExistingCareer)
{
    UraScenarioModule::OnRunStart(state, continueExistingCareer);
    m_gradePointsRemaining.reset();
    m_shopCoins.reset();
    m_shopRefreshTurns.reset();
    m_climaxVictoryPoints = 0;
    m_recreationUnavailable = false;
    m_hasBadCondition = false;
    m_rivalRaceAvailable = false;
    m_lastShopCoins.reset();
    m_lastShopTurn = -1;
    m_inventory.clear();
    m_inventoryKnown = false;
    m_selectedItems.clear();
    m_megaphoneEndTurn = 0;
    ResetTurnVisits();
}

void ClimaxScenarioModule::ResetTurnVisits()
{
    m_shopVisitedThisTurn = false;
    m_itemsVisitedThisTurn = false;
    m_shopActionsThisVisit = 0;
    m_itemActionsThisVisit = 0;
    m_titleTaps.clear();
    m_shopCatalog.clear();
    m_shopPlan.clear();
    m_shopChecked.clear();
    m_shopBeforeScroll.reset();
    m_shopPlanned = false;
    m_shopDone = false;
    m_blockedItemTitles.clear();
}

void ClimaxScenarioModule::OnObserve(CareerState& state, const CareerObservation& observation)
{
    UraScenarioModule::OnObserve(state, observation);

    const auto id = Text::ToLower(observation.screenId);
    // A resumed optional race list has no main-page evidence. URA defaults
    // that case to fans, but Trackblazer uses the annual Result Pts quota.
    if (!m_isFinale && m_goal.kind == CareerGoalKind::Fans && id != "career_main")
    {
        m_goal.kind = CareerGoalKind::Unknown;
        state.fansToGoal = ObservedValue<int>::Unknown();
        m_goal.fansToGoal = ObservedValue<int>::Unknown();
        state.observedGoalKind = "grade_points";
    }

    if (const auto coins = ScenarioValue(observation, "shop_coins"))
        m_shopCoins = std::max(0, *coins);
    if (const auto refresh = ScenarioValue(observation, "shop_refresh_turns"))
        m_shopRefreshTurns = std::max(0, *refresh);

    if (observation.scenarioFlags.find("recreation_unavailable") != observation.scenarioFlags.end())
        m_recreationUnavailable = Flag(observation, "recreation_unavailable");
    if (observation.scenarioFlags.find("has_bad_condition") != observation.scenarioFlags.end())
        m_hasBadCondition = Flag(observation, "has_bad_condition");
    if (observation.scenarioFlags.find("rival_race_available") != observation.scenarioFlags.end())
        m_rivalRaceAvailable = Flag(observation, "rival_race_available");

    if (observation.screenKind == CareerScreenKind::MainTurn || id == "career_main")
    {
        auto title = Climax::ParseGradePointsProgress(ScenarioText(observation, "grade_points_title"));
        if (!title && m_goal.text.IsReliable())
            title = Climax::ParseGradePointsProgress(m_goal.text.Value());
        auto target = ScenarioValue(observation, "grade_points_target");
        if (!target && title) target = title->target;
        auto current = ScenarioValue(observation, "grade_points_current");
        if (!current)
        {
            // The left badge reads "50 pts" earned, while the same format
            // next to After in the header denotes points still needed.
            const auto earned = Climax::ParseGradePointsProgress(ScenarioText(observation, "grade_points_earned"));
            if (earned) current = earned->remaining;
        }
        auto remaining = ScenarioValue(observation, "grade_points_remaining");
        if (!remaining)
        {
            const auto left = Climax::ParseGradePointsProgress(ScenarioText(observation, "grade_points_left"));
            if (left) remaining = left->remaining;
        }
        if (!remaining && title) remaining = title->remaining;
        if (!remaining && target && current) remaining = *target - *current;
        if (m_goal.kind == CareerGoalKind::Completed) remaining = 0;

        // Never carry last turn's deficit through an unreadable main page.
        m_gradePointsRemaining.reset();
        if (!m_isFinale && (remaining || target || m_goal.kind == CareerGoalKind::Fans))
        {
            if (remaining) m_gradePointsRemaining = std::max(0, *remaining);
            // The shared goal parser cannot classify Result Pts. A readable
            // quota on Main releases the same post-race wait as other goals.
            if ((remaining || target) && (state.raceReplayFlowCompleted || state.lastIntent.kind == ActionIntentKind::Race))
                DisarmGoalCompletionProbe(state);
            state.observedGoalKind = "grade_points";
            state.fansToGoal = ObservedValue<int>::Unknown();
            m_goal.fansToGoal = ObservedValue<int>::Unknown();
            if (m_goal.kind != CareerGoalKind::Completed) m_goal.kind = CareerGoalKind::Unknown;
            m_hasPendingRace = false;
        }
        // During Twinkle Star Climax, training turns happen between legs: only
        // force a race when the visible countdown has reached 0.
        if (m_isFinale && m_goal.turnsToGoal.IsReliable() && m_goal.turnsToGoal.Value() > 0)
            m_hasPendingRace = false;
    }
    else if (id == "climax_special_shop")
    {
        m_shopVisitedThisTurn = true;
        m_lastShopTurn = m_currentTurnIndex;
        if (m_shopCoins) m_lastShopCoins = m_shopCoins;
    }
    else if (id == "climax_items" || id == "climax_exchange_complete")
    {
        if (id == "climax_items")
        {
            // The bag lists everything held; an exchange lists only what was bought.
            m_itemsVisitedThisTurn = true;
            m_inventoryKnown = true;
            m_inventory.clear();
        }
        m_selectedItems.clear();
        for (const auto& item : Climax::ReadItemBag(observation).items)
        {
            m_inventory[item.title] = item.quantity;
            if (item.selected) m_selectedItems.push_back(item.title);
        }
    }
}

void ClimaxScenarioModule::OnTurnActionSubmitted(
    CareerState& state,
    const ActionIntent& intent,
    const CareerObservation& source)
{
    UraScenarioModule::OnTurnActionSubmitted(state, intent, source);
    if (intent.scenarioAction)
    {
        if (intent.customActionName == "item.use")
        {
            for (const auto& title : m_selectedItems)
            {
                --m_inventory[title];
                if (const auto* info = Climax::FindItem(title);
                    info && info->category == Climax::ShopItemCategory::TrainingMegaphone)
                    m_megaphoneEndTurn = state.turnIndex + info->turns;
            }
            m_selectedItems.clear();
        }
        return;
    }
    if (ConsumesTurn(intent.kind))
        ResetTurnVisits();
}

CareerRaceResultApplication ClimaxScenarioModule::OnRaceResultConfirmed(
    CareerState& state,
    const CareerRaceResultObservation& result)
{
    const auto* objective = FindObjective(state.currentObjectiveId);
    if (!objective || Text::ToLower(objective->kind) != "climax_race")
        return UraScenarioModule::OnRaceResultConfirmed(state, result);

    if (state.raceRetryDeclined)
        return {false, false, "Declined race retry has no confirmed race result to apply."};
    if (result.placement < 1 || !std::isfinite(result.confidence)
        || result.confidence <= 0.0 || result.confidence > 1.0)
        return {false, false, "Verified Climax race placement or confidence is invalid."};

    const auto expectedRaceId = !state.currentRaceId.empty()
        ? state.currentRaceId : ResolveCurrentRaceId(state);
    if (expectedRaceId.empty() || Text::ToLower(expectedRaceId) != Text::ToLower(result.raceId))
        return {false, false, "Verified Climax race result does not match the active Climax leg."};

    // Twinkle Star Climax uses a 3-race Victory Points ranking system: even a
    // non-1st placement earns Victory Points and advances to the next leg.
    ++state.turnIndex;
    state.turnIndexEvidence = ObservedValue<int>::Make(
        state.turnIndex, 0.5, ObservationSource::Derived, "advanced after confirmed Climax race leg");
    state.lastRacePlacement = ObservedValue<int>::Make(
        result.placement, result.confidence, ObservationSource::TemplateMatch,
        "verified Twinkle Star Climax race leg");
    state.racePlacements[Text::ToLower(expectedRaceId)] = result.placement;
    m_climaxVictoryPoints += Climax::VictoryPointsForPlacement(result.placement);

    AdvanceObjectiveAfterRace(state, *objective);
    m_goalCompletionProbeArmed = true;
    return {true, false, {}};
}

Climax::RacePacingContext ClimaxScenarioModule::BuildRacePacingContext(
    const CareerState& state,
    int restThreshold) const
{
    Climax::RacePacingContext context;
    if (m_currentTurnIndexObserved)
        context.turnIndex = m_currentTurnIndex;
    else if (state.turnIndex > 0)
        context.turnIndex = state.turnIndex;
    if (m_goal.turnsToGoal.IsReliable())
        context.turnsToDeadline = m_goal.turnsToGoal.Value();
    context.gradePointsRemaining = m_gradePointsRemaining;
    if (state.energy.IsReliable())
        context.energy = state.energy.Value();
    context.shopCoins = m_shopCoins;
    context.consecutiveRaceTurns = m_consecutiveRaceTurns;
    context.wouldBeThirdRace = WouldBeThirdRace();
    context.isSummerCamp = IsSummerCampState(state);
    context.isPreDebut = IsPreDebutState(state);
    context.rivalRaceAvailable = m_rivalRaceAvailable;
    context.raceUnavailableThisTurn = m_unavailableRaceTurn.has_value()
        && *m_unavailableRaceTurn == state.turnIndex;
    context.restThreshold = restThreshold;
    return context;
}

bool ClimaxScenarioModule::MustRaceNow() const
{
    if (m_isFinale)
        return !m_goal.turnsToGoal.IsReliable() || m_goal.turnsToGoal.Value() <= 0;

    if (UraScenarioModule::MustRaceNow())
        return true;

    if (m_gradePointsRemaining.has_value() && *m_gradePointsRemaining > 0
        && m_goal.turnsToGoal.IsReliable())
    {
        Climax::RacePacingContext context;
        context.gradePointsRemaining = m_gradePointsRemaining;
        context.turnsToDeadline = m_goal.turnsToGoal.Value();
        return Climax::DecideRacePacing(context).kind == Climax::RacePacingKind::MandatoryRace;
    }
    return false;
}

bool ClimaxScenarioModule::ShouldDeferRace(const CareerState& state) const
{
    // The runner page is past entry confirmation. Finish the committed
    // race without clearing the conservative streak count on resume.
    if (Text::ToLower(state.lastScreenId) == "race_runner" || MustRaceNow())
        return false;
    return WouldBeThirdRace();
}

Climax::ItemUseContext ClimaxScenarioModule::BuildItemUseContext(const CareerState& state) const
{
    Climax::ItemUseContext context;
    if (state.energy.IsReliable())
        context.energy = state.energy.Value();
    if (state.mood.IsReliable())
        context.mood = state.mood.Value();
    context.hasBadCondition = m_hasBadCondition || state.infirmaryAvailable;
    context.preparingForClimaxRace = m_isFinale
        && (!m_goal.turnsToGoal.IsReliable() || m_goal.turnsToGoal.Value() <= 0);
    context.isSummerCamp = IsSummerCampState(state);
    constexpr int trainingEnergy = 50;
    const auto pacing = Climax::DecideRacePacing(BuildRacePacingContext(state, trainingEnergy));
    // Megaphones bought shortly before Summer Camp are kept for it.
    context.willTrain = pacing.kind == Climax::RacePacingKind::None && !MustRaceNow()
        && context.energy.value_or(0) >= trainingEnergy && !IsApproachingSummerCamp(state.turnIndex);
    context.megaphoneActive = state.turnIndex < m_megaphoneEndTurn;
    context.blockedTitles = m_blockedItemTitles;
    return context;
}

Climax::ShopContext ClimaxScenarioModule::BuildShopContext(const CareerState& state) const
{
    Climax::ShopContext context;
    if (m_currentTurnIndexObserved)
        context.turnIndex = m_currentTurnIndex;
    if (state.energy.IsReliable())
        context.energy = state.energy.Value();
    if (state.mood.IsReliable())
        context.mood = state.mood.Value();
    context.hasBadCondition = m_hasBadCondition || state.infirmaryAvailable;
    context.approachingSummerCamp = IsApproachingSummerCamp(context.turnIndex);
    context.approachingClimax = IsApproachingClimax(context.turnIndex, m_isFinale);
    return context;
}

bool ClimaxScenarioModule::ShouldOpenShopOnMain(const CareerObservation& observation) const
{
    if (m_shopVisitedThisTurn || !Flag(observation, "shop_available"))
        return false;
    const auto coins = ScenarioValue(observation, "shop_coins");
    if (!coins || *coins < kMinimumShopCoins)
        return false;
    // New coins, or a lineup that has refreshed since the last visit.
    return m_lastShopCoins != coins || m_currentTurnIndex - m_lastShopTurn >= Climax::kShopRefreshIntervalTurns;
}

bool ClimaxScenarioModule::ShouldOpenItemsOnMain(
    const CareerState& state,
    const CareerObservation& observation) const
{
    if (m_itemsVisitedThisTurn || !Flag(observation, "items_badge"))
        return false;
    if (!m_inventoryKnown)
        return true;
    Climax::ItemBagView held;
    for (const auto& [title, quantity] : m_inventory)
        held.items.push_back({static_cast<int>(held.items.size()) + 1, title, {}, quantity, false});
    return Climax::DecideItemUsage(held, BuildItemUseContext(state)).slot.has_value();
}

ActionIntent ClimaxScenarioModule::DecideShopList(
    const CareerState& state, const CareerObservation& observation) const
{
    const auto act = [](std::string action, std::string reason) {
        return ActionIntent::MakeScenarioAction(std::move(action), std::move(reason));
    };
    const auto contains = [](const std::vector<std::string>& titles, const std::string& title) {
        return std::find(titles.begin(), titles.end(), title) != titles.end();
    };
    if (++m_shopActionsThisVisit > kMaxShopActionsPerVisit)
        return act("shop.back", "Leave the Shop after reaching the per-visit limit.");
    if (m_shopDone)
        return act("shop.back", "Shopping is finished for this turn.");

    const auto shop = Climax::ReadSpecialShop(observation);
    std::string visible;
    for (const auto& item : shop.items) visible += item.title + '\n';
    const bool listEnd = m_shopBeforeScroll == visible;

    if (!m_shopPlanned)
    {
        // Purchased items sink to the bottom, so nothing for sale follows one.
        bool soldOutSeen = false;
        for (auto item : shop.items)
        {
            soldOutSeen = soldOutSeen || item.soldOut;
            if (item.soldOut || std::any_of(m_shopCatalog.begin(), m_shopCatalog.end(),
                    [&](const auto& known) { return known.title == item.title; }))
                continue;
            item.slot = static_cast<int>(m_shopCatalog.size()) + 1;
            if (const auto held = m_inventory.find(item.title); held != m_inventory.end())
                item.ownedCount = held->second;
            m_shopCatalog.push_back(std::move(item));
        }
        if (!listEnd && !soldOutSeen)
        {
            m_shopBeforeScroll = visible;
            return act("shop.scroll_down", "Read the rest of the Shop lineup.");
        }
        m_shopPlanned = true;
        m_shopBeforeScroll.reset();
        m_shopPlan = Climax::PlanShopPurchases({shop.coins, std::nullopt, m_shopCatalog}, BuildShopContext(state));
    }

    for (const auto& item : shop.items)
    {
        if (item.soldOut || !contains(m_shopPlan, item.title) || contains(m_shopChecked, item.title)) continue;
        if (Flag(observation, "shop_item_" + std::to_string(item.slot) + "_checked"))
        {
            m_shopChecked.push_back(item.title);
            continue;
        }
        if (++m_titleTaps[item.title] > kMaxTapsPerTitle)
        {
            std::erase(m_shopPlan, item.title); // the checkbox does not respond
            continue;
        }
        m_shopBeforeScroll.reset();
        return act("shop.item_" + std::to_string(item.slot), "Select " + item.title + ".");
    }
    if (m_shopChecked.size() < m_shopPlan.size() && m_shopBeforeScroll != visible)
    {
        m_shopBeforeScroll = visible;
        return act("shop.scroll_up", "Find the remaining planned items.");
    }
    if (m_shopChecked.empty())
    {
        m_shopDone = true;
        return act("shop.back", "No worthwhile affordable item in the Shop.");
    }
    return act("shop.confirm", "Buy " + std::to_string(m_shopChecked.size()) + " selected item(s).");
}

// "Exchange Complete" (use what was just bought) and the "Training Items" bag
// share their rows: pick a quantity with "+", then Confirm Use.
ActionIntent ClimaxScenarioModule::DecideItemPage(
    const CareerState& state, const CareerObservation& observation) const
{
    if (++m_itemActionsThisVisit > kMaxItemActionsPerVisit)
        return ActionIntent::MakeScenarioAction("items.back", "Leave the item page after reaching the per-visit limit.");
    const auto bag = Climax::ReadItemBag(observation);
    for (;;)
    {
        const auto decision = Climax::DecideItemUsage(bag, BuildItemUseContext(state));
        if (!decision.slot) break;
        const auto item = std::find_if(bag.items.begin(), bag.items.end(),
            [&](const auto& held) { return held.slot == *decision.slot; });
        if (++m_titleTaps["use:" + item->title] <= kMaxTapsPerTitle)
            return ActionIntent::MakeScenarioAction("items.slot_" + std::to_string(*decision.slot), decision.reason);
        m_blockedItemTitles.push_back(item->title); // "+" is unavailable for it
    }
    if (std::any_of(bag.items.begin(), bag.items.end(), [](const auto& item) { return item.selected; }))
        return ActionIntent::MakeScenarioAction("items.confirm_use", "Use the selected Training Items.");
    return ActionIntent::MakeScenarioAction("items.back", "Keep the remaining Training Items.");
}

std::optional<ActionIntent> ClimaxScenarioModule::GetScreenIntent(
    const CareerState& state,
    const CareerObservation& observation) const
{
    const auto id = Text::ToLower(observation.screenId);
    if (id == "career_main")
    {
        if (ShouldOpenShopOnMain(observation))
            return ActionIntent::MakeScenarioAction("action.special_shop", "Spend Shop Coins in the Shop.");
        if (ShouldOpenItemsOnMain(state, observation))
            return ActionIntent::MakeScenarioAction("action.items", "Check Training Items before acting this turn.");
        return std::nullopt;
    }
    if (id == "climax_shop_notice")
        return m_shopVisitedThisTurn
            ? ActionIntent::MakeScenarioAction("shop_notice.cancel", "The Shop was already visited this turn.")
            : ActionIntent::MakeScenarioAction("shop_notice.open", "The Shop has a new lineup.");
    if (id == "climax_special_shop")
        return DecideShopList(state, observation);
    if (id == "climax_shop_confirmation")
    {
        const auto listed = Climax::ReadSpecialShop(observation).items;
        const bool asPlanned = !m_shopChecked.empty() && !listed.empty()
            && std::all_of(listed.begin(), listed.end(), [&](const auto& item) {
                   return std::find(m_shopChecked.begin(), m_shopChecked.end(), item.title) != m_shopChecked.end();
               });
        m_shopDone = true;
        return asPlanned
            ? ActionIntent::MakeScenarioAction("shop.buy", "Buy the selected Training Items.")
            : ActionIntent::MakeScenarioAction("shop.cancel", "The purchase lists items that were not planned.");
    }
    if (id == "climax_exchange_complete" || id == "climax_items")
        return DecideItemPage(state, observation);
    if (id == "climax_item_confirmation")
        return m_selectedItems.empty()
            ? ActionIntent::MakeScenarioAction("item.cancel", "No Training Item was chosen by this run.")
            : ActionIntent::MakeScenarioAction("item.use", "Use the selected Training Items.");

    return UraScenarioModule::GetScreenIntent(state, observation);
}

std::optional<ActionIntent> ClimaxScenarioModule::GetTrainingOverride(
    const CareerState& state,
    int restThreshold,
    bool smartStrategy) const
{
    if (m_inheritancePending)
        return UraScenarioModule::GetTrainingOverride(state, restThreshold, smartStrategy);
    if (m_unavailableRaceTurn && *m_unavailableRaceTurn == state.turnIndex)
        return std::nullopt;

    if (m_isFinale || Text::ToLower(state.phaseId) == "finale_underway")
    {
        if (m_goal.turnsToGoal.IsReliable() && m_goal.turnsToGoal.Value() > 0)
        {
            auto baseOverride = UraScenarioModule::GetTrainingOverride(state, restThreshold, smartStrategy);
            if (baseOverride && baseOverride->kind == ActionIntentKind::Recreation && m_recreationUnavailable)
                return std::nullopt;
            return baseOverride;
        }
        if (m_hasPendingRace)
            return ActionIntent::MakeRace(
                "finale", {}, "A Twinkle Star Climax race leg is due.",
                m_goal.text.IsReliable() ? m_goal.text.confidence : 1.0,
                m_goal.text.IsReliable() ? m_goal.text.source : ObservationSource::Derived);
    }

    const auto pacing = Climax::DecideRacePacing(BuildRacePacingContext(state, restThreshold));
    if (pacing.kind == Climax::RacePacingKind::MandatoryRace
        || pacing.kind == Climax::RacePacingKind::ProactiveRace)
    {
        const std::string target = pacing.kind == Climax::RacePacingKind::MandatoryRace
            ? "grade_points" : "optional_climax";
        const double confidence = m_goal.text.IsReliable() ? m_goal.text.confidence : 0.85;
        const auto source = m_goal.text.IsReliable() ? m_goal.text.source : ObservationSource::Derived;
        return ActionIntent::MakeRace(target, {}, pacing.reason, confidence, source);
    }

    auto baseOverride = UraScenarioModule::GetTrainingOverride(state, restThreshold, smartStrategy);
    if (baseOverride && baseOverride->kind == ActionIntentKind::Recreation && m_recreationUnavailable)
        return std::nullopt;
    return baseOverride;
}

void ClimaxScenarioModule::Register()
{
    ScenarioRegistry::Instance().RegisterFactory("climax", [] {
        return std::make_shared<ClimaxScenarioModule>();
    });
}

} // namespace UmaAssistant::CareerDomain
