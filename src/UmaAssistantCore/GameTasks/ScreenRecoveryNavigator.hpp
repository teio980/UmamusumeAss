#pragma once

#include "Resources/ResourceSnapshot.hpp"
#include "TaskEngine/ITaskExecutionContext.hpp"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace UmaAssistant::GameTasks
{

// One safe control that leaves an unrecognized page without committing to
// anything: Close, Cancel or Back. Confirmation buttons are never rules.
struct ScreenEscapeRule
{
    std::string id;
    std::string kind;
    std::string templatePath; // Relative to the hachimi resource root.
    std::vector<std::array<int, 4>> rois;
    double threshold{0.88};
    double colorThreshold{0.85};
    std::vector<std::string> deniedScenes;
};

struct ScreenRecoveryConfig
{
    int settleMilliseconds{900};
    int stableCheckMilliseconds{600};
    int maxTapsPerRule{2};
    std::string backKeyCode{"KEYCODE_BACK"};
    int maxBackKeyPresses{1};
    std::vector<std::string> backKeyDeniedScenes;
    std::vector<std::string> restartScenes;
    std::vector<ScreenEscapeRule> rules; // Priority order.
};

struct ScreenEscapeMatch
{
    std::string ruleId;
    std::string kind;
    // Reference (900x1600) coordinates bound to the inspected frame.
    TaskEngine::TaskMatchResult match;
};

struct ScreenRecoveryResult
{
    TaskEngine::ScreenRecoveryOutcome outcome{TaskEngine::ScreenRecoveryOutcome::NotAttempted};
    int inputs{0};
    std::vector<std::string> actions;
};

[[nodiscard]] std::filesystem::path ScreenRecoveryDirectory(const std::filesystem::path& resourceRoot);

[[nodiscard]] std::optional<ScreenRecoveryConfig> LoadScreenRecoveryConfig(
    const std::filesystem::path& resourceRoot, std::string& error);

[[nodiscard]] bool IsSceneListed(const std::vector<std::string>& scenes, std::string_view scene);

// Pure frame inspection: no capture and no input. Rules are tried in priority
// order and the first verified control wins.
[[nodiscard]] std::optional<ScreenEscapeMatch> DetectScreenEscape(
    const TaskEngine::TaskFrameSnapshot* frame,
    const Resources::ResourceSnapshot* resources,
    const std::filesystem::path& resourceRoot,
    const ScreenRecoveryConfig& config,
    std::string_view scene,
    const std::unordered_set<std::string>& blockedRules = {});

// Bounded escape loop. Each round captures once, checks the caller's expected
// screen, then sends at most one escape input. Restarting the game is the
// host's decision and is not performed here.
[[nodiscard]] ScreenRecoveryResult RunScreenRecovery(
    TaskEngine::ITaskExecutionContext& context,
    const TaskEngine::ScreenRecoveryRequest& request,
    const ScreenRecoveryConfig& config,
    const Resources::ResourceSnapshot* resources,
    const std::filesystem::path& resourceRoot);

} // namespace UmaAssistant::GameTasks
