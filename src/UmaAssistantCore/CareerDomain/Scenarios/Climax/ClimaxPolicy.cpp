#include "ClimaxPolicy.hpp"

#include "UmaAssistantCore/Common/Text.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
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
                "Trackblazer Grade Point deadline is urgent (" + std::to_string(remaining)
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
            "Trackblazer Grade Point goal still needs " + std::to_string(remaining)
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

ShopItemCategory ClassifyShopItem(std::string_view title, std::string_view effect)
{
    const auto combined = Text::ToLower(std::string(title) + " " + std::string(effect));
    if (combined.empty())
        return ShopItemCategory::Unknown;

    if (ContainsAny(combined, {"cure", "heal", "remedy", "ointment", "bad condition", "status"}))
        return ShopItemCategory::ConditionCure;
    if (ContainsAny(combined, {"bitter juice", "vital", "energy drink", "energy +", "stamina drink"}))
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
    if (item.soldOut || item.ownedCount >= kMaxCopiesPerItem)
        return 0;

    const auto category = ClassifyShopItem(item.title, item.effect);
    int score = 0;
    switch (category)
    {
    case ShopItemCategory::TrainingMegaphone:
        score = context.approachingSummerCamp ? 110 : 85;
        break;
    case ShopItemCategory::AnkleWeight:
        score = context.approachingSummerCamp ? 95 : 70;
        break;
    case ShopItemCategory::Whistle:
        score = context.approachingSummerCamp ? 90 : 75;
        break;
    case ShopItemCategory::EnergyRecovery:
        score = (context.energy.has_value() && *context.energy <= 50) ? 105 : 85;
        break;
    case ShopItemCategory::MoodRecovery:
        score = 80;
        break;
    case ShopItemCategory::ConditionCure:
        score = 75;
        break;
    case ShopItemCategory::StatScroll:
        score = 88;
        break;
    case ShopItemCategory::RaceHammer:
        score = context.approachingClimax ? 115 : 70;
        break;
    case ShopItemCategory::GoodLuckCharm:
        score = 65;
        break;
    case ShopItemCategory::BondItem:
        score = (context.turnIndex.has_value() && *context.turnIndex <= 30) ? 90 : 30;
        break;
    case ShopItemCategory::FacilityManual:
        score = 35;
        break;
    case ShopItemCategory::Unknown:
    default:
        return 0;
    }

    if (item.discounted)
        score += 15;
    if (item.price.has_value() && *item.price > 0 && *item.price <= 35)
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
        item.title = title;
        item.effect = effect;
        item.price = FirstInteger(ScenarioText(observation, prefix + "price"));
        if (!item.price)
            item.price = ScenarioValue(observation, prefix + "price");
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
        item.title = title;
        item.effect = effect;
        item.quantity = FirstInteger(ScenarioText(observation, prefix + "qty")).value_or(1);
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
        if (item.slot <= 0 || item.quantity <= 0)
            continue;
        if (IsBlocked(context.blockedTitles, item.title))
            continue;

        const auto category = ClassifyShopItem(item.title, item.effect);
        int priority = 0;
        std::string reason;

        if (category == ShopItemCategory::ConditionCure && context.hasBadCondition)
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
        else if (category == ShopItemCategory::TrainingMegaphone && context.isSummerCamp)
        {
            priority = 90;
            reason = "Use '" + item.title + "' during Summer Camp for high-value training.";
        }
        else if (category == ShopItemCategory::StatScroll)
        {
            priority = 70;
            reason = "Use instant stat item '" + item.title + "'.";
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
