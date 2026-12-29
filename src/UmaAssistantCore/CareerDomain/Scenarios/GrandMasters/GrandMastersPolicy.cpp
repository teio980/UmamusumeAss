#include "GrandMastersPolicy.hpp"

#include <algorithm>

namespace UmaAssistant::CareerDomain::GrandMasters
{
namespace
{

constexpr std::array<YearEndRace, 3> kSchedule{{
    {1, 24, "gm_growth_race", 1},
    {2, 48, "gm_wbc", 2},
    {3, 72, "gm_swbc", 3},
}};

// Every waiting turn costs at least one fragment, an eighth of a wisdom.
constexpr int kMaxTurnsHeld = 2;
// Darley's wisdom gives 50 Energy; above this some of it is lost.
constexpr int kEnergyForFullRecovery = 50;

} // namespace

std::string_view GoddessName(Goddess goddess) noexcept
{
    switch (goddess)
    {
    case Goddess::Darley: return "darley";
    case Goddess::Godolphin: return "godolphin";
    case Goddess::Byerley: return "byerley";
    }
    return "";
}

const std::array<YearEndRace, 3>& YearEndRaceSchedule() noexcept
{
    return kSchedule;
}

std::optional<YearEndRace> NextYearEndRace(int turnIndex) noexcept
{
    for (const auto& race : kSchedule)
        if (race.turnIndex >= turnIndex)
            return race;
    return std::nullopt;
}

std::optional<int> TurnsUntilYearEndRace(int turnIndex) noexcept
{
    const auto next = NextYearEndRace(turnIndex);
    if (!next)
        return std::nullopt;
    return next->turnIndex - turnIndex;
}

void InsightLevels::Set(Goddess goddess, int level) noexcept
{
    values[static_cast<std::size_t>(goddess)] = std::clamp(level, 0, kMaxInsightLevel);
}

void InsightLevels::Raise(Goddess goddess) noexcept
{
    if (const auto level = Of(goddess))
        Set(goddess, *level + 1);
}

bool InsightLevels::AllKnown() const noexcept
{
    return std::all_of(values.begin(), values.end(), [](const auto& level) { return level.has_value(); });
}

std::optional<WisdomPrediction> PredictWisdom(const std::vector<Goddess>& fragments)
{
    if (fragments.size() != static_cast<std::size_t>(kFragmentsPerWisdom))
        return std::nullopt;
    const auto left = fragments[0];
    const auto right = fragments[4];
    if (left == right)
        return WisdomPrediction{left, "Both merged crystals share this colour."};
    const auto leftCount = std::count(fragments.begin(), fragments.end(), left);
    const auto rightCount = std::count(fragments.begin(), fragments.end(), right);
    if (leftCount == rightCount)
        return WisdomPrediction{std::nullopt, "The merged crystals' colours are tied; it is a coin flip."};
    return WisdomPrediction{leftCount > rightCount ? left : right,
        "This merged crystal's colour has more fragments than the other's."};
}

AbsorbDecision DecideAbsorb(const AbsorbContext& context)
{
    if (!context.canReopenTree)
        return {true, "Absorb now; a closed Insight Tree cannot be reopened yet."};
    if (context.goddess != Goddess::Darley)
        return {true, "Absorb now so new fragments can be gathered."};
    if (context.turnsHeld >= kMaxTurnsHeld)
        return {true, "Absorb Darley Arabian's wisdom; waiting longer costs too many fragments."};
    if (context.turnsToYearEndRace && *context.turnsToYearEndRace == 0)
        return {true, "Absorb Darley Arabian's wisdom for the year-end race bonus."};
    if (context.turnsToYearEndRace && *context.turnsToYearEndRace <= kMaxTurnsHeld - context.turnsHeld)
        return {false, "Keep Darley Arabian's wisdom for the year-end race."};
    if (context.energy && *context.energy > kEnergyForFullRecovery)
        return {false, "Keep Darley Arabian's wisdom until its Energy is not wasted."};
    return {true, "Absorb Darley Arabian's wisdom for its Energy and Mood."};
}

std::optional<Goddess> ChooseFinalGoddess(const InsightLevels& levels) noexcept
{
    if (!levels.AllKnown())
        return std::nullopt;
    return *std::max_element(kGoddesses.begin(), kGoddesses.end(),
        [&](Goddess a, Goddess b) { return *levels.Of(a) < *levels.Of(b); });
}

std::optional<Goddess> ChooseFragmentGoddess(const InsightLevels& levels) noexcept
{
    if (!levels.AllKnown())
        return std::nullopt;
    // Ties follow the event database's scores for the rest of each option.
    constexpr std::array<Goddess, 3> preference{Goddess::Godolphin, Goddess::Byerley, Goddess::Darley};
    return *std::min_element(preference.begin(), preference.end(),
        [&](Goddess a, Goddess b) { return *levels.Of(a) < *levels.Of(b); });
}

double FragmentBonus(
    const FragmentSignals& signals,
    const InsightLevels& levels,
    std::optional<int> turnIndex) noexcept
{
    if (signals.count <= 0)
        return 0.0;
    double each = 2.0;
    if (signals.goddess)
        if (const auto level = levels.Of(*signals.goddess))
        {
            if (*level >= kMaxInsightLevel)
                each = 1.0; // Only its one-turn effect and the crystals are left.
            else if (const auto race = turnIndex ? NextYearEndRace(*turnIndex) : std::nullopt;
                race && *level < race->targetInsightLevel)
                each = 3.0;
        }
    return each * std::min(signals.count, 2);
}

} // namespace UmaAssistant::CareerDomain::GrandMasters
