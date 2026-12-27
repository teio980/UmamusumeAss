#include "AoharuScenarioModule.hpp"

#include "UmaAssistantCore/Common/Text.hpp"

#include <algorithm>
#include <memory>
#include <vector>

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

std::optional<int> KnownTurnIndex(const CareerState& state)
{
    if (state.turnIndexEvidence.IsReliable())
        return state.turnIndexEvidence.Value();
    return state.turnIndex > 0 ? std::optional<int>(state.turnIndex) : std::nullopt;
}

} // namespace

void AoharuScenarioModule::OnRunStart(CareerState& state, bool continueExistingCareer)
{
    UraScenarioModule::OnRunStart(state, continueExistingCareer);
    m_teamRank = Aoharu::TeamRank::Unknown;
    m_turnsToTeamRace.reset();
    m_roundsWon = 0;
    m_roundsLost = 0;
    m_lastRecordedRound = 0;
    m_teamRaceActions = 0;
}

void AoharuScenarioModule::OnObserve(CareerState& state, const CareerObservation& observation)
{
    UraScenarioModule::OnObserve(state, observation);

    if (const auto rank = Aoharu::ParseTeamRank(ScenarioText(observation, "team_rank"));
        rank != Aoharu::TeamRank::Unknown)
        m_teamRank = rank;

    const auto id = Text::ToLower(observation.screenId);
    if (observation.screenKind == CareerScreenKind::MainTurn || id == "career_main")
    {
        m_teamRaceActions = 0;
        // Prefer the countdown on screen; fall back to the fixed schedule.
        if (const auto turns = ScenarioValue(observation, "turns_to_team_race"))
            m_turnsToTeamRace = std::max(0, *turns);
        else if (const auto turn = KnownTurnIndex(state))
            m_turnsToTeamRace = Aoharu::TurnsUntilTeamRace(*turn);
    }
    else if (id == "aoharu_team_race_result")
    {
        RecordRoundResult(state, observation);
    }
}

void AoharuScenarioModule::RecordRoundResult(const CareerState& state, const CareerObservation& observation)
{
    const bool won = Flag(observation, "team_won");
    const bool lost = Flag(observation, "team_lost");
    if (won == lost)
        return;
    const auto turn = KnownTurnIndex(state);
    const auto round = turn ? Aoharu::NextTeamRaceRound(*turn) : std::nullopt;
    // Without the turn, count the next round in order.
    const int roundNumber = round ? round->round : m_lastRecordedRound + 1;
    if (roundNumber <= m_lastRecordedRound)
        return;
    m_lastRecordedRound = roundNumber;
    (won ? m_roundsWon : m_roundsLost) += 1;
}

std::optional<ActionIntent> AoharuScenarioModule::GetScreenIntent(
    const CareerState& state,
    const CareerObservation& observation) const
{
    (void)state;
    const auto id = Text::ToLower(observation.screenId);
    if (id.rfind("aoharu_", 0) != 0)
        return std::nullopt;

    if (++m_teamRaceActions > kMaxTeamRaceActionsPerVisit)
        return std::nullopt;

    if (id == "aoharu_team_name")
        return ActionIntent::MakeScenarioAction("team_name.confirm", "Keep the suggested team name.");

    if (id == "aoharu_team_race_day")
        return ActionIntent::MakeScenarioAction("team_race.open", "Start this turn's Unity Cup round.");
    if (id == "aoharu_opponent_select")
    {
        std::vector<Aoharu::OpponentTeam> teams;
        for (int slot = 1; slot <= Aoharu::kOpponentChoices; ++slot)
            teams.push_back({slot, ScenarioValue(observation, "opponent_" + std::to_string(slot) + "_favorable")});
        const auto decision = Aoharu::ChooseOpponent(teams);
        if (!decision.slot)
            return std::nullopt;
        return ActionIntent::MakeScenarioAction("team_race.opponent_" + std::to_string(*decision.slot), decision.reason);
    }
    if (id == "aoharu_team_race_confirm")
        return ActionIntent::MakeScenarioAction("team_race.start", "Race the chosen team.");
    if (id == "aoharu_team_race_playback")
        return ActionIntent::MakeScenarioAction("team_race.skip", "Skip the team race playback.");
    if (id == "aoharu_team_race_result")
        return ActionIntent::MakeScenarioAction("team_race.next", "Leave the team race results.");
    return std::nullopt;
}

void AoharuScenarioModule::Register()
{
    ScenarioRegistry::Instance().RegisterFactory("aoharu", [] {
        return std::make_shared<AoharuScenarioModule>();
    });
}

} // namespace UmaAssistant::CareerDomain
