#pragma once

// Internal helpers shared by the Career entry flow and its support-deck setup.
#include "CareerEntryFlow.hpp"
#include "Career/CareerCatalog.hpp"
#include "Common/PathEncoding.hpp"
#include "TaskEngine/ITaskExecutionContext.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace UmaAssistant::GameTasks::EntryDetail
{
using Json = nlohmann::json;
constexpr int kReferenceWidth = 900;
constexpr int kReferenceHeight = 1600;

// Entry-flow view of the shared Career catalog, loaded from the fixed package.
struct VisualCatalog
{
    Career::CareerCatalog catalog;
    bool Load(const Career::CareerRuntimeConfig& config) { return catalog.LoadDefault(config.resourceDirectory); }
    std::filesystem::path Asset(std::string_view id) const
    {
        const auto* asset = catalog.FindAsset(std::string(id));
        return asset ? Paths::FromUtf8(asset->path) : std::filesystem::path{};
    }
    double Threshold(std::string_view id, double fallback = 0.78) const
    {
        const auto* asset = catalog.FindAsset(std::string(id));
        return asset ? asset->threshold : fallback;
    }
    std::optional<TaskEngine::TaskRoi> Roi(std::string_view id, bool focused = false) const
    {
        return catalog.RegionRoi(std::string(id), focused);
    }
    std::vector<int> IntArray(std::string_view id, std::string_view key) const
    {
        return catalog.RegionInts(std::string(id), std::string(key));
    }
    Json Metadata(std::string_view id) const
    {
        const auto* region = catalog.FindRegion(std::string(id));
        return region && region->is_object() ? region->value("metadata", Json::object()) : Json::object();
    }
};

inline bool MatchAsset(TaskEngine::ITaskExecutionContext& context, VisualCatalog const& visual,
    std::string_view id, std::string_view region, TaskEngine::TaskMatchResult& match,
    double threshold = -1.0)
{
    auto const path = visual.Asset(id);
    if (path.empty()) return false;
    auto const roi = region.empty() ? std::optional<TaskEngine::TaskRoi>{} : visual.Roi(region);
    if (!region.empty() && !roi) return false;
    context.SetCoordinateReference(kReferenceWidth, kReferenceHeight);
    match = context.MatchTemplateAdvanced(Paths::ToUtf8(path), threshold >= 0.0 ? threshold : visual.Threshold(id),
        roi, "MatchTemplate", kReferenceWidth, kReferenceHeight, {});
    return match.found;
}

inline bool WaitTapAsset(TaskEngine::ITaskExecutionContext& context, VisualCatalog const& visual,
    std::string_view asset, std::string_view region, int timeoutMs = 8000,
    std::string_view logLabel = {})
{
    if (visual.Asset(asset).empty() || (!region.empty() && !visual.Roi(region)))
    {
        context.Log("ERROR", "Career visual catalog is missing control metadata: "
            + std::string(asset) + " / " + std::string(region));
        return false;
    }
    auto const start = std::chrono::steady_clock::now();
    do
    {
        if (context.IsCancelled() || !context.CaptureScreen()) return false;
        TaskEngine::TaskMatchResult match;
        if (MatchAsset(context, visual, asset, region, match))
        {
            auto const tapped = context.TapMatch(match.CenterX(), match.CenterY(), match);
            if (tapped && !logLabel.empty()) context.Log("INFO", std::string(logLabel));
            if (tapped) context.Sleep(350);
            return tapped;
        }
        context.Sleep(200);
    } while (std::chrono::steady_clock::now() - start < std::chrono::milliseconds(timeoutMs));
    context.Log("ERROR", "Career entry could not verify visual control: " + std::string(asset));
    return false;
}

inline bool TapRegion(TaskEngine::ITaskExecutionContext& context, VisualCatalog const& visual,
    std::string_view region)
{
    auto const roi = visual.Roi(region);
    if (!roi || !context.CaptureScreen()) return false;
    context.SetCoordinateReference(kReferenceWidth, kReferenceHeight);
    TaskEngine::TaskMatchResult frame;
    frame.referenceWidth = kReferenceWidth;
    frame.referenceHeight = kReferenceHeight;
    auto const x = roi->x + roi->width / 2;
    auto const y = roi->y + roi->height / 2;
    return context.TapMatch(x, y, frame);
}

inline bool TapOcrDetection(TaskEngine::ITaskExecutionContext& context, TaskEngine::TaskOcrDetection const& detection)
{
    auto const frame = context.GetCurrentFrame();
    if (!frame || frame->width <= 0 || frame->height <= 0) return false;
    TaskEngine::TaskMatchResult match;
    match.found = true;
    match.x = detection.x;
    match.y = detection.y;
    match.width = detection.width;
    match.height = detection.height;
    match.referenceWidth = kReferenceWidth;
    match.referenceHeight = kReferenceHeight;
    match.frameId = frame->frameId;
    match.sessionGeneration = frame->sessionGeneration;
    match.geometryGeneration = frame->geometryGeneration;
    return context.TapMatch(match.CenterX(), match.CenterY(), match);
}

inline bool RunAction(CareerEntryResult& result, Career::CareerVisualResources& resources,
    TaskEngine::ITaskExecutionContext& context, std::string const& screen,
    std::string const& semantic, TaskEngine::TaskGraphRunOptions const& options = {})
{
    if (context.IsCancelled()) { result.cancelled = true; return false; }
    auto const action = resources.RunAction(screen, semantic, context, options);
    if (action.status == TaskEngine::TaskGraphStatus::Cancelled || context.IsCancelled())
    {
        result.cancelled = true;
        return false;
    }
    if (action.status != TaskEngine::TaskGraphStatus::Completed && action.status != TaskEngine::TaskGraphStatus::Success)
    {
        result.error = action.errorMessage.empty() ? "Career action failed: " + screen + "." + semantic : action.errorMessage;
        return false;
    }
    ++result.actionsCompleted;
    return true;
}

// Entry pages that precede Final Confirmation (Home through support selection).
inline bool IsEntryFlowScreen(Career::CareerVisualResources const& resources, std::string const& screenId)
{
    auto const* screen = resources.FindScreen(screenId);
    return screen && screen->flow == "entry" && screen->screenId != "career_final_confirmation";
}

// Every page a resumed Career may already show once entry is complete: runtime
// pages plus the opening setup pages, excluding Home and the entry chain.
inline std::vector<std::string> RuntimeCandidateScreens(Career::CareerVisualResources const& resources)
{
    std::vector<std::string> screens;
    for (auto const& screen : resources.GetScreens())
        if (screen.flow != "entry" && screen.flow != "normal" && screen.flow != "independent"
            && screen.screenId != "home" && screen.screenId != "home_unselected")
            screens.push_back(screen.screenId);
    for (auto const* id : {"career_final_confirmation", "normal_final_confirmation_startup",
        "career_intro_event", "normal_intro_event", "normal_quick_mode_settings", "career_skills"})
        screens.push_back(id);
    return screens;
}

bool ConfigureSupportDeck(Career::CareerRuntimeConfig const& config,
    GameData::CareerSelectionCatalog const& catalogs,
    Career::CareerVisualResources& resources, TaskEngine::ITaskExecutionContext& context,
    CareerEntryResult& result);

} // namespace UmaAssistant::GameTasks::EntryDetail
