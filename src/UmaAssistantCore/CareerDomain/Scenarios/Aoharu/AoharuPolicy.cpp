#include "AoharuPolicy.hpp"

#include "UmaAssistantCore/Common/Text.hpp"

#include <algorithm>
#include <cctype>

namespace UmaAssistant::CareerDomain::Aoharu
{
namespace
{

constexpr std::array<TeamRaceRound, 5> kSchedule{{
    {1, 24, "unity_cup_preseason_1", false},
    {2, 36, "unity_cup_preseason_2", false},
    {3, 48, "unity_cup_preseason_3", false},
    {4, 60, "unity_cup_preseason_4", false},
    {5, 72, "unity_cup_finals", true},
}};

// The last turn before the URA Finale; Spirit Bursts after it no longer feed
// Team Rank or the Zenith hint.
constexpr int kLastUnityTurn = 72;

} // namespace

const std::array<TeamRaceRound, 5>& TeamRaceSchedule() noexcept
{
    return kSchedule;
}

std::optional<TeamRaceRound> NextTeamRaceRound(int turnIndex) noexcept
{
    for (const auto& round : kSchedule)
        if (round.turnIndex >= turnIndex)
            return round;
    return std::nullopt;
}

std::optional<int> TurnsUntilTeamRace(int turnIndex) noexcept
{
    const auto next = NextTeamRaceRound(turnIndex);
    if (!next)
        return std::nullopt;
    return next->turnIndex - turnIndex;
}

bool IsTeamRaceTurn(int turnIndex) noexcept
{
    return std::any_of(kSchedule.begin(), kSchedule.end(),
        [turnIndex](const TeamRaceRound& round) { return round.turnIndex == turnIndex; });
}

TeamRank ParseTeamRank(std::string_view text)
{
    auto value = Text::ToLower(Text::Trim(text));
    for (const std::string_view prefix : {"team rank", "rank"})
        if (value.rfind(prefix, 0) == 0)
        {
            value = Text::Trim(std::string_view(value).substr(prefix.size()));
            break;
        }
    if (!value.empty() && value.front() == ':')
        value = Text::Trim(std::string_view(value).substr(1));
    // OCR sometimes keeps a space between the letter and the plus sign.
    value.erase(std::remove_if(value.begin(), value.end(), [](unsigned char c) { return std::isspace(c) != 0; }), value.end());

    if (value == "s+") return TeamRank::SPlus;
    if (value.size() != 1) return TeamRank::Unknown;
    switch (value.front())
    {
    case 'g': return TeamRank::G;
    case 'f': return TeamRank::F;
    case 'e': return TeamRank::E;
    case 'd': return TeamRank::D;
    case 'c': return TeamRank::C;
    case 'b': return TeamRank::B;
    case 'a': return TeamRank::A;
    case 's': return TeamRank::S;
    default: return TeamRank::Unknown;
    }
}

std::string_view TeamRankName(TeamRank rank) noexcept
{
    switch (rank)
    {
    case TeamRank::G: return "G";
    case TeamRank::F: return "F";
    case TeamRank::E: return "E";
    case TeamRank::D: return "D";
    case TeamRank::C: return "C";
    case TeamRank::B: return "B";
    case TeamRank::A: return "A";
    case TeamRank::S: return "S";
    case TeamRank::SPlus: return "S+";
    case TeamRank::Unknown: break;
    }
    return "";
}

int FacilityLevelForRank(TeamRank rank) noexcept
{
    switch (rank)
    {
    case TeamRank::G:
    case TeamRank::F: return 1;
    case TeamRank::E:
    case TeamRank::D: return 2;
    case TeamRank::C:
    case TeamRank::B: return 3;
    case TeamRank::A: return 4;
    case TeamRank::S:
    case TeamRank::SPlus: return 5;
    case TeamRank::Unknown: break;
    }
    return 1;
}

OpponentDecision ChooseOpponent(const std::vector<OpponentTeam>& teams)
{
    if (teams.empty())
        return {std::nullopt, "No opponent team is visible."};

    auto ordered = teams;
    std::sort(ordered.begin(), ordered.end(), [](const OpponentTeam& a, const OpponentTeam& b) { return a.slot < b.slot; });

    for (const auto& team : ordered)
        if (team.favorable && *team.favorable >= kWinsToTakeRound)
            return {team.slot, "Strongest team with " + std::to_string(*team.favorable) + " favorable disciplines."};

    const OpponentTeam* best = nullptr;
    for (const auto& team : ordered)
        if (team.favorable && (!best || *team.favorable >= *best->favorable))
            best = &team;
    if (best)
        return {best->slot, "No team looks like a round win; taking the one with the most favorable disciplines."};

    return {ordered.back().slot, "Win chances are unread; taking the weakest team."};
}

double UnityTrainingBonus(const UnityTrainingSignals& signals, std::optional<int> turnIndex) noexcept
{
    const bool unityPhase = !turnIndex || *turnIndex <= kLastUnityTurn;
    if (!unityPhase)
        return 0.0;
    // Earlier bursts have more rounds left to pay off.
    const double early = turnIndex && *turnIndex <= 48 ? 1.25 : 1.0;
    const double members = 2.0 * std::max(0, signals.unityMembers);
    const double bursts = 8.0 * std::max(0, signals.spiritBurstsReady);
    const double extreme = 12.0 * std::max(0, signals.extremeBurstsReady);
    return (members + bursts + extreme) * early;
}

} // namespace UmaAssistant::CareerDomain::Aoharu
