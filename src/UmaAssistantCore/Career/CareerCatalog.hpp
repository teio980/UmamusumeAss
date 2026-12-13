#pragma once

#include "UmaAssistantCore/TaskEngine/ITaskExecutionContext.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace UmaAssistant::Career
{

// Coordinate space of every Career ROI, template and tap (portrait client).
inline constexpr int kReferenceWidth = 900;
inline constexpr int kReferenceHeight = 1600;

struct CareerVisualAssetDefinition
{
    std::string semanticId;
    std::string path;
    double threshold{0.86};
    std::optional<TaskEngine::TaskRoi> roi;
};

// Resolves `relativePath` against `baseDirectory`; empty when it leaves `allowedRoot`.
[[nodiscard]] std::filesystem::path ResolveInsideRoot(const std::filesystem::path& allowedRoot,
    const std::filesystem::path& baseDirectory, const std::string& relativePath);

[[nodiscard]] std::optional<TaskEngine::TaskRoi> ParseRoi(const nlohmann::json& value);

// The shared Career visual catalog (`career/catalog.json`): semantic assets,
// reference-space regions and dynamic template collections. Lookups ignore case.
class CareerCatalog
{
public:
    // Loads a parsed schema-v1 catalog. Asset paths resolve beneath `allowedRoot`;
    // unusable assets are skipped with a diagnostic.
    bool Load(const nlohmann::json& document, const std::filesystem::path& catalogDirectory,
        const std::filesystem::path& allowedRoot, std::vector<std::string>& diagnostics);
    // Adds a scenario patch catalog on top of a loaded one. New ids are added;
    // replacing an existing id requires listing it in the patch's "overrides".
    // Any rule violation records a diagnostic and returns false.
    bool LoadOverlay(const nlohmann::json& document, const std::filesystem::path& catalogDirectory,
        const std::filesystem::path& allowedRoot, std::vector<std::string>& diagnostics);
    // Reads `<resourceDirectory>/hachimi/career/catalog.json`.
    bool LoadDefault(const std::filesystem::path& resourceDirectory);

    [[nodiscard]] const CareerVisualAssetDefinition* FindAsset(const std::string& id) const noexcept;
    [[nodiscard]] const nlohmann::json* FindRegion(const std::string& id) const noexcept;
    [[nodiscard]] const nlohmann::json* FindCollection(const std::string& id) const noexcept;
    // `focused` selects `focusedRoi`, or `metadata.badgeRoi` when absent.
    [[nodiscard]] std::optional<TaskEngine::TaskRoi> RegionRoi(const std::string& id, bool focused = false) const;
    // An integer array property of a region; empty when absent or malformed.
    [[nodiscard]] std::vector<int> RegionInts(const std::string& id, const std::string& key) const;
    [[nodiscard]] const std::filesystem::path& Directory() const noexcept { return m_directory; }

private:
    std::filesystem::path m_directory;
    std::unordered_map<std::string, CareerVisualAssetDefinition> m_assets;
    std::unordered_map<std::string, nlohmann::json> m_regions;
    std::unordered_map<std::string, nlohmann::json> m_collections;
};

} // namespace UmaAssistant::Career
