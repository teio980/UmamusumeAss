#include "GrandConcertLessonPolicy.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

namespace UmaAssistant::CareerDomain::GrandConcert
{
namespace
{

struct SongEntry
{
    const char* title;
    SongTier tier;
};

// Global English titles. Matching ignores case, spaces and punctuation.
constexpr SongEntry kSongs[] = {
    {"Believe in Miracles!", SongTier::High},
    {"Run for Our Dream!", SongTier::High},
    {"Our Blue Bird Days", SongTier::High},
    {"Grow Up and Shine!", SongTier::High},
    {"Precious Treasure Box", SongTier::High},
    {"Fanfare for the Future!", SongTier::High},
    {"Run n' Run!", SongTier::Great},
    {"Full Speed Ahead! Umadol Power", SongTier::Great},
    {"Here Comes Our Time", SongTier::Great},
    {"Seven Colors Scenery", SongTier::Great},
    {"Sunbeam Cheer", SongTier::Great},
    {"Present March", SongTier::Great},
    {"Dream Sky", SongTier::Great},
    {"The World's at Our Whim", SongTier::Great},
    {"Sky-Blue Spring", SongTier::Great},
    {"Zero Is Where the Center Stands!", SongTier::Good},
    {"Go This Way", SongTier::Good},
    {"Ring Ring Diary", SongTier::Low},
    {"Getaway! Fallin' Love", SongTier::Low},
    {"Hey, Guess What!", SongTier::Low},
    {"Hoppity Sunny Days", SongTier::Low},
};

std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool Contains(const std::string& text, const char* needle)
{
    return Lower(text).find(needle) != std::string::npos;
}

int MinimumSongScore(int songsThisWindow)
{
    if (songsThisWindow < 3) return 0;   // any song: three fill the Hype gauge
    if (songsThisWindow < 4) return 65;  // a fourth only if it is worth it
    return 100;                          // beyond four only High songs
}

} // namespace

std::string NormalizeTitle(const std::string& title)
{
    std::string result;
    for (unsigned char c : title)
        if (std::isalnum(c)) result.push_back(static_cast<char>(std::tolower(c)));
    return result;
}

SongTier ClassifySong(const std::string& title)
{
    const auto normalized = NormalizeTitle(title);
    if (normalized.empty()) return SongTier::Unknown;
    for (const auto& song : kSongs)
    {
        const auto known = NormalizeTitle(song.title);
        // OCR may drop a trailing symbol (☆, ♪) or a leading word; accept either containment.
        if (normalized.find(known) != std::string::npos
            || (normalized.size() >= 8 && known.find(normalized) != std::string::npos))
            return song.tier;
    }
    return SongTier::Unknown;
}

int ScoreSong(const std::string& title)
{
    switch (ClassifySong(title))
    {
    case SongTier::High: return 100;
    case SongTier::Great: return 85;
    case SongTier::Good: return 65;
    case SongTier::Low: return 40;
    case SongTier::Unknown:
    default: return 60;
    }
}

std::vector<int> ExtractNumbers(const std::string& text)
{
    std::vector<int> numbers;
    std::string digits;
    const auto flush = [&] {
        if (digits.empty()) return;
        if (digits.size() <= 4) numbers.push_back(std::stoi(digits));
        digits.clear();
    };
    for (char c : text)
    {
        if (std::isdigit(static_cast<unsigned char>(c))) digits.push_back(c);
        else flush();
    }
    flush();
    return numbers;
}

std::optional<PerformancePoints> ParsePoints(const std::string& text)
{
    const auto numbers = ExtractNumbers(text);
    if (numbers.size() != 5) return std::nullopt;
    PerformancePoints points{};
    std::copy(numbers.begin(), numbers.end(), points.begin());
    return points;
}

bool CanAfford(const PerformancePoints& points, const PerformancePoints& cost)
{
    for (std::size_t i = 0; i < points.size(); ++i)
        if (cost[i] > points[i]) return false;
    return true;
}

int ScoreTechnique(const std::string& effect, std::optional<int> energy)
{
    if (Contains(effect, "energy"))
    {
        // Saves a Rest turn when tired; wasted when the bar is nearly full.
        if (!energy) return 50;
        if (*energy <= 55) return 95;
        if (*energy <= 75) return 60;
        return 20;
    }
    if (Contains(effect, "hint")) return 30;
    // Stats and Skill Points: worth their total gain.
    int total = 0;
    for (int value : ExtractNumbers(effect)) total += value;
    return 45 + std::min(total, 20) * 2;
}

LessonShop ReadLessonShop(const CareerObservation& observation)
{
    const auto& texts = observation.scenarioTexts;
    const auto text = [&](const std::string& key) {
        const auto found = texts.find(key);
        return found == texts.end() ? std::string{} : found->second;
    };
    LessonShop shop;
    PerformancePoints points{};
    bool allPoints = true;
    for (std::size_t i = 0; i < points.size() && allPoints; ++i)
    {
        const auto found = observation.scenarioValues.find("lesson_point_" + std::to_string(i + 1));
        allPoints = found != observation.scenarioValues.end() && found->second.HasValue();
        if (allPoints) points[i] = found->second.Value();
    }
    if (allPoints) shop.points = points;
    for (int slot = 1; slot <= 3; ++slot)
    {
        const auto prefix = "lesson_card_" + std::to_string(slot) + "_";
        LessonCard card;
        card.slot = slot;
        card.title = text(prefix + "title");
        if (card.title.empty()) continue;
        card.song = Contains(text(prefix + "type"), "song");
        card.effect = text(prefix + "effect");
        card.cost = ParsePoints(text(prefix + "cost"));
        if (const auto flag = observation.scenarioFlags.find(prefix + "scheduled");
            flag != observation.scenarioFlags.end())
            card.scheduled = flag->second;
        if (const auto flag = observation.scenarioFlags.find(prefix + "learnable");
            flag != observation.scenarioFlags.end())
            card.learnable = flag->second;
        shop.cards.push_back(std::move(card));
    }
    return shop;
}

LessonDecision DecideLesson(const LessonShop& shop, const LessonContext& context)
{
    const auto blocked = [&](const LessonCard& card) {
        return std::any_of(context.blockedTitles.begin(), context.blockedTitles.end(),
            [&](const std::string& title) { return NormalizeTitle(title) == NormalizeTitle(card.title); });
    };
    const auto affordable = [&](const LessonCard& card) {
        if (blocked(card)) return false;
        if (card.learnable) return *card.learnable;
        return shop.points && card.cost && CanAfford(*shop.points, *card.cost);
    };

    if (context.spendAll)
    {
        const LessonCard* best = nullptr;
        for (const auto& card : shop.cards)
            if (card.song && affordable(card) && (!best || ScoreSong(card.title) > ScoreSong(best->title)))
                best = &card;
        if (best)
            return {best->slot, false, "Learn song " + best->title + " before the concert."};
        for (const auto& card : shop.cards)
            if (!card.song && affordable(card)
                && (!best || ScoreTechnique(card.effect, context.energy) > ScoreTechnique(best->effect, context.energy)))
                best = &card;
        if (best)
            return {best->slot, false, "Learn technique " + best->title + " (" + best->effect + ") before the concert."};
        return {std::nullopt, false, "Nothing else is affordable before the concert."};
    }

    // Songs first.
    const LessonCard* bestSong = nullptr;
    const LessonCard* bestAffordableSong = nullptr;
    const int minimum = MinimumSongScore(context.songsThisWindow);
    for (const auto& card : shop.cards)
    {
        if (!card.song || ScoreSong(card.title) < minimum) continue;
        if (!bestSong || ScoreSong(card.title) > ScoreSong(bestSong->title)) bestSong = &card;
        if (affordable(card) && (!bestAffordableSong || ScoreSong(card.title) > ScoreSong(bestAffordableSong->title)))
            bestAffordableSong = &card;
    }
    if (bestSong)
    {
        // A slightly weaker song now beats waiting turns for the best one.
        if (bestAffordableSong && ScoreSong(bestAffordableSong->title) + 20 >= ScoreSong(bestSong->title))
            return {bestAffordableSong->slot, false, "Learn song " + bestAffordableSong->title + "."};
        if (!bestSong->scheduled && !blocked(*bestSong))
            return {bestSong->slot, true, "Schedule song " + bestSong->title + " and save Performance Points for it."};
        return {std::nullopt, false, "Saving Performance Points for song " + bestSong->title + "."};
    }

    const LessonCard* bestTechnique = nullptr;
    for (const auto& card : shop.cards)
    {
        if (card.song || !affordable(card)) continue;
        if (!bestTechnique || ScoreTechnique(card.effect, context.energy) > ScoreTechnique(bestTechnique->effect, context.energy))
            bestTechnique = &card;
    }
    if (bestTechnique)
        return {bestTechnique->slot, false, "Learn technique " + bestTechnique->title + " (" + bestTechnique->effect + ")."};
    return {std::nullopt, false, "No lesson worth learning is affordable."};
}

} // namespace UmaAssistant::CareerDomain::GrandConcert
