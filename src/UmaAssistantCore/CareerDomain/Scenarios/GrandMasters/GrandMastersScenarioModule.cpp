#include "GrandMastersScenarioModule.hpp"

#include "UmaAssistantCore/Common/Text.hpp"

#include <algorithm>
#include <memory>

namespace UmaAssistant::CareerDomain
{
namespace
{

using GrandMasters::Goddess;

bool Flag(const CareerObservation& observation, const std::string& key)
{
    const auto it = observation.scenarioFlags.find(key);
    return it != observation.scenarioFlags.end() && it->second;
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

} // namespace

void GrandMastersScenarioModule::OnRunStart(CareerState& state, bool continueExistingCareer)
{
    UraScenarioModule::OnRunStart(state, continueExistingCareer);
    m_levels = {};
    if (!continueExistingCareer)
        for (const auto goddess : GrandMasters::kGoddesses)
            m_levels.Set(goddess, 0);
    m_pendingWisdom.reset();
    m_pendingWisdomTurn.reset();
    m_canReopenTree = false;
    m_mainIsCurrent = false;
    m_turnsToYearEndRace.reset();
    m_yearEndRaceInProgress = false;
    m_yearEndResults = {};
}

void GrandMastersScenarioModule::OnObserve(CareerState& state, const CareerObservation& observation)
{
    UraScenarioModule::OnObserve(state, observation);

    const auto id = Text::ToLower(observation.screenId);
    if (observation.screenKind == CareerScreenKind::MainTurn || id == "career_main")
    {
        m_mainIsCurrent = true;
        m_yearEndRaceInProgress = false;
        // Prefer the countdown on screen; fall back to the fixed schedule.
        if (const auto turns = ScenarioValue(observation, "turns_to_year_end_race"))
            m_turnsToYearEndRace = std::max(0, *turns);
        else
            m_turnsToYearEndRace = m_currentTurnIndexObserved && !m_isFinale
                ? GrandMasters::TurnsUntilYearEndRace(m_currentTurnIndex) : std::nullopt;
        m_canReopenTree = observation.scenarioFlags.find("wisdom_ready") != observation.scenarioFlags.end();
        if (m_canReopenTree && !Flag(observation, "wisdom_ready"))
        {
            m_pendingWisdom.reset();
            m_pendingWisdomTurn.reset();
        }
    }
    else if (id == "grand_masters_insight_tree_learnable" || id == "grand_masters_insight_tree")
        ReadInsightTree(observation);
    else if (id == "grand_masters_year_end_race_day" || id == "grand_masters_year_end_race_details")
        m_yearEndRaceInProgress = true;
    else if (id == "grand_masters_year_end_race_result")
    {
        m_yearEndRaceInProgress = false;
        RecordYearEndResult(observation);
    }
}

void GrandMastersScenarioModule::ReadInsightTree(const CareerObservation& observation)
{
    for (const auto goddess : GrandMasters::kGoddesses)
    {
        // The plate under each goddess reads "Unobtained" or "Lvl N".
        const std::string name(GrandMasters::GoddessName(goddess));
        auto level = ScenarioValue(observation, "insight_level_" + name);
        if (level && (*level < 1 || *level > GrandMasters::kMaxInsightLevel))
            level.reset();
        // The letters of "Unobtained" also fall where the digit would be.
        if (Flag(observation, "insight_unobtained_" + name))
            level = 0;
        const auto known = m_levels.Of(goddess);
        // A level rises one at a time, so any other jump is a misread digit.
        if (level && (!known || *level == *known + 1))
            m_levels.Set(goddess, *level);
    }

    if (Text::ToLower(observation.screenId) != "grand_masters_insight_tree_learnable")
        return;
    m_pendingWisdom.reset();
    for (const auto goddess : GrandMasters::kGoddesses)
        if (Flag(observation, "wisdom_" + std::string(GrandMasters::GoddessName(goddess))))
            m_pendingWisdom = goddess;
    if (!m_pendingWisdomTurn && m_currentTurnIndexObserved)
        m_pendingWisdomTurn = m_currentTurnIndex;
}

void GrandMastersScenarioModule::RecordYearEndResult(const CareerObservation& observation)
{
    const auto lost = observation.scenarioFlags.find("year_end_race_lost");
    if (lost == observation.scenarioFlags.end() || !m_currentTurnIndexObserved)
        return;
    // m_currentTurnIndex is the last turn read on Career Main; the race follows it.
    if (const auto race = GrandMasters::NextYearEndRace(m_currentTurnIndex))
        m_yearEndResults[static_cast<std::size_t>(race->year - 1)] = !lost->second;
}

void GrandMastersScenarioModule::OnTurnActionSubmitted(
    CareerState& state,
    const ActionIntent& intent,
    const CareerObservation& source)
{
    UraScenarioModule::OnTurnActionSubmitted(state, intent, source);
    if (Text::ToLower(source.screenId) == "grand_masters_absorb_confirmation")
    {
        if (m_pendingWisdom)
            m_levels.Raise(*m_pendingWisdom);
        else
            m_levels = {}; // Some goddess gained a level; the next tree tells which.
        m_pendingWisdom.reset();
        m_pendingWisdomTurn.reset();
    }
    else if (ConsumesTurn(intent.kind))
        m_mainIsCurrent = false;
}

bool GrandMastersScenarioModule::MustRaceNow() const
{
    return m_yearEndRaceInProgress || UraScenarioModule::MustRaceNow();
}

GrandMasters::AbsorbDecision GrandMastersScenarioModule::DecidePendingWisdom(const CareerState& state) const
{
    // The popup appears before the new turn's Career Main, so Energy and the
    // countdown may still be last turn's; decide a wait on Career Main instead.
    if (m_canReopenTree && !m_mainIsCurrent && m_pendingWisdom == Goddess::Darley)
        return {false, "Decide on Career Main, where this turn's Energy is shown."};
    GrandMasters::AbsorbContext context;
    context.goddess = m_pendingWisdom;
    if (state.energy.IsReliable())
        context.energy = state.energy.Value();
    context.turnsToYearEndRace = m_turnsToYearEndRace;
    context.canReopenTree = m_canReopenTree;
    if (m_pendingWisdomTurn && m_currentTurnIndexObserved)
        context.turnsHeld = std::max(0, m_currentTurnIndex - *m_pendingWisdomTurn);
    return GrandMasters::DecideAbsorb(context);
}

std::optional<ActionIntent> GrandMastersScenarioModule::GetScreenIntent(
    const CareerState& state,
    const CareerObservation& observation) const
{
    const auto id = Text::ToLower(observation.screenId);
    if (id == "career_main" && Flag(observation, "wisdom_ready"))
    {
        const auto decision = DecidePendingWisdom(state);
        if (decision.absorb)
            return ActionIntent::MakeScenarioAction("action.insight_tree", decision.reason);
        return std::nullopt;
    }
    if (id == "grand_masters_insight_tree_learnable")
    {
        const auto decision = DecidePendingWisdom(state);
        return ActionIntent::MakeScenarioAction(decision.absorb ? "tree.absorb" : "tree.close", decision.reason);
    }
    return UraScenarioModule::GetScreenIntent(state, observation);
}

std::optional<int> GrandMastersScenarioModule::RecommendEventOption(
    const CareerState& state,
    const std::string& eventName) const
{
    (void)state;
    const auto name = Text::ToLower(eventName);
    std::optional<Goddess> goddess;
    if (name == "those who ran before")
        goddess = GrandMasters::ChooseFinalGoddess(m_levels);
    else if (name == "a change of pace with the goddesses")
        goddess = GrandMasters::ChooseFragmentGoddess(m_levels);
    if (!goddess)
        return std::nullopt;
    return static_cast<int>(*goddess) + 1; // Both events list red, blue, yellow.
}

void GrandMastersScenarioModule::Register()
{
    ScenarioRegistry::Instance().RegisterFactory("grand_masters", [] {
        return std::make_shared<GrandMastersScenarioModule>();
    });
}

} // namespace UmaAssistant::CareerDomain
