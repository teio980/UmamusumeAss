#pragma once

#include "UmaAssistantCore/CareerDomain/Scenarios/Ura/UraScenarioModule.hpp"
#include "AoharuPolicy.hpp"

#include <array>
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
// The team race screens are in resource/hachimi/aoharu/screens/team_race. The
// team name screen id is reserved and has no recognition yet; see
// docs/scenarios/unity-cup.md for the capture list.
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
    // One opponent card. Its win marks show only in the confirmation dialog.
    struct OpponentCheck
    {
        bool checked{false};
        std::optional<int> favorable;
    };

    void RecordRoundResult(const CareerState& state, const CareerObservation& observation);
    void ObserveOpponentSelect(const CareerObservation& observation);
    void ObserveConfirm(const CareerObservation& observation);
    void ResetOpponents() noexcept;
    [[nodiscard]] Aoharu::OpponentDecision ChooseCheckedOpponent() const;
    [[nodiscard]] std::optional<ActionIntent> OpponentSelectIntent() const;
    [[nodiscard]] ActionIntent ConfirmIntent() const;

    // Hard limit on decisions per team race visit, so a misread screen cannot
    // loop. Checking all three opponents and racing takes about 16.
    static constexpr int kMaxTeamRaceActionsPerVisit = 30;
    // Taps on a card that never becomes selected before it counts as absent.
    static constexpr int kMaxOpponentTaps = 2;

    Aoharu::TeamRank m_teamRank{Aoharu::TeamRank::Unknown};
    std::optional<int> m_turnsToTeamRace;
    int m_roundsWon{0};
    int m_roundsLost{0};
    // The round whose result is already counted, so the result page seen on
    // several frames counts once.
    int m_lastRecordedRound{0};
    std::array<OpponentCheck, Aoharu::kOpponentChoices> m_opponents{};
    int m_selectedOpponent{0};              // 1-based; 0 while unknown.
    std::optional<int> m_confirmFavorable;  // Marks in the open confirmation dialog.
    bool m_teamRaceDaySeen{false};
    bool m_opponentSelectSeen{false};
    mutable int m_tappedOpponent{0};
    mutable int m_opponentTaps{0};
    // GetScreenIntent is const; count decisions until the team race is over.
    mutable int m_teamRaceActions{0};
};

} // namespace UmaAssistant::CareerDomain
