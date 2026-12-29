#include "AoharuScenarioModule.hpp"

#include "UmaAssistantCore/Common/Text.hpp"

#include <algorithm>
#include <memory>
#include <utility>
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
    ResetOpponents();
}

void AoharuScenarioModule::ResetOpponents() noexcept
{
    m_opponents = {};
    m_selectedOpponent = 0;
    m_confirmFavorable.reset();
    m_teamRaceDaySeen = false;
    m_opponentSelectSeen = false;
    m_tappedOpponent = 0;
    m_opponentTaps = 0;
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
        ResetOpponents();
        // Prefer the countdown on screen; fall back to the fixed schedule.
        if (const auto turns = ScenarioValue(observation, "turns_to_team_race"))
            m_turnsToTeamRace = std::max(0, *turns);
        else if (const auto turn = KnownTurnIndex(state))
            m_turnsToTeamRace = Aoharu::TurnsUntilTeamRace(*turn);
    }
    else if (id == "aoharu_team_race_day")
    {
        m_teamRaceDaySeen = true;
    }
    else if (id == "aoharu_opponent_select")
    {
        ObserveOpponentSelect(observation);
    }
    else if (id == "aoharu_team_race_confirm")
    {
        ObserveConfirm(observation);
    }
    else if (id == "aoharu_team_race_finished")
    {
        RecordRoundResult(state, observation);
    }
}

void AoharuScenarioModule::RecordRoundResult(const CareerState& state, const CareerObservation& observation)
{
    int racesWon = 0;
    for (int race = 1; race <= Aoharu::kRacesPerRound; ++race)
    {
        const auto key = "race_" + std::to_string(race) + "_won";
        if (!observation.scenarioFlags.contains(key))
            return;
        racesWon += Flag(observation, key) ? 1 : 0;
    }
    const bool won = racesWon >= Aoharu::kWinsToTakeRound;
    const auto turn = KnownTurnIndex(state);
    const auto round = turn ? Aoharu::NextTeamRaceRound(*turn) : std::nullopt;
    // Without the turn, count the next round in order.
    const int roundNumber = round ? round->round : m_lastRecordedRound + 1;
    if (roundNumber <= m_lastRecordedRound)
        return;
    m_lastRecordedRound = roundNumber;
    (won ? m_roundsWon : m_roundsLost) += 1;
}

void AoharuScenarioModule::ObserveOpponentSelect(const CareerObservation& observation)
{
    m_opponentSelectSeen = true;
    m_confirmFavorable.reset();
    int highlighted = 0;
    for (int slot = 1; slot <= Aoharu::kOpponentChoices; ++slot)
        if (Flag(observation, "opponent_" + std::to_string(slot) + "_selected"))
            highlighted = slot;
    // A tapped card counts as selected when no highlight can be read.
    m_selectedOpponent = highlighted != 0 ? highlighted : m_tappedOpponent;
    if (m_tappedOpponent != 0 && m_selectedOpponent != m_tappedOpponent && m_opponentTaps >= kMaxOpponentTaps)
    {
        m_opponents[static_cast<std::size_t>(m_tappedOpponent - 1)].checked = true;
        m_tappedOpponent = 0;
        m_opponentTaps = 0;
    }
}

void AoharuScenarioModule::ObserveConfirm(const CareerObservation& observation)
{
    // A double circle is a likely win: brown outer ring and brown inner ring. A
    // single circle has no inner ring, and a cross has no outer ring.
    m_confirmFavorable.reset();
    for (const auto* discipline : {"sprint", "mile", "medium", "long", "dirt"})
    {
        const auto ring = std::string("mark_") + discipline + "_ring";
        if (!observation.scenarioFlags.contains(ring))
            continue;
        const bool likely = Flag(observation, ring) && Flag(observation, std::string("mark_") + discipline + "_inner");
        m_confirmFavorable = m_confirmFavorable.value_or(0) + (likely ? 1 : 0);
    }
    if (m_selectedOpponent != 0)
        m_opponents[static_cast<std::size_t>(m_selectedOpponent - 1)] = {true, m_confirmFavorable};
}

Aoharu::OpponentDecision AoharuScenarioModule::ChooseCheckedOpponent() const
{
    std::vector<Aoharu::OpponentTeam> teams;
    for (int slot = 1; slot <= Aoharu::kOpponentChoices; ++slot)
        teams.push_back({slot, m_opponents[static_cast<std::size_t>(slot - 1)].favorable});
    return Aoharu::ChooseOpponent(teams);
}

std::optional<ActionIntent> AoharuScenarioModule::OpponentSelectIntent() const
{
    // Check from the strongest team down. A team that looks like a round win is
    // raced from its confirmation, so reaching a later card means none did yet.
    int target = 0;
    std::string reason;
    for (int slot = 1; slot <= Aoharu::kOpponentChoices && target == 0; ++slot)
        if (!m_opponents[static_cast<std::size_t>(slot - 1)].checked)
        {
            target = slot;
            reason = "Check the win marks of opponent " + std::to_string(slot) + ".";
        }
    if (target == 0)
    {
        const auto decision = ChooseCheckedOpponent();
        if (!decision.slot)
            return std::nullopt;
        target = *decision.slot;
        reason = decision.reason;
    }
    if (m_selectedOpponent == target)
    {
        m_tappedOpponent = 0;
        m_opponentTaps = 0;
        return ActionIntent::MakeScenarioAction("team_race.select", reason);
    }
    m_opponentTaps = m_tappedOpponent == target ? m_opponentTaps + 1 : 1;
    m_tappedOpponent = target;
    return ActionIntent::MakeScenarioAction("team_race.opponent_" + std::to_string(target), reason);
}

ActionIntent AoharuScenarioModule::ConfirmIntent() const
{
    const auto start = [](std::string reason) {
        return ActionIntent::MakeScenarioAction("team_race.start", std::move(reason));
    };
    if (m_confirmFavorable && *m_confirmFavorable >= Aoharu::kWinsToTakeRound)
        return start("Race this team: " + std::to_string(*m_confirmFavorable) + " likely wins.");
    // The round offered no choice of opponent.
    if (m_teamRaceDaySeen && !m_opponentSelectSeen)
        return start("Race the only opponent.");
    const bool allChecked = std::all_of(m_opponents.begin(), m_opponents.end(),
        [](const OpponentCheck& opponent) { return opponent.checked; });
    if (allChecked && m_selectedOpponent != 0)
        if (const auto decision = ChooseCheckedOpponent(); decision.slot == m_selectedOpponent)
            return start(decision.reason);
    return ActionIntent::MakeScenarioAction("team_race.cancel", "Compare the other opponents first.");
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
        return OpponentSelectIntent();
    if (id == "aoharu_team_race_confirm")
        return ConfirmIntent();
    if (id == "aoharu_team_race_lineup")
        return ActionIntent::MakeScenarioAction("team_race.results", "Show all race results without the main race.");
    if (id == "aoharu_team_race_finished" || id == "aoharu_team_race_result" || id == "aoharu_team_race_schedule")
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
