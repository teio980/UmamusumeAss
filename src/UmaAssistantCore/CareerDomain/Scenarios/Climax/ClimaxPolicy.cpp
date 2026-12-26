#include "ClimaxPolicy.hpp"

#include "UmaAssistantCore/Common/Text.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <regex>
#include <string>

namespace UmaAssistant::CareerDomain::Climax
{
namespace
{

bool ParseInt(const std::string& text, int& value) noexcept
{
    if (text.empty())
        return false;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
}

std::optional<int> FirstInteger(std::string_view text)
{
    std::string digits;
    for (unsigned char ch : text)
    {
        if (std::isdigit(ch))
        {
            digits.push_back(static_cast<char>(ch));
        }
        else if (!digits.empty())
        {
            break;
        }
    }
    int value = 0;
    return ParseInt(digits, value) ? std::optional<int>{value} : std::nullopt;
}

bool ContainsAny(const std::string& haystack, std::initializer_list<const char*> needles)
{
    for (const char* needle : needles)
        if (haystack.find(needle) != std::string::npos)
            return true;
    return false;
}

bool IsBlocked(const std::vector<std::string>& blocked, const std::string& title)
{
    const auto normalized = NormalizeTitle(title);
    if (normalized.empty())
        return false;
    return std::any_of(blocked.begin(), blocked.end(), [&](const std::string& item) {
        return NormalizeTitle(item) == normalized;
    });
}

std::string ScenarioText(const CareerObservation& observation, const std::string& key)
{
    const auto it = observation.scenarioTexts.find(key);
    return it == observation.scenarioTexts.end() ? std::string{} : it->second;
}

std::optional<bool> ScenarioFlag(const CareerObservation& observation, const std::string& key)
{
    const auto it = observation.scenarioFlags.find(key);
    return it == observation.scenarioFlags.end() ? std::nullopt : std::optional<bool>{it->second};
}

std::optional<int> ScenarioValue(const CareerObservation& observation, const std::string& key)
{
    const auto it = observation.scenarioValues.find(key);
    if (it == observation.scenarioValues.end() || !it->second.IsReliable())
        return std::nullopt;
    return it->second.Value();
}

bool NeedsMoodBoost(const std::string& mood)
{
    const auto lower = Text::ToLower(mood);
    return lower == "normal" || lower == "bad" || lower == "awful";
}

} // namespace

int VictoryPointsForPlacement(int placement) noexcept
{
    if (placement == 1) return 10;
    if (placement == 2) return 8;
    if (placement == 3) return 6;
    if (placement == 4) return 4;
    if (placement >= 5 && placement <= 6) return 3;
    if (placement >= 7 && placement <= 9) return 2;
    if (placement >= 10 && placement <= 13) return 1;
    return 0;
}

std::string NormalizeTitle(std::string_view title)
{
    std::string normalized;
    normalized.reserve(title.size());
    for (unsigned char ch : title)
        if (ch < 0x80 && std::isalnum(ch))
            normalized.push_back(static_cast<char>(std::tolower(ch)));
    return normalized;
}

std::optional<GradePointsProgress> ParseGradePointsProgress(std::string_view text)
{
    const auto lower = Text::ToLower(std::string(text));
    if (lower.empty())
        return std::nullopt;

    const bool mentionsScore = ContainsAny(lower, {"grade point", "score", "pt", "pts", "point"});
    if (!mentionsScore)
        return std::nullopt;

    // Pattern 1: "120/300" or "120 / 300 pts"
    static const std::regex ratioPattern(R"(([0-9]{1,4})[[:space:]]*/[[:space:]]*([0-9]{1,4}))");
    std::smatch match;
    if (std::regex_search(lower, match, ratioPattern))
    {
        int current = 0;
        int target = 0;
        if (ParseInt(match[1].str(), current) && ParseInt(match[2].str(), target) && target > 0)
        {
            GradePointsProgress progress;
            progress.current = current;
            progress.target = target;
            progress.remaining = current >= target ? 0 : (target - current);
            return progress;
        }
    }

    // Pattern 2: "60 pts to go", "180 points left", "Earn 60 Grade Points"
    static const std::regex remainingPattern(
        R"((^|[^0-9])([0-9]{1,4})[[:space:]]*(?:grade[[:space:]]*)?(?:pts?|points?|score)\b)");
    if (std::regex_search(lower, match, remainingPattern))
    {
        int value = 0;
        if (ParseInt(match[2].str(), value) && value >= 0)
        {
            GradePointsProgress progress;
            progress.remaining = value;
            return progress;
        }
    }

    // Pattern 3: the title "60 Result Pts" gives the quota, not the shortfall.
    static const std::regex titlePattern(R"((^|[^0-9])([1-9][0-9]{1,3})[[:space:]]*result[[:space:]]*pts)");
    if (std::regex_search(lower, match, titlePattern))
    {
        int value = 0;
        if (ParseInt(match[2].str(), value))
        {
            GradePointsProgress progress;
            progress.target = value;
            return progress;
        }
    }

    return std::nullopt;
}

RacePacingDecision DecideRacePacing(const RacePacingContext& context)
{
    if (context.isPreDebut || context.raceUnavailableThisTurn)
        return {};

    const int remaining = context.gradePointsRemaining.value_or(0);
    if (remaining > 0 && context.turnsToDeadline.has_value())
    {
        const int turnsLeft = std::max(0, *context.turnsToDeadline);
        const int estimatedRacesNeeded =
            (remaining + kConservativePointsPerRace - 1) / kConservativePointsPerRace;
        // Leave a small 1-turn buffer so a low placement or empty turn cannot end the career.
        if (turnsLeft <= estimatedRacesNeeded + 1)
        {
            return {
                RacePacingKind::MandatoryRace,
                "Trackblazer Result Pts deadline is urgent (" + std::to_string(remaining)
                    + " pts remaining with " + std::to_string(turnsLeft) + " turn(s) left)."
            };
        }
    }

    // Never sacrifice Summer Camp training turns unless a deadline forces it.
    if (context.isSummerCamp)
        return {};

    // Respect the 2-consecutive-race fatigue guard for optional racing.
    if (context.wouldBeThirdRace || context.consecutiveRaceTurns >= 2)
        return {};

    // Keep energy above rest threshold before choosing an optional race.
    if (context.energy.has_value() && *context.energy < context.restThreshold)
        return {};

    if (remaining > 0)
    {
        return {
            RacePacingKind::ProactiveRace,
            "Trackblazer Result Pts goal still needs " + std::to_string(remaining)
                + " pts; enter an optional race for points and Shop Coins."
        };
    }

    if (context.rivalRaceAvailable)
    {
        return {
            RacePacingKind::ProactiveRace,
            "Trackblazer Rival race is available; enter for bonus hints and Shop Coins."
        };
    }

    return {};
}

namespace
{

using Category = ShopItemCategory;
// Value 0: the automation cannot use it yet (ankle weights, charm and whistle
// need the training to be chosen first) or it is not worth its price.
// Names, prices and durations: umamusu.wiki and GameTora (2026-12-26). Values
// are this project's ranking: friendship early, then training boosts, recovery and stats.
constexpr ItemInfo kItems[] = {
    {"Speed Notepad", Category::StatScroll, 10, 50}, {"Stamina Notepad", Category::StatScroll, 10, 50},
    {"Power Notepad", Category::StatScroll, 10, 50}, {"Guts Notepad", Category::StatScroll, 10, 50},
    {"Wit Notepad", Category::StatScroll, 10, 50},
    {"Speed Manual", Category::StatScroll, 15, 66}, {"Stamina Manual", Category::StatScroll, 15, 66},
    {"Power Manual", Category::StatScroll, 15, 66}, {"Guts Manual", Category::StatScroll, 15, 66},
    {"Wit Manual", Category::StatScroll, 15, 66},
    {"Speed Scroll", Category::StatScroll, 30, 72}, {"Stamina Scroll", Category::StatScroll, 30, 72},
    {"Power Scroll", Category::StatScroll, 30, 72}, {"Guts Scroll", Category::StatScroll, 30, 72},
    {"Wit Scroll", Category::StatScroll, 30, 72},
    {"Vita 20", Category::EnergyRecovery, 35, 68}, {"Vita 40", Category::EnergyRecovery, 55, 76},
    {"Vita 65", Category::EnergyRecovery, 75, 78}, {"Royal Kale Juice", Category::EnergyRecovery, 70, 74},
    {"Energy Drink MAX", Category::MaxEnergy, 30, 75}, {"Energy Drink MAX EX", Category::MaxEnergy, 50, 75},
    {"Plain Cupcake", Category::MoodRecovery, 30, 60}, {"Berry Sweet Cupcake", Category::MoodRecovery, 55, 60},
    {"Yummy Cat Food", Category::Unused, 10, 0}, {"Grilled Carrots", Category::BondItem, 40, 95},
    {"Pretty Mirror", Category::GoodCondition, 150, 0}, {"Reporter's Binoculars", Category::GoodCondition, 150, 0},
    {"Master Practice Guide", Category::GoodCondition, 150, 0}, {"Scholar's Hat", Category::GoodCondition, 280, 0},
    // The bad condition's name is not read, so only the universal cure is bought.
    {"Fluffy Pillow", Category::ConditionCure, 15, 0}, {"Pocket Planner", Category::ConditionCure, 15, 0},
    {"Rich Hand Cream", Category::ConditionCure, 15, 0}, {"Smart Scale", Category::ConditionCure, 15, 0},
    {"Aroma Diffuser", Category::ConditionCure, 15, 0}, {"Practice Drills DVD", Category::ConditionCure, 15, 0},
    {"Miracle Cure", Category::ConditionCure, 40, 90},
    {"Speed Training Application", Category::FacilityManual, 150, 35},
    {"Stamina Training Application", Category::FacilityManual, 150, 0},
    {"Power Training Application", Category::FacilityManual, 150, 0},
    {"Guts Training Application", Category::FacilityManual, 150, 0},
    {"Wit Training Application", Category::FacilityManual, 150, 0},
    {"Reset Whistle", Category::Whistle, 20, 0},
    {"Coaching Megaphone", Category::TrainingMegaphone, 40, 80, 4},
    {"Motivating Megaphone", Category::TrainingMegaphone, 55, 85, 3},
    {"Empowering Megaphone", Category::TrainingMegaphone, 70, 88, 2},
    {"Speed Ankle Weights", Category::AnkleWeight, 50, 0}, {"Stamina Ankle Weights", Category::AnkleWeight, 50, 0},
    {"Power Ankle Weights", Category::AnkleWeight, 50, 0}, {"Guts Ankle Weights", Category::AnkleWeight, 50, 0},
    {"Good-Luck Charm", Category::GoodLuckCharm, 40, 0},
    {"Artisan Cleat Hammer", Category::RaceHammer, 25, 60}, {"Master Cleat Hammer", Category::RaceHammer, 40, 70},
    {"Glow Sticks", Category::Unused, 15, 0},
};

int EditDistance(const std::string& left, const std::string& right)
{
    std::vector<int> row(right.size() + 1);
    for (std::size_t j = 0; j < row.size(); ++j) row[j] = static_cast<int>(j);
    for (std::size_t i = 1; i <= left.size(); ++i)
    {
        int diagonal = row[0];
        row[0] = static_cast<int>(i);
        for (std::size_t j = 1; j <= right.size(); ++j)
        {
            const int substitute = diagonal + (left[i - 1] == right[j - 1] ? 0 : 1);
            diagonal = row[j];
            row[j] = (std::min)({row[j] + 1, row[j - 1] + 1, substitute});
        }
    }
    return row.back();
}

std::string DigitsOf(const std::string& text)
{
    std::string digits;
    for (unsigned char ch : text)
        if (std::isdigit(ch)) digits.push_back(static_cast<char>(ch));
    return digits;
}

} // namespace

const ItemInfo* FindItem(std::string_view title)
{
    const auto wanted = NormalizeTitle(title);
    if (wanted.empty()) return nullptr;
    const ItemInfo* best = nullptr;
    int bestDistance = 0;
    bool ambiguous = false;
    for (const auto& item : kItems)
    {
        const auto name = NormalizeTitle(item.name);
        if (DigitsOf(name) != DigitsOf(wanted)) continue;
        const int distance = EditDistance(name, wanted);
        if (distance > static_cast<int>(name.size()) / 6) continue;
        if (!best || distance < bestDistance)
        {
            best = &item;
            bestDistance = distance;
            ambiguous = false;
        }
        else if (distance == bestDistance)
            ambiguous = true;
    }
    return ambiguous ? nullptr : best;
}

ShopItemCategory ClassifyShopItem(std::string_view title, std::string_view effect)
{
    if (const auto* item = FindItem(title))
        return item->category;
    const auto combined = Text::ToLower(std::string(title) + " " + std::string(effect));
    if (combined.empty())
        return ShopItemCategory::Unknown;

    if (ContainsAny(combined, {"cure", "heal", "remedy", "ointment", "bad condition", "status"}))
        return ShopItemCategory::ConditionCure;
    if (ContainsAny(combined, {"bitter juice", "kale", "vital", "energy drink", "energy +", "stamina drink"}))
        return ShopItemCategory::EnergyRecovery;
    if (ContainsAny(combined, {"cupcake", "parfait", "mood", "motivation"}))
        return ShopItemCategory::MoodRecovery;
    if (ContainsAny(combined, {"megaphone", "training effect", "training effectiveness"}))
        return ShopItemCategory::TrainingMegaphone;
    if (ContainsAny(combined, {"ankle", "weight"}))
        return ShopItemCategory::AnkleWeight;
    if (ContainsAny(combined, {"whistle", "reshuffle", "shuffle"}))
        return ShopItemCategory::Whistle;
    if (ContainsAny(combined, {"good-luck charm", "good luck charm", "charm", "failure rate"}))
        return ShopItemCategory::GoodLuckCharm;
    if (ContainsAny(combined, {"hammer", "cleat", "race bonus"}))
        return ShopItemCategory::RaceHammer;
    if (ContainsAny(combined, {"bbq", "bond", "friendship", "grill"}))
        return ShopItemCategory::BondItem;
    if (ContainsAny(combined, {"petition", "facility level", "training lv"}))
        return ShopItemCategory::FacilityManual;
    if (ContainsAny(combined, {"scroll", "manual", "notepad", "book", "speed +", "stamina +",
            "power +", "guts +", "wit +"}))
        return ShopItemCategory::StatScroll;

    return ShopItemCategory::Unknown;
}

int ScoreShopItem(const ShopItem& item, const ShopContext& context)
{
    const auto* info = FindItem(item.title);
    if (!info || info->value == 0 || item.soldOut || item.ownedCount >= kMaxCopiesPerItem)
        return 0;

    int score = info->value;
    switch (info->category)
    {
    case ShopItemCategory::TrainingMegaphone:
        if (item.ownedCount >= 2) return 0;
        if (context.approachingSummerCamp) score += 25;
        break;
    case ShopItemCategory::EnergyRecovery:
        if (item.ownedCount >= 2) return 0;
        if (context.energy.has_value() && *context.energy <= 50) score += 25;
        break;
    case ShopItemCategory::MoodRecovery:
        if (item.ownedCount >= 1) return 0;
        if (NeedsMoodBoost(context.mood)) score += 35;
        break;
    case ShopItemCategory::ConditionCure:
        if (!context.hasBadCondition || item.ownedCount >= 1) return 0;
        break;
    case ShopItemCategory::RaceHammer:
        // Only used on the three Twinkle Star Climax races.
        if (!context.approachingClimax || item.ownedCount >= 3) return 0;
        score += 45;
        break;
    case ShopItemCategory::BondItem:
        // Gauges fill up during the first half of the career.
        if (!context.turnIndex.has_value() || *context.turnIndex > 30) return 0;
        break;
    default:
        break;
    }
    if (item.discounted || (item.price.has_value() && *item.price < info->price))
        score += 10;
    return score;
}

SpecialShopView ReadSpecialShop(const CareerObservation& observation)
{
    SpecialShopView shop;
    shop.coins = ScenarioValue(observation, "shop_coins");
    shop.turnsToRefresh = ScenarioValue(observation, "shop_refresh_turns");

    // Read numbered slots declared by future screen profiles:
    // scenario.text.shop_item_<N>_title / _effect / _price / _owned
    // scenario.flag.shop_item_<N>_affordable / _discounted / _sold_out
    for (int slot = 1; slot <= 8; ++slot)
    {
        const auto prefix = "shop_item_" + std::to_string(slot) + "_";
        const auto title = ScenarioText(observation, prefix + "title");
        const auto effect = ScenarioText(observation, prefix + "effect");
        if (title.empty() && effect.empty())
            continue;

        ShopItem item;
        item.slot = slot;
        const auto* info = FindItem(title);
        item.title = info ? info->name : title;
        item.effect = effect;
        item.price = ScenarioValue(observation, prefix + "price");
        // Sales take 10% or 20% off the list price; anything else is a misread (55 as 35).
        const auto isSale = [&](int percent) {
            return std::abs(*item.price * 100 - info->price * percent) <= 100;
        };
        if (info && !(item.price && (isSale(90) || isSale(80))))
            item.price = info->price;
        if (const auto owned = FirstInteger(ScenarioText(observation, prefix + "owned")))
            item.ownedCount = *owned;
        item.affordable = ScenarioFlag(observation, prefix + "affordable");
        item.discounted = ScenarioFlag(observation, prefix + "discounted").value_or(false);
        item.soldOut = ScenarioFlag(observation, prefix + "sold_out").value_or(false);
        shop.items.push_back(std::move(item));
    }
    return shop;
}

ShopDecision DecideShopPurchase(const SpecialShopView& shop, const ShopContext& context)
{
    const ShopItem* bestItem = nullptr;
    int bestScore = 0;

    for (const auto& item : shop.items)
    {
        if (item.slot <= 0 || item.soldOut || item.ownedCount >= kMaxCopiesPerItem)
            continue;
        if (IsBlocked(context.blockedTitles, item.title))
            continue;

        const bool canAfford = item.affordable.has_value()
            ? *item.affordable
            : (shop.coins.has_value() && item.price.has_value() && *shop.coins >= *item.price);
        if (!canAfford)
            continue;

        const int score = ScoreShopItem(item, context);
        if (score <= 0)
            continue;
        if (!bestItem || score > bestScore
            || (score == bestScore && item.price.value_or(9999) < bestItem->price.value_or(9999)))
        {
            bestItem = &item;
            bestScore = score;
        }
    }

    if (!bestItem)
        return {std::nullopt, "No worthwhile affordable item in the Special Shop."};

    return {
        bestItem->slot,
        "Buy '" + bestItem->title + "' from the Special Shop (score=" + std::to_string(bestScore) + ")."
    };
}

std::vector<std::string> PlanShopPurchases(SpecialShopView shop, ShopContext context)
{
    std::vector<std::string> plan;
    for (;;)
    {
        // The checkboxes were read before anything was chosen; the coins left decide.
        if (shop.coins)
            for (auto& item : shop.items)
                item.affordable = item.affordable.value_or(true) && item.price && *item.price <= *shop.coins;
        const auto decision = DecideShopPurchase(shop, context);
        const auto chosen = std::find_if(shop.items.begin(), shop.items.end(),
            [&](const ShopItem& item) { return decision.slot && item.slot == *decision.slot; });
        if (chosen == shop.items.end()) return plan;
        plan.push_back(chosen->title);
        if (!shop.coins) return plan; // unknown budget: one checked-affordable item only
        *shop.coins -= *chosen->price;
        context.blockedTitles.push_back(chosen->title);
    }
}

ItemBagView ReadItemBag(const CareerObservation& observation)
{
    ItemBagView bag;
    for (int slot = 1; slot <= 8; ++slot)
    {
        const auto prefix = "item_bag_" + std::to_string(slot) + "_";
        const auto title = ScenarioText(observation, prefix + "title");
        const auto effect = ScenarioText(observation, prefix + "effect");
        if (title.empty() && effect.empty())
            continue;

        HeldItem item;
        item.slot = slot;
        const auto* info = FindItem(title);
        item.title = info ? info->name : title;
        item.effect = effect;
        item.quantity = (std::max)(1, ScenarioValue(observation, prefix + "qty").value_or(1));
        item.selected = ScenarioFlag(observation, prefix + "selected").value_or(false);
        bag.items.push_back(std::move(item));
    }
    return bag;
}

ItemUseDecision DecideItemUsage(const ItemBagView& bag, const ItemUseContext& context)
{
    const HeldItem* best = nullptr;
    int bestPriority = 0;
    std::string bestReason;

    for (const auto& item : bag.items)
    {
        if (item.slot <= 0 || item.quantity <= 0 || item.selected)
            continue;
        if (IsBlocked(context.blockedTitles, item.title))
            continue;

        const auto category = ClassifyShopItem(item.title, item.effect);
        // One recovery or megaphone at a time; its effect is not visible yet.
        const bool categoryChosen = std::any_of(bag.items.begin(), bag.items.end(), [&](const HeldItem& other) {
            return other.selected && ClassifyShopItem(other.title, other.effect) == category;
        });
        int priority = 0;
        std::string reason;

        if (category == ShopItemCategory::StatScroll || category == ShopItemCategory::BondItem
            || category == ShopItemCategory::MaxEnergy || category == ShopItemCategory::FacilityManual
            || category == ShopItemCategory::GoodCondition)
        {
            priority = 70;
            reason = "Use '" + item.title + "' now; its effect is permanent.";
        }
        else if (categoryChosen)
            continue;
        else if (category == ShopItemCategory::ConditionCure && context.hasBadCondition)
        {
            priority = 120;
            reason = "Use '" + item.title + "' to cure a negative condition without spending a turn.";
        }
        else if (category == ShopItemCategory::RaceHammer && context.preparingForClimaxRace)
        {
            priority = 110;
            reason = "Use '" + item.title + "' before a Twinkle Star Climax race.";
        }
        else if (category == ShopItemCategory::MoodRecovery && NeedsMoodBoost(context.mood))
        {
            priority = 100;
            reason = "Use '" + item.title + "' to raise mood without spending a turn.";
        }
        else if (category == ShopItemCategory::EnergyRecovery && context.energy.has_value() && *context.energy <= 45)
        {
            priority = 95;
            reason = "Use '" + item.title + "' to restore energy without spending a Rest turn.";
        }
        else if (category == ShopItemCategory::TrainingMegaphone && !context.megaphoneActive
            && (context.isSummerCamp || context.willTrain))
        {
            priority = 90;
            reason = "Use '" + item.title + "' for the coming training turns.";
        }

        if (priority > bestPriority)
        {
            best = &item;
            bestPriority = priority;
            bestReason = std::move(reason);
        }
    }

    if (!best)
        return {std::nullopt, "No held item needs to be used right now."};
    return {best->slot, std::move(bestReason)};
}

} // namespace UmaAssistant::CareerDomain::Climax
