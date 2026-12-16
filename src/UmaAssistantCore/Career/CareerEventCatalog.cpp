#include "CareerEventCatalog.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>

namespace UmaAssistant::Career
{
namespace
{

using Json = nlohmann::json;

std::vector<int> IntList(const Json& event, const char* key)
{
    std::vector<int> values;
    auto const it = event.find(key);
    if (it == event.end() || !it->is_array()) return values;
    for (auto const& value : *it)
        if (value.is_number_integer()) values.push_back(value.get<int>());
    return values;
}

std::string EffectText(const Json& effect)
{
    auto const type = effect.value("type", std::string{});
    if (type.empty() || type == "line_break") return {};
    if (type == "or") return "or";
    std::string text = type;
    if (type == "condition") text = "if " + effect.value("condition", std::string{});
    if (auto const value = effect.find("value"); value != effect.end())
    {
        if (value->is_number_integer())
        {
            auto const number = value->get<int>();
            text += (number >= 0 ? " +" : " ") + std::to_string(number);
        }
        else if (value->is_string())
            text += " " + value->get<std::string>();
    }
    for (auto const* field : {"skill_id", "status_id", "chance"})
    {
        if (auto const detail = effect.find(field); detail != effect.end() && !detail->is_null())
            text += std::string(" (") + field + " " + (detail->is_string() ? detail->get<std::string>() : detail->dump()) + ")";
    }
    return text;
}

std::size_t EditDistance(const std::string& a, const std::string& b)
{
    std::vector<std::size_t> previous(b.size() + 1), current(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) previous[j] = j;
    for (std::size_t i = 1; i <= a.size(); ++i)
    {
        current[0] = i;
        for (std::size_t j = 1; j <= b.size(); ++j)
            current[j] = (std::min)({previous[j] + 1, current[j - 1] + 1,
                previous[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
        std::swap(previous, current);
    }
    return previous[b.size()];
}

bool Contains(const std::vector<int>& values, int value)
{
    return std::find(values.begin(), values.end(), value) != values.end();
}

} // namespace

std::string CareerEventCatalog::NormalizeTitle(const std::string& title)
{
    std::string normalized;
    normalized.reserve(title.size());
    for (unsigned char c : title)
        if (c < 0x80 && std::isalnum(c)) normalized.push_back(static_cast<char>(std::tolower(c)));
    return normalized;
}

std::string CareerEventCatalog::ScenarioPackageFromManifest(const std::string& manifestPath)
{
    std::filesystem::path const path(manifestPath);
    auto const parent = path.parent_path().filename().string();
    return parent.empty() ? std::string{"ura"} : parent;
}

CareerEventCatalog::CareerEventCatalog(const std::filesystem::path& resourceRoot)
{
    auto const path = resourceRoot / "uma" / "database" / "global" / "events.json";
    try
    {
        std::ifstream input(path, std::ios::binary);
        if (!input)
        {
            m_loadError = "event database not found: " + path.string();
            return;
        }
        auto const document = Json::parse(input);
        std::map<int, std::string> packages;
        for (auto const& scenario : document.value("scenarios", Json::array()))
            if (scenario.contains("scenario_id") && scenario["scenario_id"].is_number_integer()
                && scenario.contains("package") && scenario["package"].is_string())
                packages[scenario["scenario_id"].get<int>()] = scenario["package"].get<std::string>();

        for (auto const& event : document.at("events"))
        {
            Entry entry;
            entry.key = event.value("event_key", std::string{});
            entry.name = event.value("name_en", std::string{});
            entry.normalizedName = NormalizeTitle(entry.name);
            if (entry.key.empty() || entry.normalizedName.empty()) continue;
            entry.source = event.value("source", std::string{});
            entry.traineeIds = IntList(event, "trainee_ids");
            entry.supportCardIds = IntList(event, "support_card_ids");
            if (auto const scenario = event.find("scenario_id"); scenario != event.end() && scenario->is_number_integer())
                if (auto const package = packages.find(scenario->get<int>()); package != packages.end())
                    entry.scenarioPackage = package->second;
            auto const choices = event.value("choices", Json::array());
            entry.choiceCount = (std::max)(1, static_cast<int>(choices.size()));
            entry.hasChoices = event.value("has_choices", false);
            entry.recommendedOption = event.value("recommended_option", 1);
            entry.recommendedReason = event.value("recommended_reason", std::string{"only_choice"});
            for (auto const& choice : choices)
            {
                std::string summary;
                for (auto const& effect : choice.value("effects", Json::array()))
                {
                    auto const text = EffectText(effect);
                    if (text.empty()) continue;
                    if (!summary.empty()) summary += ", ";
                    summary += text;
                }
                entry.choiceSummaries.push_back(summary.empty() ? "no listed effects" : summary);
            }
            m_entries.push_back(std::move(entry));
        }
    }
    catch (std::exception const& error)
    {
        m_entries.clear();
        m_loadError = std::string("event database is malformed: ") + error.what();
    }
}

const CareerEventCatalog::Entry* CareerEventCatalog::Find(
    const std::string& title, const CareerEventScope& scope) const
{
    auto const normalized = NormalizeTitle(title);
    if (normalized.size() < 3) return nullptr;

    // Lower rank is more specific to this Career; -1 means out of scope.
    auto const rank = [&](const Entry& entry) {
        if (entry.source == "trainee")
            return scope.traineeId && Contains(entry.traineeIds, *scope.traineeId) ? 0 : -1;
        if (entry.source == "support_card")
        {
            bool inDeck = std::any_of(scope.supportCardIds.begin(), scope.supportCardIds.end(),
                [&](int id) { return Contains(entry.supportCardIds, id); });
            return inDeck ? 1 : 4;  // A borrowed card can be outside the configured deck.
        }
        if (entry.source == "scenario")
            return entry.scenarioPackage == scope.scenarioPackage ? 2 : -1;
        if (entry.source == "common") return 3;
        return -1;
    };

    // OCR may drop or confuse a character; allow about one error in ten.
    auto const tolerance = (std::max<std::size_t>)(1, normalized.size() / 10);
    const Entry* best = nullptr;
    std::size_t bestDistance = tolerance + 1;
    int bestRank = 99;
    for (auto const& entry : m_entries)
    {
        auto const lengthGap = entry.normalizedName.size() > normalized.size()
            ? entry.normalizedName.size() - normalized.size() : normalized.size() - entry.normalizedName.size();
        if (lengthGap > tolerance) continue;
        auto const distance = entry.normalizedName == normalized ? 0 : EditDistance(entry.normalizedName, normalized);
        if (distance > tolerance) continue;
        auto const entryRank = rank(entry);
        if (entryRank < 0) continue;
        if (distance < bestDistance || (distance == bestDistance && entryRank < bestRank))
        {
            best = &entry;
            bestDistance = distance;
            bestRank = entryRank;
        }
    }
    return best;
}

std::optional<CareerEventDecision> CareerEventCatalog::Decide(const std::string& title,
    const CareerEventScope& scope, const std::map<std::string, int>& userChoices) const
{
    auto const* entry = Find(title, scope);
    if (!entry) return std::nullopt;
    CareerEventDecision decision;
    decision.eventKey = entry->key;
    decision.name = entry->name;
    decision.choiceCount = entry->choiceCount;
    decision.option = std::clamp(entry->recommendedOption, 1, entry->choiceCount);
    decision.reason = entry->recommendedReason;
    if (auto const user = userChoices.find(entry->key);
        user != userChoices.end() && user->second >= 1 && user->second <= entry->choiceCount)
    {
        decision.option = user->second;
        decision.userChoice = true;
        decision.reason = "user";
    }
    if (decision.option - 1 < static_cast<int>(entry->choiceSummaries.size()))
        decision.summary = entry->choiceSummaries[static_cast<std::size_t>(decision.option - 1)];
    return decision;
}

} // namespace UmaAssistant::Career
