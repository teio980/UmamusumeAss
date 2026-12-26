#pragma once

#include <array>

#include "CareerRuntimeConfig.hpp"
#include "CareerCatalog.hpp"
#include "UmaAssistantCore/TaskEngine/HachimiPipelineModel.hpp"
#include "UmaAssistantCore/TaskEngine/ActionRegistry.hpp"
#include "UmaAssistantCore/TaskEngine/TaskGraphRunner.hpp"
#include <nlohmann/json.hpp>

#include <filesystem>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace UmaAssistant::Career
{

struct CareerTemplateDefinition
{
    std::string path;
    // UraScreenRecognition on main defaults both screen markers to 0.78.
    double threshold{0.78};
    std::optional<TaskEngine::TaskRoi> roi;
    std::string algorithm{"MatchTemplate"};
    bool requiresAlphaMatching{false};
};

struct CareerOcrRegionDefinition
{
    std::string semanticId;
    TaskEngine::TaskRoi roi;
    std::optional<TaskEngine::TaskRoi> numericRoi;
    // Optional red floor for warm gain glyphs (see prepare_numeric_glyphs).
    std::optional<int> glyphRedMinimum;
    // For scenario.value.* regions: text that means the value is zero.
    std::vector<std::string> zeroText;
    // For scenario.flag.* regions: set when at least minRatio of the pixels
    // fall inside the inclusive RGB range colorMin..colorMax. For
    // scenario.value.* regions (hasColorRange): the digit color in numericRoi,
    // in place of white.
    std::array<int, 3> colorMin{0, 0, 0};
    std::array<int, 3> colorMax{255, 255, 255};
    bool hasColorRange{false};
    double minRatio{0.0};
};

struct CareerEnergyBarDefinition
{
    std::vector<int> roi;
    std::vector<int> innerInset;
    double minimumConfidence{0.7};
    double fillSaturationMin{0.18};
    double fillValueMin{0.18};
    double columnMatchRatio{0.55};
};

struct CareerVisualActionDefinition
{
    std::string semanticId;
    std::string taskName;
    std::string error;
    bool valid{false};
    // The action leaves the same screen open (e.g. scrolling a list), so
    // seeing that screen again confirms it.
    bool staysOnScreen{false};
};

// A tap inside one list row; semanticId holds the "{row}" placeholder.
struct CareerVisualRowActionDefinition
{
    std::string semanticId;
    int x{0};
    int y{0};
};

// The repeating rows of a scrollable list. `anchor` is a label every row shows;
// each match locates one row wherever the list stopped. Regions and points are
// authored for the row whose anchor top is at anchorY and shift with the row.
struct CareerVisualRowsDefinition
{
    CareerTemplateDefinition anchor;
    int anchorY{0};
    int pitch{0};
    std::vector<CareerOcrRegionDefinition> ocrRegions;
    std::vector<CareerVisualRowActionDefinition> actions;
};

struct CareerVisualScreenDefinition
{
    std::string screenId;
    std::string flow;
    // A scenario popup that can appear after any turn action ("interrupt": true).
    // It is observed wherever one of `appearsWith` is a candidate (Career Main
    // by default) and, after its single action, continues to the turn
    // destinations plus `next`.
    bool interrupt{false};
    std::vector<std::string> appearsWith;
    std::vector<std::string> next;
    int priority{0};
    std::vector<std::string> requiredText;
    bool verifyRequiredText{false};
    std::optional<TaskEngine::TaskRoi> stateSignatureRoi;
    std::vector<CareerTemplateDefinition> templates;
    std::vector<CareerTemplateDefinition> requiredTemplates;
    std::vector<CareerOcrRegionDefinition> ocrRegions;
    std::optional<CareerVisualRowsDefinition> rows;
    std::optional<CareerEnergyBarDefinition> energyBar;
    std::unordered_map<std::string, CareerVisualActionDefinition> actions;
    std::filesystem::path profilePath;
};

struct CareerJsonOverride
{
    std::string path;
    std::string rawJson;
};

struct CareerSourceJsonFile
{
    std::string path;
    std::string rawJson;
};

class CareerVisualResources
{
public:
    explicit CareerVisualResources(
        const CareerRuntimeConfig& config,
        TaskEngine::ActionRegistry actionRegistry = {},
        std::vector<CareerJsonOverride> overrides = {});

    [[nodiscard]] const std::vector<CareerVisualScreenDefinition>& GetScreens() const noexcept
    {
        return m_screens;
    }
    [[nodiscard]] const CareerVisualScreenDefinition* FindScreen(
        const std::string& screenId) const noexcept;
    [[nodiscard]] const CareerVisualActionDefinition* FindAction(
        const std::string& screenId,
        const std::string& semanticId) const noexcept;
    [[nodiscard]] const CareerVisualAssetDefinition* FindAsset(
        const std::string& semanticId) const noexcept;
    // Resolves an authored catalog collection reference such as
    // `career.runtime_frame:debut_race_result_wait` beneath the fixed package root.
    [[nodiscard]] std::optional<CareerVisualAssetDefinition> ResolveCollectionAsset(
        const std::string& semanticId) const noexcept;
    [[nodiscard]] const nlohmann::json* FindRegion(
        const std::string& regionId) const noexcept;
    [[nodiscard]] const TaskEngine::HachimiPipelineTask* FindExecutionTask(
        const std::string& taskName) const noexcept;
    [[nodiscard]] TaskEngine::TaskMatchResult MatchAsset(
        const std::string& semanticId,
        TaskEngine::ITaskExecutionContext& context,
        std::uint64_t requiredFrameId = 0,
        const std::string& algorithm = "MatchTemplate") const;
    [[nodiscard]] TaskEngine::TaskMatchResult MatchExecutionTask(
        const std::string& taskName,
        TaskEngine::ITaskExecutionContext& context,
        std::uint64_t requiredFrameId = 0) const;
    // Finds the fully visible rows of a list screen on the current frame, top to bottom.
    [[nodiscard]] std::vector<TaskEngine::TaskMatchResult> FindRows(
        const CareerVisualRowsDefinition& rows,
        TaskEngine::ITaskExecutionContext& context) const;
    [[nodiscard]] const std::filesystem::path& GetCareerResourceRoot() const noexcept
    {
        return m_careerRoot;
    }
    [[nodiscard]] const std::vector<std::string>& GetLoadDiagnostics() const noexcept
    {
        return m_diagnostics;
    }
    [[nodiscard]] bool IsReady() const noexcept { return m_ready; }
    [[nodiscard]] const std::string& GetScenarioId() const noexcept { return m_scenarioId; }
    // The scenario module and training flow to run: the manifest's
    // "moduleType": "builtin:<id>", inherited along "extends", else the scenario id.
    [[nodiscard]] const std::string& GetModuleId() const noexcept { return m_moduleId; }
    // Scenario ids from the base package to the selected one, e.g. {"ura", "aoharu"}.
    [[nodiscard]] const std::vector<std::string>& GetScenarioChain() const noexcept { return m_scenarioChain; }
    // Shared layout ids the chain composes, in load order, e.g. {"four_button_main"}.
    [[nodiscard]] const std::vector<std::string>& GetLayoutChain() const noexcept { return m_layoutChain; }
    // Which profile file finally defined each screen, in load order.
    [[nodiscard]] const std::vector<std::pair<std::string, std::string>>& GetScreenOrigins() const noexcept
    {
        return m_screenOrigins;
    }
    [[nodiscard]] const std::string& GetResourceVersion() const noexcept { return m_resourceVersion; }
    [[nodiscard]] const nlohmann::json& GetProfileOptions() const noexcept { return m_profileOptions; }
    [[nodiscard]] const nlohmann::json& GetManifestDocument() const noexcept { return m_manifestDocument; }
    [[nodiscard]] const nlohmann::json& GetExecutionDocument() const noexcept { return m_executionDocument; }
    [[nodiscard]] const TaskEngine::HachimiPipelineDefinition& GetExecutionDefinition() const noexcept
    {
        return m_execution;
    }
    [[nodiscard]] const std::vector<std::string>& GetExecutionFragmentPaths() const noexcept
    {
        return m_executionFragmentPaths;
    }
    [[nodiscard]] const std::vector<CareerSourceJsonFile>& GetSourceJsonFiles() const noexcept
    {
        return m_sourceJsonFiles;
    }
    [[nodiscard]] const nlohmann::json* GetScenarioDocument(const std::string& name) const noexcept
    {
        const auto document = m_scenarioDocuments.find(name);
        return document == m_scenarioDocuments.end() ? nullptr : &document->second;
    }

    [[nodiscard]] TaskEngine::TaskGraphRunResult RunAction(
        const std::string& screenId,
        const std::string& semanticId,
        TaskEngine::ITaskExecutionContext& context,
        const TaskEngine::TaskGraphRunOptions& options = {}) const;

    [[nodiscard]] TaskEngine::TaskGraphRunResult RunTask(
        const std::string& taskName,
        TaskEngine::ITaskExecutionContext& context,
        const TaskEngine::TaskGraphRunOptions& options = {}) const;

private:
    void LoadProfiles(const CareerRuntimeConfig& config);
    // False stops loading; per-task resource problems are recorded in `taskErrors`.
    bool LoadExecutionFragment(const std::filesystem::path& executionPath,
        std::unordered_map<std::string, std::string>& taskErrors);
    [[nodiscard]] CareerVisualScreenDefinition ParseScreen(const nlohmann::json& item,
        const std::filesystem::path& profilePath, const std::unordered_map<std::string, std::string>& taskErrors);
    [[nodiscard]] std::optional<std::string> ReadSourceText(const std::filesystem::path& path);
    [[nodiscard]] std::optional<nlohmann::json> ReadSourceJson(const std::filesystem::path& path);

    std::filesystem::path m_careerRoot;
    std::filesystem::path m_resourceRoot;
    std::string m_scenarioId;
    std::string m_moduleId;
    std::vector<std::string> m_scenarioChain;
    std::vector<std::string> m_layoutChain;
    std::vector<std::pair<std::string, std::string>> m_screenOrigins;
    std::string m_resourceVersion;
    std::unordered_map<std::string, std::string> m_sourceOverrides;
    std::unordered_map<std::string, std::size_t> m_sourceFileIndices;
    std::vector<CareerSourceJsonFile> m_sourceJsonFiles;
    nlohmann::json m_manifestDocument = nlohmann::json::object();
    nlohmann::json m_executionDocument = nlohmann::json::object();
    std::vector<std::string> m_executionFragmentPaths;
    nlohmann::json m_profileOptions;
    std::unordered_map<std::string, nlohmann::json> m_scenarioDocuments;
    bool m_ready{false};
    bool m_executionLoaded{false};
    std::vector<CareerVisualScreenDefinition> m_screens;
    CareerCatalog m_catalog;
    std::vector<std::string> m_diagnostics;
    TaskEngine::HachimiPipelineDefinition m_execution;
    TaskEngine::ActionRegistry m_actionRegistry;
};

} // namespace UmaAssistant::Career

namespace UmaAssistant::Career
{

// Runs the same production Career resource parser used by native execution and
// returns an editor-friendly snapshot. Overrides are keyed by absolute UTF-8
// paths and are accepted only beneath resourceRoot.
[[nodiscard]] nlohmann::json InspectCareerPackage(
    const std::filesystem::path& manifestPath,
    const std::filesystem::path& resourceRoot,
    const std::vector<CareerJsonOverride>& overrides = {});

} // namespace UmaAssistant::Career
