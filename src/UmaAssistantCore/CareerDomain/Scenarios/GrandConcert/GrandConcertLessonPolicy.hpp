#pragma once

#include "UmaAssistantCore/CareerDomain/CareerObservation.hpp"

#include <array>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace UmaAssistant::CareerDomain::GrandConcert
{

// Performance Point order on every Grand Concert screen: Dance, Passion, Vocal, Visual, Composure.
using PerformancePoints = std::array<int, 5>;

struct LessonCard
{
    int slot{0}; // 1..3, top to bottom
    std::string title;
    bool song{false};
    std::string effect;
    std::optional<PerformancePoints> cost;
    // The game's yellow "Learnable!" label: the card is affordable now.
    // Preferred over comparing cost with points, whose lone zeros OCR drops.
    std::optional<bool> learnable;
    // Already scheduled (pink "Scheduled" tag on the cover).
    bool scheduled{false};
};

struct LessonShop
{
    std::optional<PerformancePoints> points;
    std::vector<LessonCard> cards;
};

struct LessonContext
{
    std::optional<int> energy;
    // Songs learned since the last concert; three fill the Hype gauge (Great Success).
    int songsThisWindow{0};
    // Titles that turned out unaffordable this visit (a Schedule dialog opened).
    std::vector<std::string> blockedTitles;
    // Right before a concert: points are not worth saving any more, so learn
    // every affordable card (songs first) and never schedule.
    bool spendAll{false};
};

struct LessonDecision
{
    // 1..3 to open that card; empty to leave the shop.
    std::optional<int> slot;
    // Schedule the card instead of learning it: the wanted song is not affordable yet.
    // Career Main then shows "N more" on the short points until it is, so the shop
    // needs no visit in between.
    bool schedule{false};
    std::string reason;
};

// Song value from the Global community guides (uma.guide, GameTora, 2026-07):
// "High" songs give Skill Point gain or Speciality Priority with a strong mastery bonus,
// "Great" give stats or Friendship Bonus, "Low" are the weak Stamina/Guts training ones.
enum class SongTier
{
    Unknown,
    Low,
    Good,
    Great,
    High
};

[[nodiscard]] SongTier ClassifySong(const std::string& title);
[[nodiscard]] int ScoreSong(const std::string& title);
[[nodiscard]] int ScoreTechnique(const std::string& effect, std::optional<int> energy);

// Every integer in reading order, e.g. "Da 142 Pa 4 ..." -> {142, 4, ...}.
[[nodiscard]] std::vector<int> ExtractNumbers(const std::string& text);
// Five Performance Point numbers, or empty when the text does not hold exactly five.
[[nodiscard]] std::optional<PerformancePoints> ParsePoints(const std::string& text);
[[nodiscard]] bool CanAfford(const PerformancePoints& points, const PerformancePoints& cost);
[[nodiscard]] std::string NormalizeTitle(const std::string& title);

// Builds the shop from the Lessons screen: the "scenario.text.lesson_card_*" texts,
// the "lesson_card_N_learnable" and "lesson_card_N_scheduled" flags and the
// "lesson_point_1..5" values.
[[nodiscard]] LessonShop ReadLessonShop(const CareerObservation& observation);

// Picks the lesson to learn:
// 1. A wanted song (any song until three this concert, then Good+, then High only after four):
//    learn the best affordable one; if the best is not affordable, schedule it (once) and
//    learn nothing, saving points, because learning any card discards the other two.
// 2. Otherwise the best affordable technique. Techniques unlock the next song and each
//    gives 5 Skill Points at the concert; Energy techniques are preferred when tired.
// 3. Otherwise leave (song saving keeps weak songs for after the concert).
[[nodiscard]] LessonDecision DecideLesson(const LessonShop& shop, const LessonContext& context);

} // namespace UmaAssistant::CareerDomain::GrandConcert
