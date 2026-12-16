#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace UmaAssistant::Career
{

// Who is in this Career, used to pick the right event among same-named ones.
struct CareerEventScope
{
    std::optional<int> traineeId;
    std::vector<int> supportCardIds;   // Empty when the deck is chosen automatically.
    std::string scenarioPackage;       // "ura", "grand_concert", ...
};

struct CareerEventDecision
{
    std::string eventKey;
    std::string name;
    int option{1};
    int choiceCount{1};
    bool userChoice{false};
    std::string reason;   // "user", "authored", "highest_score", "only_choice"
    std::string summary;  // Effects of the chosen option, for the log.
};

// Training events from resource/uma/database/global/events.json.
class CareerEventCatalog
{
public:
    struct Entry
    {
        std::string key;
        std::string name;
        std::string normalizedName;
        std::string source;  // trainee, support_card, scenario, common
        std::vector<int> traineeIds;
        std::vector<int> supportCardIds;
        std::string scenarioPackage;
        int choiceCount{1};
        bool hasChoices{false};
        int recommendedOption{1};
        std::string recommendedReason;
        std::vector<std::string> choiceSummaries;
    };

    CareerEventCatalog() = default;
    explicit CareerEventCatalog(const std::filesystem::path& resourceRoot);

    [[nodiscard]] bool IsLoaded() const noexcept { return !m_entries.empty(); }
    [[nodiscard]] const std::string& LoadError() const noexcept { return m_loadError; }
    [[nodiscard]] std::size_t Size() const noexcept { return m_entries.size(); }

    // Finds the event for an OCR title, preferring this Career's trainee,
    // deck and scenario over generic events.
    [[nodiscard]] const Entry* Find(const std::string& title, const CareerEventScope& scope) const;

    // The option to pick: the user's choice (event key -> option) or the recommendation.
    [[nodiscard]] std::optional<CareerEventDecision> Decide(const std::string& title,
        const CareerEventScope& scope, const std::map<std::string, int>& userChoices) const;

    [[nodiscard]] static std::string NormalizeTitle(const std::string& title);
    // "hachimi/grand_concert/manifest.json" -> "grand_concert".
    [[nodiscard]] static std::string ScenarioPackageFromManifest(const std::string& manifestPath);

private:
    std::vector<Entry> m_entries;
    std::string m_loadError;
};

} // namespace UmaAssistant::Career
