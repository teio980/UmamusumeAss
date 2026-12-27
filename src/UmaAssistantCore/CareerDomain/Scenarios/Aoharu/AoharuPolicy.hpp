#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace UmaAssistant::CareerDomain::Aoharu
{

// Unity Cup (JP: Aoharu Hai) rules that need no screen reading. Values mirror
// resource/hachimi/aoharu/scenario.json; see docs/scenarios/unity-cup.md.

// A Unity Cup round is five races; the team takes the round with three wins.
inline constexpr int kRacesPerRound = 5;
inline constexpr int kWinsToTakeRound = 3;
// Each round offers three opponent teams, strongest at the top.
inline constexpr int kOpponentChoices = 3;

struct TeamRaceRound
{
    int round{0};          // 1-based; round 5 is the Finals against Team Zenith.
    int turnIndex{0};      // Turn the round is held on (Junior Early January = 1).
    std::string_view roundId;
    bool final{false};
};

[[nodiscard]] const std::array<TeamRaceRound, 5>& TeamRaceSchedule() noexcept;
// The round held on this turn or the first one after it; empty once the Finals are past.
[[nodiscard]] std::optional<TeamRaceRound> NextTeamRaceRound(int turnIndex) noexcept;
[[nodiscard]] std::optional<int> TurnsUntilTeamRace(int turnIndex) noexcept;
[[nodiscard]] bool IsTeamRaceTurn(int turnIndex) noexcept;

enum class TeamRank
{
    Unknown,
    G,
    F,
    E,
    D,
    C,
    B,
    A,
    S,
    SPlus
};

// Reads "S+", "Team Rank: A", "rank b" and similar OCR text.
[[nodiscard]] TeamRank ParseTeamRank(std::string_view text);
[[nodiscard]] std::string_view TeamRankName(TeamRank rank) noexcept;
// Training facility level is set by the team's rank for that stat, not by use.
[[nodiscard]] int FacilityLevelForRank(TeamRank rank) noexcept;

// One opponent card on the team race selection screen. `favorable` is how many
// of the five disciplines Tazuna marks as likely wins; empty when unread.
struct OpponentTeam
{
    int slot{0}; // 1-based, top (strongest) first.
    std::optional<int> favorable;
};

struct OpponentDecision
{
    std::optional<int> slot;
    std::string reason;
};

// Takes the strongest team that still looks like a round win (three or more
// favorable disciplines). When none does, takes the team with the most
// favorable marks, preferring the weaker one on ties. With nothing read, takes
// the bottom (weakest) card.
[[nodiscard]] OpponentDecision ChooseOpponent(const std::vector<OpponentTeam>& teams);

// Unity Training signals on one training facility preview.
struct UnityTrainingSignals
{
    int unityMembers{0};        // Team members with the Unity Training icon.
    int spiritBurstsReady{0};   // Members whose next Unity Training bursts (white flame).
    int extremeBurstsReady{0};  // Members whose Extreme Spirit Burst is available.
};

// Extra score the training scorer adds for Unity Training. These weights are
// this project's own, not game values: a burst counts toward the Zenith hint
// tiers and Team Rank, so it is worth more early in the career.
[[nodiscard]] double UnityTrainingBonus(const UnityTrainingSignals& signals, std::optional<int> turnIndex) noexcept;

} // namespace UmaAssistant::CareerDomain::Aoharu
