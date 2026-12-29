#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace UmaAssistant::CareerDomain::GrandMasters
{

// Grandmasters: Legacies Immortal rules that need no screen reading. Values
// mirror resource/hachimi/grand_masters/scenario.json; see
// docs/scenarios/grand-masters.md.

// Order used by the game's own three-way choices (red, blue, yellow).
enum class Goddess
{
    Darley = 0,   // Darley Arabian, red
    Godolphin = 1, // Godolphin Barb, blue
    Byerley = 2    // Byerley Turk, yellow
};

inline constexpr std::array<Goddess, 3> kGoddesses{Goddess::Darley, Goddess::Godolphin, Goddess::Byerley};
inline constexpr int kFragmentsPerWisdom = 8;
inline constexpr int kMaxInsightLevel = 5;

// "darley", "godolphin", "byerley": the names used in scenario.flag.* regions.
[[nodiscard]] std::string_view GoddessName(Goddess goddess) noexcept;

struct YearEndRace
{
    int year{0};       // 1 = Junior.
    int turnIndex{0};  // The race is held after this turn's action.
    std::string_view raceId;
    // A goddess adds her own reward only from this Insight Level.
    int targetInsightLevel{0};
};

[[nodiscard]] const std::array<YearEndRace, 3>& YearEndRaceSchedule() noexcept;
// The race held after this turn or the first one later; empty after the SWBC.
[[nodiscard]] std::optional<YearEndRace> NextYearEndRace(int turnIndex) noexcept;
[[nodiscard]] std::optional<int> TurnsUntilYearEndRace(int turnIndex) noexcept;

// Insight Level per goddess, indexed by Goddess. Empty when not known, as in a
// resumed career whose Insight Tree was not seen yet.
struct InsightLevels
{
    std::array<std::optional<int>, 3> values{};

    [[nodiscard]] std::optional<int> Of(Goddess goddess) const noexcept
    {
        return values[static_cast<std::size_t>(goddess)];
    }
    void Set(Goddess goddess, int level) noexcept;
    // One Divine Wisdom absorbed. An unknown level stays unknown.
    void Raise(Goddess goddess) noexcept;
    [[nodiscard]] bool AllKnown() const noexcept;
};

struct WisdomPrediction
{
    std::optional<Goddess> goddess; // Empty when it is a coin flip.
    std::string reason;
};

// Colour of the Divine Wisdom eight fragments make, in the order obtained.
// The two merged crystals take the colours of fragments 1 and 5. When these
// differ, the one with more of the eight fragments wins; the third colour never
// counts, and a tie is a coin flip. Empty unless there are eight fragments.
[[nodiscard]] std::optional<WisdomPrediction> PredictWisdom(const std::vector<Goddess>& fragments);

struct AbsorbContext
{
    std::optional<Goddess> goddess;
    std::optional<int> energy;
    std::optional<int> turnsToYearEndRace;
    // Career Main offers a way back to the tree. Without it a closed tree is
    // lost, and no fragments are gained until the wisdom is absorbed.
    bool canReopenTree{false};
    int turnsHeld{0};
};

struct AbsorbDecision
{
    bool absorb{true};
    std::string reason;
};

// Absorbing works for one turn, and while a wisdom waits no fragments are
// gained, so the default is to absorb at once. Only Darley's (+50 Energy, best
// Mood, +35% race bonus) is worth a short wait: for a year-end race, or until
// the Energy is not wasted.
[[nodiscard]] AbsorbDecision DecideAbsorb(const AbsorbContext& context);

// "Those Who Ran Before", the turn before the Grandmasters: the reward grows
// with the chosen goddess's Insight Level. Empty while any level is unknown.
[[nodiscard]] std::optional<Goddess> ChooseFinalGoddess(const InsightLevels& levels) noexcept;

// "A Change of Pace with the Goddesses": a fragment of the chosen colour. Takes
// the goddess with the lowest level, since year-end rewards and the ending hint
// need all three. Empty while any level is unknown.
[[nodiscard]] std::optional<Goddess> ChooseFragmentGoddess(const InsightLevels& levels) noexcept;

// Fragments one training facility gives.
struct FragmentSignals
{
    std::optional<Goddess> goddess;
    int count{0};
};

// Extra score the training scorer adds for fragments. The weights are this
// project's own, not game values.
[[nodiscard]] double FragmentBonus(
    const FragmentSignals& signals,
    const InsightLevels& levels,
    std::optional<int> turnIndex) noexcept;

} // namespace UmaAssistant::CareerDomain::GrandMasters
