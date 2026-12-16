#pragma once

#include "UmaAssistantCore/CareerDomain/Scenarios/Ura/UraScenarioModule.hpp"
#include "GrandConcertLessonPolicy.hpp"

#include <string>
#include <vector>

namespace UmaAssistant::CareerDomain
{

// Grand Concert: URA's objectives and turns, plus Lessons. It opens the Lessons
// shop at most once a turn (and on a Concert day before the concert), and only
// when Career Main shows the red "!" badge (something is learnable) and no
// "N more" tag (a scheduled song is still short of points). In the shop it
// learns or schedules cards chosen by GrandConcert::DecideLesson.
class GrandConcertScenarioModule : public UraScenarioModule
{
public:
    [[nodiscard]] std::string GetScenarioId() const override { return "grand_concert"; }
    [[nodiscard]] std::string GetDisplayName() const override { return "Grand Concert"; }

    void OnRunStart(CareerState& state, bool continueExistingCareer = false) override;
    void OnObserve(CareerState& state, const CareerObservation& observation) override;
    void OnTurnActionSubmitted(
        CareerState& state,
        const ActionIntent& intent,
        const CareerObservation& source) override;
    [[nodiscard]] std::optional<ActionIntent> GetScreenIntent(
        const CareerState& state,
        const CareerObservation& observation) const override;

    [[nodiscard]] int SongsThisWindow() const noexcept { return m_songsThisWindow; }

    static void Register();

private:
    void ResetVisit();

    // At most this many shop decisions per visit, so a misread shop cannot loop.
    static constexpr int kMaxShopActionsPerVisit = 8;
    // Spending everything before a concert takes more rounds (each learn deals new cards).
    static constexpr int kMaxShopActionsBeforeConcert = 40;

    bool m_visited{false};
    // A Concert day (or the Complete Career page) was seen and the points have
    // no later use: spend all of them.
    bool m_beforeConcert{false};
    int m_songsThisWindow{0};
    // GetScreenIntent is const; these remember what the shop decided until the
    // confirmation dialog it opens is observed.
    mutable int m_shopActions{0};
    mutable std::string m_chosenTitle;
    mutable bool m_chosenSong{false};
    mutable bool m_chosenSchedule{false};
    mutable std::vector<std::string> m_blockedTitles;
};

} // namespace UmaAssistant::CareerDomain
