#pragma once

#include "UmaAssistantCore/CareerDomain/Scenarios/Ura/UraScenarioModule.hpp"
#include "AoharuPolicy.hpp"

#include <optional>
#include <string>

namespace UmaAssistant::CareerDomain
{

// Unity Cup (JP: Aoharu Hai). Character goals and the URA Finale stay exactly
// as in URA, so the base module runs them. This module adds only:
// 1. The five Unity Cup team race rounds (Junior/Classic/Senior Late June and
//    Late December from Junior Late December), and picking the opponent team.
// 2. Team Rank tracking (it sets training facility levels).
// 3. The team name choice in Junior Late September.
// Screens it answers are reserved ids (aoharu_*) that have no recognition yet;
// see docs/scenarios/unity-cup.md for the capture list.
class AoharuScenarioModule : public UraScenarioModule
{
public:
    [[nodiscard]] std::string GetScenarioId() const override { return "aoharu"; }
    [[nodiscard]] std::string GetDisplayName() const override { return "Unity Cup"; }

    void OnRunStart(CareerState& state, bool continueExistingCareer = false) override;
    void OnObserve(CareerState& state, const CareerObservation& observation) override;
    [[nodiscard]] std::optional<ActionIntent> GetScreenIntent(
        const CareerState& state,
        const CareerObservation& observation) const override;

    [[nodiscard]] Aoharu::TeamRank CurrentTeamRank() const noexcept { return m_teamRank; }
    [[nodiscard]] std::optional<int> TurnsToTeamRace() const noexcept { return m_turnsToTeamRace; }
    [[nodiscard]] int RoundsWon() const noexcept { return m_roundsWon; }
    [[nodiscard]] int RoundsLost() const noexcept { return m_roundsLost; }

    static void Register();

private:
    void RecordRoundResult(const CareerState& state, const CareerObservation& observation);

    // Hard limit on decisions per team race visit, so a misread screen cannot loop.
    static constexpr int kMaxTeamRaceActionsPerVisit = 12;

    Aoharu::TeamRank m_teamRank{Aoharu::TeamRank::Unknown};
    std::optional<int> m_turnsToTeamRace;
    int m_roundsWon{0};
    int m_roundsLost{0};
    // The round whose result is already counted, so the result page seen on
    // several frames counts once.
    int m_lastRecordedRound{0};
    // GetScreenIntent is const; count decisions until the team race is over.
    mutable int m_teamRaceActions{0};
};

} // namespace UmaAssistant::CareerDomain
