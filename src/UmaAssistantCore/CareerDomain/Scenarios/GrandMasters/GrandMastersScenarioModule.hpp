#pragma once

#include "UmaAssistantCore/CareerDomain/Scenarios/Ura/UraScenarioModule.hpp"
#include "GrandMastersPolicy.hpp"

#include <array>
#include <optional>
#include <string>

namespace UmaAssistant::CareerDomain
{

// Grandmasters: character goals, turns and the single final race run on the URA
// base module with this package's data. This module adds only:
// 1. The year-end races (Growth Race, WBC, SWBC): mandatory, so never deferred
//    as a third consecutive race, and outside the goal chain.
// 2. Insight Levels, and when to absorb a Divine Wisdom.
// 3. The goddess to pick in the scenario's three-way events.
// Popups with a single action keep running from their resource definition.
class GrandMastersScenarioModule : public UraScenarioModule
{
public:
    [[nodiscard]] std::string GetScenarioId() const override { return "grand_masters"; }
    [[nodiscard]] std::string GetDisplayName() const override { return "Grand Masters"; }

    void OnRunStart(CareerState& state, bool continueExistingCareer = false) override;
    void OnObserve(CareerState& state, const CareerObservation& observation) override;
    void OnTurnActionSubmitted(
        CareerState& state,
        const ActionIntent& intent,
        const CareerObservation& source) override;
    [[nodiscard]] bool MustRaceNow() const override;
    [[nodiscard]] std::optional<ActionIntent> GetScreenIntent(
        const CareerState& state,
        const CareerObservation& observation) const override;
    [[nodiscard]] std::optional<int> RecommendEventOption(
        const CareerState& state,
        const std::string& eventName) const override;

    [[nodiscard]] const GrandMasters::InsightLevels& Levels() const noexcept { return m_levels; }
    [[nodiscard]] std::optional<GrandMasters::Goddess> PendingWisdom() const noexcept { return m_pendingWisdom; }
    [[nodiscard]] std::optional<int> TurnsToYearEndRace() const noexcept { return m_turnsToYearEndRace; }
    // Whether each year-end race was won; empty while it has no result.
    [[nodiscard]] const std::array<std::optional<bool>, 3>& YearEndResults() const noexcept { return m_yearEndResults; }

    static void Register();

private:
    void ReadInsightTree(const CareerObservation& observation);
    void RecordYearEndResult(const CareerObservation& observation);
    [[nodiscard]] GrandMasters::AbsorbDecision DecidePendingWisdom(const CareerState& state) const;

    GrandMasters::InsightLevels m_levels;
    // The finished wisdom waiting on the Insight Tree, and the turn it was first seen on.
    std::optional<GrandMasters::Goddess> m_pendingWisdom;
    std::optional<int> m_pendingWisdomTurn;
    // Career Main reports whether a wisdom is waiting, so a closed tree can be reopened.
    bool m_canReopenTree{false};
    // Career Main was read since the last turn action: Energy and turn are current.
    bool m_mainIsCurrent{false};
    std::optional<int> m_turnsToYearEndRace;
    bool m_yearEndRaceInProgress{false};
    std::array<std::optional<bool>, 3> m_yearEndResults{};
};

} // namespace UmaAssistant::CareerDomain
