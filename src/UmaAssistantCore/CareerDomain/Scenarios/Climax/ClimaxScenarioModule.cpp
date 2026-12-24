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
    ResetTurnVisits();
}

void ClimaxScenarioModule::ResetTurnVisits()
{
    m_shopVisitedThisTurn = false;
    m_itemsVisitedThisTurn = false;
    m_shopActionsThisVisit = 0;
    m_itemActionsThisVisit = 0;
    m_chosenShopTitle.clear();
    m_chosenItemTitle.clear();
    m_blockedShopTitles.clear();
    m_blockedItemTitles.clear();
}

void ClimaxScenarioModule::OnObserve(CareerState& state, const CareerObservation& observation)
{
    UraScenarioModule::OnObserve(state, observation);

    const auto id = Text::ToLower(observation.screenId);
    if (const auto remaining = ScenarioValue(observation, "grade_points_remaining"))
        m_gradePointsRemaining = std::max(0, *remaining);
    else if (const auto current = ScenarioValue(observation, "grade_points_current"))
    {
        if (const auto target = ScenarioValue(observation, "grade_points_target"))
            m_gradePointsRemaining = std::max(0, *target - *current);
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
        if (!ScenarioValue(observation, "grade_points_remaining").has_value() && m_goal.text.IsReliable())
        {
            if (const auto parsed = Climax::ParseGradePointsProgress(m_goal.text.Value());
                parsed && parsed->HasProgress())
            {
                m_gradePointsRemaining = parsed->RemainingPoints();
                state.observedGoalKind = "grade_points";
            }
            else if (m_goal.kind == CareerGoalKind::Completed)
            {
                m_gradePointsRemaining = 0;
            }
        }
        else if (m_gradePointsRemaining.has_value() && state.observedGoalKind.empty())
        {
            state.observedGoalKind = "grade_points";
        }
        // During Twinkle Star Climax, training turns happen between legs: only
        // force a race when the visible countdown has reached 0.
        if (m_isFinale && m_goal.turnsToGoal.IsReliable() && m_goal.turnsToGoal.Value() > 0)
            m_hasPendingRace = false;
    }
    else if (id == "climax_special_shop")
    {
        m_shopVisitedThisTurn = true;
    }
    else if (id == "climax_items")
    {
        m_itemsVisitedThisTurn = true;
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
        if (intent.customActionName == "shop.buy")
            m_chosenShopTitle.clear();
        else if (intent.customActionName == "item.use")
            m_chosenItemTitle.clear();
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
    (void)state;
    if (MustRaceNow())
        return false;
    return WouldBeThirdRace();
}

bool ClimaxScenarioModule::ShouldOpenItemsOnMain(
    const CareerState& state,
    const CareerObservation& observation) const
{
    if (m_hasBadCondition || state.infirmaryAvailable)
        return true;
    if (state.energy.IsReliable() && state.energy.Value() <= 45)
        return true;
    if (state.mood.IsReliable())
    {
        const auto mood = Text::ToLower(state.mood.Value());
        if (mood == "normal" || mood == "bad" || mood == "awful")
            return true;
    }
    if (m_isFinale && (!m_goal.turnsToGoal.IsReliable() || m_goal.turnsToGoal.Value() <= 0))
        return true;
    return Flag(observation, "items_recommended");
}

std::optional<ActionIntent> ClimaxScenarioModule::GetScreenIntent(
    const CareerState& state,
    const CareerObservation& observation) const
{
    const auto id = Text::ToLower(observation.screenId);
    if (id == "career_main")
    {
        // Only open Special Shop / Items when the patch profile actually exposes
        // those buttons and indicators (stays inert before live captures).
        if (!m_shopVisitedThisTurn && Flag(observation, "shop_available") && Flag(observation, "shop_badge"))
            return ActionIntent::MakeScenarioAction(
                "action.special_shop", "Special Shop has available stock; inspect purchases.");
        if (!m_itemsVisitedThisTurn && Flag(observation, "items_available")
            && ShouldOpenItemsOnMain(state, observation))
            return ActionIntent::MakeScenarioAction(
                "action.items", "Check Trackblazer Training Goods before acting this turn.");
        return std::nullopt;
    }

    if (id == "climax_special_shop")
    {
        if (++m_shopActionsThisVisit > kMaxShopActionsPerVisit)
            return ActionIntent::MakeScenarioAction(
                "shop.back", "Leave the Special Shop after reaching the per-visit limit.");
        Climax::ShopContext context;
        if (m_currentTurnIndexObserved)
            context.turnIndex = m_currentTurnIndex;
        if (state.energy.IsReliable())
            context.energy = state.energy.Value();
        context.approachingSummerCamp = IsApproachingSummerCamp(context.turnIndex);
        context.approachingClimax = IsApproachingClimax(context.turnIndex, m_isFinale);
        context.blockedTitles = m_blockedShopTitles;

        const auto shop = Climax::ReadSpecialShop(observation);
        const auto decision = Climax::DecideShopPurchase(shop, context);
        if (!decision.slot)
            return ActionIntent::MakeScenarioAction("shop.back", decision.reason);
        for (const auto& item : shop.items)
            if (item.slot == *decision.slot)
                m_chosenShopTitle = item.title;
        return ActionIntent::MakeScenarioAction(
            "shop.item_" + std::to_string(*decision.slot), decision.reason);
    }

    if (id == "climax_shop_confirmation")
    {
        const auto title = Climax::NormalizeTitle(ScenarioText(observation, "shop_item_title"));
        const auto chosen = Climax::NormalizeTitle(m_chosenShopTitle);
        if (chosen.empty())
            return ActionIntent::MakeScenarioAction(
                "shop.cancel", "No Special Shop item was chosen this visit; return to the shop.");
        if (!title.empty() && title.find(chosen) == std::string::npos
            && chosen.find(title) == std::string::npos)
            return ActionIntent::MakeScenarioAction(
                "shop.cancel", "Special Shop confirmation shows a different item than selected.");
        return ActionIntent::MakeScenarioAction("shop.buy", "Confirm purchase of " + m_chosenShopTitle + ".");
    }

    if (id == "climax_items")
    {
        if (++m_itemActionsThisVisit > kMaxItemActionsPerVisit)
            return ActionIntent::MakeScenarioAction(
                "items.back", "Leave the Training Goods bag after reaching the per-visit limit.");
        Climax::ItemUseContext context;
        if (state.energy.IsReliable())
            context.energy = state.energy.Value();
        if (state.mood.IsReliable())
            context.mood = state.mood.Value();
        context.hasBadCondition = m_hasBadCondition || state.infirmaryAvailable;
        context.preparingForClimaxRace = m_isFinale
            && (!m_goal.turnsToGoal.IsReliable() || m_goal.turnsToGoal.Value() <= 0);
        context.isSummerCamp = IsSummerCampState(state);
        context.blockedTitles = m_blockedItemTitles;

        const auto bag = Climax::ReadItemBag(observation);
        const auto decision = Climax::DecideItemUsage(bag, context);
        if (!decision.slot)
            return ActionIntent::MakeScenarioAction("items.back", decision.reason);
        for (const auto& item : bag.items)
            if (item.slot == *decision.slot)
                m_chosenItemTitle = item.title;
        return ActionIntent::MakeScenarioAction(
            "items.slot_" + std::to_string(*decision.slot), decision.reason);
    }

    if (id == "climax_item_confirmation")
    {
        const auto title = Climax::NormalizeTitle(ScenarioText(observation, "item_title"));
        const auto chosen = Climax::NormalizeTitle(m_chosenItemTitle);
        if (chosen.empty())
            return ActionIntent::MakeScenarioAction(
                "item.cancel", "No Training Good was chosen this visit; return to the item bag.");
        if (!title.empty() && title.find(chosen) == std::string::npos
            && chosen.find(title) == std::string::npos)
            return ActionIntent::MakeScenarioAction(
                "item.cancel", "Item confirmation shows a different Training Good than selected.");
        return ActionIntent::MakeScenarioAction("item.use", "Use " + m_chosenItemTitle + ".");
    }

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
