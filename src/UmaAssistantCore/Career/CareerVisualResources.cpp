#include "CareerVisualResources.hpp"
#include "Common/Text.hpp"
#include "UmaAssistantCore/Career/CareerCatalog.hpp"

#include "Common/PathEncoding.hpp"
#include "UmaAssistantCore/TaskEngine/HachimiPipelineLoader.hpp"
#include "UmaAssistantCore/TaskEngine/TaskInheritance.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace UmaAssistant::Career
{

namespace
{

using Json = nlohmann::json;

std::string PathKey(const std::filesystem::path& path)
{
    const auto normalized = std::filesystem::absolute(path).lexically_normal().generic_u8string();
    std::string result(reinterpret_cast<const char*>(normalized.data()), normalized.size());
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    return result;
}

std::filesystem::path AbsoluteNormalized(const std::filesystem::path& path)
{
    return std::filesystem::absolute(path).lexically_normal();
}

bool IsWithinPath(const std::filesystem::path& path, const std::filesystem::path& root)
{
    std::error_code canonicalError;
    auto canonicalRoot = std::filesystem::weakly_canonical(root, canonicalError);
    if (canonicalError)
        canonicalRoot = AbsoluteNormalized(root);
    canonicalError.clear();
    auto canonicalPath = std::filesystem::weakly_canonical(path, canonicalError);
    if (canonicalError)
        canonicalPath = AbsoluteNormalized(path);
    const auto pathKey = PathKey(canonicalPath);
    auto rootKey = PathKey(canonicalRoot);
    while (rootKey.size() > 1 && rootKey.back() == '/')
        rootKey.pop_back();
    if (rootKey == "/")
        return !pathKey.empty() && pathKey.front() == '/';
    return pathKey == rootKey
        || (pathKey.size() > rootKey.size()
            && pathKey.compare(0, rootKey.size(), rootKey) == 0
            && pathKey[rootKey.size()] == '/');
}

bool ContainsText(const std::vector<TaskEngine::TaskOcrDetection>& detections, const std::string& expected)
{
    auto normalize = [](const std::string& text) {
        std::string result;
        for (unsigned char c : text)
        {
            if (std::isalnum(c))
                result.push_back(static_cast<char>(std::tolower(c)));
        }
        return result;
    };
    const auto wanted = normalize(expected);
    if (wanted.empty())
        return true;
    for (const auto& detection : detections)
    {
        if (normalize(detection.text).find(wanted) != std::string::npos)
            return true;
    }
    return false;
}

} // namespace

CareerVisualResources::CareerVisualResources(
    const CareerRuntimeConfig& config,
    TaskEngine::ActionRegistry actionRegistry,
    std::vector<CareerJsonOverride> overrides)
    : m_actionRegistry(std::move(actionRegistry))
{
    m_resourceRoot = AbsoluteNormalized(config.resourceDirectory);
    for (auto& entry : overrides)
    {
        if (entry.path.find('\0') != std::string::npos || entry.rawJson.find('\0') != std::string::npos)
            throw std::invalid_argument("Career JSON override path and content must not contain NUL bytes.");
        auto path = Paths::FromUtf8(entry.path);
        if (!path.is_absolute() || !IsWithinPath(path, m_resourceRoot))
            throw std::invalid_argument("Career JSON override path must be absolute and remain inside resourceRoot.");
        const auto key = PathKey(path);
        if (!m_sourceOverrides.emplace(key, std::move(entry.rawJson)).second)
            throw std::invalid_argument("Career JSON override paths must be unique.");
        try
        {
            (void)Json::parse(m_sourceOverrides.at(key));
        }
        catch (const std::exception& exception)
        {
            throw std::invalid_argument(std::string("Career JSON override is invalid JSON: ") + exception.what());
        }
    }
    m_careerRoot = m_resourceRoot / "hachimi" / "career";
    LoadProfiles(config);
}

std::optional<std::string> CareerVisualResources::ReadSourceText(const std::filesystem::path& path)
{
    const auto absolutePath = AbsoluteNormalized(path);
    const auto key = PathKey(absolutePath);
    std::optional<std::string> content;
    if (const auto override = m_sourceOverrides.find(key); override != m_sourceOverrides.end())
    {
        content = override->second;
    }
    else
    {
        try
        {
            std::ifstream file(absolutePath, std::ios::binary);
            if (!file.is_open())
                return std::nullopt;
            content.emplace(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }
        catch (...)
        {
            return std::nullopt;
        }
    }

    const auto position = m_sourceFileIndices.find(key);
    if (position == m_sourceFileIndices.end())
    {
        m_sourceFileIndices.emplace(key, m_sourceJsonFiles.size());
        m_sourceJsonFiles.push_back({Paths::ToUtf8(absolutePath), *content});
    }
    else
    {
        m_sourceJsonFiles[position->second].rawJson = *content;
    }
    return content;
}

std::optional<nlohmann::json> CareerVisualResources::ReadSourceJson(const std::filesystem::path& path)
{
    const auto content = ReadSourceText(path);
    if (!content)
        return std::nullopt;
    try
    {
        return Json::parse(*content);
    }
    catch (...)
    {
        return std::nullopt;
    }
}

const CareerVisualScreenDefinition* CareerVisualResources::FindScreen(
    const std::string& screenId) const noexcept
{
    auto it = std::find_if(m_screens.begin(), m_screens.end(), [&](const auto& screen) {
        return Text::ToLower(screen.screenId) == Text::ToLower(screenId);
    });
    return it == m_screens.end() ? nullptr : &*it;
}

const CareerVisualActionDefinition* CareerVisualResources::FindAction(
    const std::string& screenId,
    const std::string& semanticId) const noexcept
{
    const auto* screen = FindScreen(screenId);
    if (!screen)
        return nullptr;
    auto it = screen->actions.find(Text::ToLower(semanticId));
    return it == screen->actions.end() ? nullptr : &it->second;
}

const CareerVisualAssetDefinition* CareerVisualResources::FindAsset(
    const std::string& semanticId) const noexcept
{
    return m_catalog.FindAsset(semanticId);
}

std::optional<CareerVisualAssetDefinition> CareerVisualResources::ResolveCollectionAsset(
    const std::string& semanticId) const noexcept
{
    try
    {
        const auto separator = semanticId.find(':');
        if (separator == std::string::npos || separator == 0 || separator + 1 >= semanticId.size())
            return std::nullopt;
        const auto collectionId = semanticId.substr(0, separator);
        const auto itemName = semanticId.substr(separator + 1);
        if (itemName.find_first_of("/\\:") != std::string::npos || itemName == "." || itemName == "..")
            return std::nullopt;
        const auto* collection = m_catalog.FindCollection(collectionId);
        if (!collection)
            return std::nullopt;
        const auto& definition = *collection;
        if (!definition.contains("root") || !definition["root"].is_string()
            || !definition.contains("pattern") || !definition["pattern"].is_string())
            return std::nullopt;

        const auto resolvePattern = [&](const std::string& pattern) -> std::optional<std::filesystem::path> {
            const auto open = pattern.find('{');
            const auto close = open == std::string::npos ? std::string::npos : pattern.find('}', open + 1);
            if (open == std::string::npos || close == std::string::npos)
                return std::nullopt;
            auto relative = pattern;
            relative.replace(open, close - open + 1, itemName);
            auto combined = (std::filesystem::path(definition["root"].get<std::string>()) / relative).generic_string();
            auto resolved = ResolveInsideRoot(m_resourceRoot, m_catalog.Directory(), combined);
            if (resolved.empty() || !std::filesystem::is_regular_file(resolved))
                return std::nullopt;
            return resolved;
        };

        const auto primaryPattern = definition["pattern"].get<std::string>();
        const auto path = resolvePattern(primaryPattern);
        if (!path)
            return std::nullopt;
        CareerVisualAssetDefinition asset;
        asset.semanticId = semanticId;
        asset.path = Paths::ToUtf8(*path);
        return asset;
    }
    catch (...)
    {
        return std::nullopt;
    }
}

const nlohmann::json* CareerVisualResources::FindRegion(const std::string& regionId) const noexcept
{
    return m_catalog.FindRegion(regionId);
}

const TaskEngine::HachimiPipelineTask* CareerVisualResources::FindExecutionTask(
    const std::string& taskName) const noexcept
{
    return m_execution.TryGetTask(taskName);
}

TaskEngine::TaskMatchResult CareerVisualResources::MatchAsset(
    const std::string& semanticId,
    TaskEngine::ITaskExecutionContext& context,
    std::uint64_t requiredFrameId,
    const std::string& algorithm) const
{
    const auto* asset = FindAsset(semanticId);
    if (!asset)
        return {};
    const auto frame = context.GetCurrentFrame();
    if (requiredFrameId != 0 && frame && frame->frameId != 0 && frame->frameId != requiredFrameId)
        return {};
    auto match = context.MatchTemplateAdvanced(
        asset->path, asset->threshold, asset->roi, algorithm, kReferenceWidth, kReferenceHeight, {});
    if (requiredFrameId != 0 && match.frameId != 0 && match.frameId != requiredFrameId)
        return {};
    return match;
}

std::vector<TaskEngine::TaskMatchResult> CareerVisualResources::FindRows(
    const CareerVisualRowsDefinition& rows, TaskEngine::ITaskExecutionContext& context) const
{
    const auto match = [&](const TaskEngine::TaskRoi& roi) {
        return context.MatchTemplateAdvanced(rows.anchor.path, rows.anchor.threshold, roi,
            rows.anchor.algorithm, 900, 1600, {});
    };
    const auto& area = *rows.anchor.roi;
    std::vector<TaskEngine::TaskMatchResult> found;
    const auto best = match(area);
    if (!best.found) return found;
    found.push_back(best);
    // The other rows sit whole pitches away from the best one.
    constexpr int slack = 8;
    for (const int direction : {-1, 1})
        for (int y = best.y + direction * rows.pitch;
            y >= area.y && y + best.height <= area.y + area.height; y += direction * rows.pitch)
        {
            const int top = (std::max)(area.y, y - slack);
            const int bottom = (std::min)(area.y + area.height, y + best.height + slack);
            const auto row = match(TaskEngine::TaskRoi{area.x, top, area.width, bottom - top});
            if (!row.found) break;
            found.push_back(row);
        }
    std::sort(found.begin(), found.end(), [](const auto& left, const auto& right) { return left.y < right.y; });
    return found;
}

TaskEngine::TaskMatchResult CareerVisualResources::MatchExecutionTask(
    const std::string& taskName,
    TaskEngine::ITaskExecutionContext& context,
    std::uint64_t requiredFrameId) const
{
    const auto* task = FindExecutionTask(taskName);
    if (!task || !task->templatePath || task->templatePath->empty())
        return {};
    const auto frame = context.GetCurrentFrame();
    if (requiredFrameId != 0 && frame && frame->frameId != 0 && frame->frameId != requiredFrameId)
        return {};
    TaskEngine::TaskRoi roi{};
    if (task->roi && task->roi->size() >= 4)
    {
        roi.x = (*task->roi)[0];
        roi.y = (*task->roi)[1];
        roi.width = (*task->roi)[2];
        roi.height = (*task->roi)[3];
    }
    auto match = context.MatchTemplateAdvanced(
        *task->templatePath,
        task->templateThreshold,
        roi,
        task->algorithm.empty() ? "MatchTemplate" : task->algorithm,
        task->referenceWidth,
        task->referenceHeight,
        task->scaleCandidates);
    if (requiredFrameId != 0 && match.frameId != 0 && match.frameId != requiredFrameId)
        return {};
    return match;
}

TaskEngine::TaskGraphRunResult CareerVisualResources::RunTask(
    const std::string& taskName,
    TaskEngine::ITaskExecutionContext& context,
    const TaskEngine::TaskGraphRunOptions& options) const
{
    TaskEngine::TaskGraphRunResult failed;
    failed.status = TaskEngine::TaskGraphStatus::Failed;
    if (!m_ready || !m_executionLoaded)
    {
        failed.errorMessage = "Career execution definitions are unavailable.";
        return failed;
    }

    TaskEngine::TaskGraphRunner runner(m_actionRegistry);
    return runner.Run(m_execution, taskName, context, options);
}

TaskEngine::TaskGraphRunResult CareerVisualResources::RunAction(
    const std::string& screenId,
    const std::string& semanticId,
    TaskEngine::ITaskExecutionContext& context,
    const TaskEngine::TaskGraphRunOptions& options) const
{
    TaskEngine::TaskGraphRunResult failed;
    failed.status = TaskEngine::TaskGraphStatus::Failed;
    const auto* screen = FindScreen(screenId);
    const auto* action = FindAction(screenId, semanticId);
    if (!m_ready || !screen || !action)
    {
        failed.errorMessage = "Career visual action is not registered: " + screenId + "." + semanticId;
        return failed;
    }
    if (!action->valid)
    {
        failed.errorMessage = action->error.empty()
            ? "Career visual action resource is invalid: " + screenId + "." + semanticId
            : action->error;
        return failed;
    }
    return RunTask(action->taskName, context, options);
}

bool CareerVisualResources::LoadExecutionFragment(const std::filesystem::path& executionPath,
    std::unordered_map<std::string, std::string>& taskErrors)
{
    const auto& resourceRoot = m_resourceRoot;
    auto fragmentContent = ReadSourceText(executionPath);
    // "overrides" is a Career patch key, not part of the shared pipeline
    // schema, so it is taken out before the generic loader sees the fragment.
    Json patchOverrides;
    if (fragmentContent)
    {
        try
        {
            auto raw = Json::parse(*fragmentContent);
            if (raw.is_object() && raw.contains("overrides"))
            {
                patchOverrides = raw["overrides"];
                raw.erase("overrides");
                fragmentContent = raw.dump();
            }
        }
        catch (const std::exception&)
        {
            // The loader below reports the malformed fragment.
        }
    }
    auto fragment = fragmentContent
        ? TaskEngine::HachimiPipelineLoader::LoadFromJsonString(
            *fragmentContent, Paths::ToUtf8(executionPath.parent_path()))
        : std::nullopt;
    if (!fragment)
    {
        m_diagnostics.push_back("Could not load career execution fragment: " + Paths::ToUtf8(executionPath));
        return false;
    }
    Json fragmentDocument;
    try
    {
        fragmentDocument = Json::parse(*fragmentContent);
        TaskEngine::ResolveTaskInheritance(fragmentDocument);
    }
    catch (const std::exception& exception)
    {
        m_diagnostics.push_back("Could not parse career execution fragment "
            + Paths::ToUtf8(executionPath) + ": " + exception.what());
        return false;
    }
    m_executionFragmentPaths.push_back(Paths::ToUtf8(executionPath));
    if (m_execution.taskOrder.empty())
    {
        m_execution.name = fragment->name;
        m_execution.schemaVersion = fragment->schemaVersion;
        m_execution.start = fragment->start;
        m_execution.description = fragment->description;
        m_execution.referenceWidth = fragment->referenceWidth;
        m_execution.referenceHeight = fragment->referenceHeight;
        m_execution.timing = fragment->timing;
        // Career graphs never recover by default. Tasks that opt in with
        // "recover": true use the Career safety scene: no Back key and no
        // game restart, only the shared Cancel/Close/Skip/Back controls.
        m_execution.recovery.enabled = false;
        m_execution.recovery.scene = "career";
        m_executionDocument = fragmentDocument;
        m_executionDocument["tasks"] = Json::object();
    }
    else if (m_execution.referenceWidth != fragment->referenceWidth
        || m_execution.referenceHeight != fragment->referenceHeight)
    {
        m_diagnostics.push_back("Career execution fragments use different reference resolutions.");
        return false;
    }

    // A scenario patch fragment replaces a base task only when it lists the
    // task name in "overrides"; any other name collision stays an error.
    std::set<std::string> overrides;
    if (!patchOverrides.is_null())
    {
        const auto* list = &patchOverrides;
        if (!list->is_array())
        {
            m_diagnostics.push_back("Career execution fragment overrides must be an array of task names: "
                + Paths::ToUtf8(executionPath));
            return false;
        }
        for (const auto& name : *list)
        {
            if (!name.is_string() || m_execution.tasks.find(name.get<std::string>()) == m_execution.tasks.end())
            {
                m_diagnostics.push_back("Career execution fragment overrides a task the base does not define: "
                    + (name.is_string() ? name.get<std::string>() : name.dump()));
                return false;
            }
            if (!fragmentDocument["tasks"].contains(name.get<std::string>()))
            {
                m_diagnostics.push_back("Career execution fragment lists '" + name.get<std::string>()
                    + "' in overrides but does not define it.");
                return false;
            }
            overrides.insert(name.get<std::string>());
        }
    }

    const auto sourceDirectory = Paths::FromUtf8(fragment->baseDirectory);
    for (const auto& taskName : fragment->taskOrder)
    {
        auto taskPosition = fragment->tasks.find(taskName);
        if (taskPosition == fragment->tasks.end())
            continue;
        auto& task = taskPosition->second;
        // An overriding task is checked on its own; drop the base task's problems.
        if (overrides.contains(taskName))
            taskErrors.erase(Text::ToLower(taskName));
        auto rebase = [&](std::string& path, const std::string& label) {
            if (path.empty())
                return;
            auto resolved = Paths::FromUtf8(path);
            if (resolved.is_relative())
                resolved = sourceDirectory / resolved;
            resolved = std::filesystem::absolute(resolved).lexically_normal();
            const auto relative = resolved.lexically_relative(resourceRoot);
            if (relative.empty() || *relative.begin() == "..")
            {
                taskErrors[Text::ToLower(taskName)] = "Resource path escapes the configured resource root for task "
                    + taskName + " (" + label + "): " + path;
                return;
            }
            if (!std::filesystem::exists(resolved))
                taskErrors[Text::ToLower(taskName)] = "Resource file is missing for task " + taskName + ": "
                    + Paths::ToUtf8(resolved);
            path = Paths::ToUtf8(resolved);
        };
        if (task.templatePath)
            rebase(*task.templatePath, "template");
        for (auto& transitionTemplate : task.transitionTemplates)
            rebase(transitionTemplate, "transition template");
        if (task.pipeline)
        {
            auto resolved = Paths::FromUtf8(*task.pipeline);
            if (resolved.is_relative())
                resolved = sourceDirectory / resolved;
            *task.pipeline = Paths::ToUtf8(std::filesystem::absolute(resolved).lexically_normal());
        }

        if (m_execution.tasks.find(taskName) != m_execution.tasks.end())
        {
            if (!overrides.contains(taskName))
            {
                m_diagnostics.push_back("Duplicate task name across career execution fragments: " + taskName);
                return false;
            }
            m_execution.tasks.erase(taskName);
        }
        else
        {
            m_execution.taskOrder.push_back(taskName);
        }
        m_execution.tasks.emplace(taskName, task);

        Json projectedTask = fragmentDocument["tasks"].value(taskName, Json::object());
        if (!projectedTask.is_object())
        {
            m_diagnostics.push_back("Career execution task must be an object: " + taskName);
            return false;
        }
        if (task.templatePath)
            projectedTask["template"] = *task.templatePath;
        else
            projectedTask.erase("template");
        projectedTask["transitionTemplates"] = task.transitionTemplates;
        if (task.pipeline)
            projectedTask["pipeline"] = *task.pipeline;
        else
            projectedTask.erase("pipeline");
        projectedTask["referenceWidth"] = task.referenceWidth;
        projectedTask["referenceHeight"] = task.referenceHeight;
        m_executionDocument["tasks"][taskName] = std::move(projectedTask);
    }
    return true;
}

CareerVisualScreenDefinition CareerVisualResources::ParseScreen(const nlohmann::json& item,
    const std::filesystem::path& profilePath, const std::unordered_map<std::string, std::string>& taskErrors)
{
    const auto& resourceRoot = m_resourceRoot;
    const auto profileDirectory = profilePath.parent_path();
    CareerVisualScreenDefinition screen;
    screen.screenId = item["screenId"].get<std::string>();
    screen.flow = item.value("flow", std::string{});
    screen.interrupt = item.value("interrupt", false);
    screen.appearsWith = item.value("appearsWith", std::vector<std::string>{});
    if (screen.interrupt && screen.appearsWith.empty())
        screen.appearsWith = {"career_main"};
    screen.next = item.value("next", std::vector<std::string>{});
    screen.profilePath = profilePath;

    const auto recognition = item.value("recognition", Json::object());
    if (recognition.is_object())
    {
        screen.priority = recognition.value("priority", 0);
        screen.verifyRequiredText = recognition.value("verifyRequiredText", false);
        if (recognition.contains("stateSignatureRoi"))
            screen.stateSignatureRoi = ParseRoi(recognition["stateSignatureRoi"]);
        if (recognition.contains("requiredText") && recognition["requiredText"].is_array())
        {
            for (const auto& text : recognition["requiredText"])
            {
                if (text.is_string())
                    screen.requiredText.push_back(text.get<std::string>());
            }
        }

        std::vector<std::string> relativeTemplates;
        if (recognition.contains("template") && recognition["template"].is_string())
            relativeTemplates.push_back(recognition["template"].get<std::string>());
        if (recognition.contains("templates") && recognition["templates"].is_array())
        {
            for (const auto& path : recognition["templates"])
            {
                if (path.is_string())
                    relativeTemplates.push_back(path.get<std::string>());
            }
        }

        const auto roi = recognition.contains("roi") ? ParseRoi(recognition["roi"]) : std::nullopt;
        std::string algorithm = "MatchTemplate";
        if (recognition.value("matchColorText", false))
            algorithm = "MatchTemplateColorText";
        else if (recognition.value("matchColor", false))
            algorithm = "MatchTemplateColor";
        for (const auto& relativeTemplate : relativeTemplates)
        {
            CareerTemplateDefinition templ;
            const auto resolved = ResolveInsideRoot(resourceRoot, profileDirectory, relativeTemplate);
            if (resolved.empty())
            {
                m_diagnostics.push_back(screen.screenId + ": template escapes fixed career resource root: "
                    + relativeTemplate);
                continue;
            }
            templ.path = Paths::ToUtf8(resolved);
            templ.threshold = recognition.value("templThreshold", templ.threshold);
            templ.roi = roi;
            templ.algorithm = algorithm;
            templ.requiresAlphaMatching = recognition.value("matchAlphaTemplate", false);
            if (!std::filesystem::exists(resolved))
            {
                m_diagnostics.push_back(screen.screenId + ": missing template: " + templ.path);
                continue;
            }
            screen.templates.push_back(std::move(templ));
        }

        std::vector<std::string> requiredTemplatePaths;
        if (recognition.contains("requiredTemplate") && recognition["requiredTemplate"].is_string())
            requiredTemplatePaths.push_back(recognition["requiredTemplate"].get<std::string>());
        if (recognition.contains("requiredTemplates") && recognition["requiredTemplates"].is_array())
        {
            for (const auto& path : recognition["requiredTemplates"])
            {
                if (path.is_string())
                    requiredTemplatePaths.push_back(path.get<std::string>());
            }
        }
        const auto requiredRoi = recognition.contains("requiredTemplateRoi")
            ? ParseRoi(recognition["requiredTemplateRoi"])
            : std::nullopt;
        for (const auto& requiredPath : requiredTemplatePaths)
        {
            CareerTemplateDefinition required;
            const auto resolved = ResolveInsideRoot(resourceRoot, profileDirectory, requiredPath);
            if (resolved.empty())
            {
                m_diagnostics.push_back(screen.screenId + ": required template escapes configured resource root: "
                    + requiredPath);
                continue;
            }
            required.path = Paths::ToUtf8(resolved);
            required.threshold = recognition.value("requiredTemplateThreshold", required.threshold);
            required.roi = requiredRoi;
            required.algorithm = recognition.value("requiredTemplateMatchColor", false)
                ? "MatchTemplateColor" : algorithm;
            required.requiresAlphaMatching = recognition.value("requiredTemplateMatchAlphaTemplate", false);
            if (!std::filesystem::exists(resolved))
            {
                m_diagnostics.push_back(screen.screenId + ": missing required template: " + required.path);
                continue;
            }
            screen.requiredTemplates.push_back(std::move(required));
        }
    }

    const auto parseRegions = [&](const Json& owner, std::vector<CareerOcrRegionDefinition>& regions) {
        if (!owner.contains("ocrRegions") || !owner["ocrRegions"].is_array()) return;
        for (const auto& region : owner["ocrRegions"])
        {
            if (!region.is_object() || !region.contains("semanticId")
                || !region["semanticId"].is_string() || !region.contains("bounds"))
                continue;
            const auto bounds = region["bounds"];
            if (!bounds.is_object())
                continue;
            try
            {
                CareerOcrRegionDefinition definition{
                    region["semanticId"].get<std::string>(),
                    TaskEngine::TaskRoi{
                        bounds.at("x").get<int>(), bounds.at("y").get<int>(),
                        bounds.at("width").get<int>(), bounds.at("height").get<int>()},
                    region.contains("numericRoi") ? ParseRoi(region["numericRoi"]) : std::nullopt,
                    region.contains("glyphRedMinimum")
                        ? std::optional<int>(region["glyphRedMinimum"].get<int>()) : std::nullopt,
                    region.value("zeroText", std::vector<std::string>{})};
                if (region.contains("colorMin")) definition.colorMin = region["colorMin"].get<std::array<int, 3>>();
                if (region.contains("colorMax")) definition.colorMax = region["colorMax"].get<std::array<int, 3>>();
                definition.hasColorRange = region.contains("colorMin") || region.contains("colorMax");
                definition.minRatio = region.value("minRatio", 0.0);
                regions.push_back(std::move(definition));
            }
            catch (...)
            {
                m_diagnostics.push_back(screen.screenId + ": malformed OCR region in profile");
            }
        }
    };
    parseRegions(item, screen.ocrRegions);

    if (item.contains("rows"))
    {
        try
        {
            const auto& source = item["rows"];
            CareerVisualRowsDefinition rows;
            const auto resolved = ResolveInsideRoot(resourceRoot, profileDirectory, source.at("template").get<std::string>());
            if (resolved.empty() || !std::filesystem::exists(resolved))
                throw std::runtime_error("missing row template");
            rows.anchor.path = Paths::ToUtf8(resolved);
            rows.anchor.threshold = source.value("templThreshold", rows.anchor.threshold);
            rows.anchor.roi = ParseRoi(source.at("roi"));
            rows.anchorY = source.at("anchorY").get<int>();
            rows.pitch = source.at("pitch").get<int>();
            if (!rows.anchor.roi || rows.pitch <= 0) throw std::runtime_error("invalid row geometry");
            parseRegions(source, rows.ocrRegions);
            for (const auto& action : source.value("actions", Json::array()))
            {
                const auto point = action.at("point").get<std::array<int, 2>>();
                rows.actions.push_back({action.at("semanticId").get<std::string>(), point[0], point[1]});
            }
            screen.rows = std::move(rows);
        }
        catch (const std::exception& error)
        {
            m_diagnostics.push_back(screen.screenId + ": malformed rows in profile: " + error.what());
        }
    }

    if (item.contains("observations") && item["observations"].is_object()
        && item["observations"].contains("energyBar"))
    {
        const auto bar = item["observations"]["energyBar"];
        if (bar.is_object() && bar.contains("roi") && bar["roi"].is_array())
        {
            CareerEnergyBarDefinition energy;
            energy.roi = bar["roi"].get<std::vector<int>>();
            if (bar.contains("innerInset") && bar["innerInset"].is_array())
                energy.innerInset = bar["innerInset"].get<std::vector<int>>();
            energy.minimumConfidence = bar.value("minimumConfidence", 0.7);
            energy.fillSaturationMin = bar.value("fillSaturationMin", 0.18);
            energy.fillValueMin = bar.value("fillValueMin", 0.18);
            energy.columnMatchRatio = bar.value("columnMatchRatio", 0.55);
            screen.energyBar = std::move(energy);
        }
    }

    if (item.contains("actions") && item["actions"].is_array())
    {
        for (const auto& actionJson : item["actions"])
        {
            if (!actionJson.is_object() || !actionJson.contains("semanticId")
                || !actionJson.contains("task") || !actionJson["semanticId"].is_string()
                || !actionJson["task"].is_string())
                continue;
            CareerVisualActionDefinition action;
            action.semanticId = actionJson["semanticId"].get<std::string>();
            action.taskName = actionJson["task"].get<std::string>();
            action.staysOnScreen = actionJson.value("staysOnScreen", false);
            action.valid = m_executionLoaded && m_execution.TryGetTask(action.taskName) != nullptr;
            if (!action.valid)
            {
                action.error = "Action task is missing from the composed career execution graph: "
                    + action.taskName;
            }
            else if (const auto error = taskErrors.find(Text::ToLower(action.taskName)); error != taskErrors.end())
            {
                action.valid = false;
                action.error = error->second;
            }
            screen.actions.emplace(Text::ToLower(action.semanticId), std::move(action));
        }
    }
    return screen;
}

namespace
{

// One manifest in a scenario's extends chain, or a shared layout it lists.
struct ManifestLayer
{
    std::filesystem::path path;
    Json document;
    // The scenario id, or the layout id for a layout layer.
    std::string scenarioId;
    bool isLayout = false;
};

// A screen as authored, kept raw until every patch has been applied.
struct RawScreen
{
    Json item;
    std::filesystem::path profilePath;
};

constexpr std::size_t kMaxManifestChain = 4;

// Patch operations that add or replace entries of a base screen's list by
// semanticId. Neither list holds paths, so nothing needs rebasing.
struct ScreenListExtension
{
    const char* key;
    const char* list;
};
constexpr std::array<ScreenListExtension, 2> kScreenListExtensions{{
    {"extendActions", "actions"},
    {"extendOcrRegions", "ocrRegions"},
}};

// Profile keys that describe screens or patches; every other key is a profile option.
constexpr std::array<std::string_view, 6> kReservedProfileKeys{
    "screens", "overrides", "removes", "extendActions", "extendOcrRegions", "extendTemplates"};

// Scenario documents a manifest layer may declare. Documents with an item list
// merge by id; the definition (no list) is applied as a JSON merge patch.
struct ScenarioDocumentKind
{
    const char* name;
    const char* items;
    const char* idKey;
};
constexpr std::array<ScenarioDocumentKind, 4> kScenarioDocuments{{
    {"definition", nullptr, nullptr},
    {"objectives", "objectives", "objectiveId"},
    {"races", "races", "raceId"},
    {"events", "events", "eventId"},
}};

// Applies one patch layer to a composed item-list document: "removes" drops
// base items, a patch item replaces the base item with the same id in place,
// and new ids are appended. Other top-level keys take the patch value.
// Returns an error message, or an empty string on success.
std::string MergeScenarioItems(Json& composed, const Json& patch, const char* itemsKey, const char* idKey)
{
    auto& items = composed[itemsKey];
    if (!items.is_array()) items = Json::array();
    const auto idOf = [idKey](const Json& item) {
        return item.is_object() && item.contains(idKey) && (*item.find(idKey)).is_string()
            ? (*item.find(idKey)).get<std::string>() : std::string{};
    };
    const auto find = [&](const std::string& id) {
        return std::find_if(items.begin(), items.end(), [&](const Json& item) { return idOf(item) == id; });
    };

    const auto removes = patch.value("removes", Json::array());
    if (!removes.is_array()) return "has a non-array removes list.";
    for (const auto& id : removes)
    {
        const auto found = id.is_string() ? find(id.get<std::string>()) : items.end();
        if (found == items.end()) return "removes an item the base does not define: " + id.dump();
        items.erase(found);
    }

    const auto additions = patch.value(itemsKey, Json::array());
    if (!additions.is_array()) return std::string("has a non-array ") + itemsKey + " list.";
    for (const auto& item : additions)
    {
        const auto id = idOf(item);
        if (id.empty()) return std::string("has an item without a string ") + idKey + ": " + item.dump();
        if (const auto found = find(id); found != items.end()) *found = item;
        else items.push_back(item);
    }

    for (auto entry = patch.begin(); entry != patch.end(); ++entry)
        if (entry.key() != itemsKey && entry.key() != "removes")
            composed[entry.key()] = entry.value();
    return {};
}

std::set<std::string> ReadIdList(const Json& document, const char* key, bool& valid)
{
    std::set<std::string> ids;
    const auto list = document.find(key);
    if (list == document.end()) return ids;
    if (!list->is_array()) { valid = false; return ids; }
    for (const auto& id : *list)
    {
        if (!id.is_string()) { valid = false; return ids; }
        ids.insert(id.get<std::string>());
    }
    return ids;
}

} // namespace

void CareerVisualResources::LoadProfiles(const CareerRuntimeConfig& config)
{
    const auto resourceRoot = m_resourceRoot;
    auto manifestPath = config.manifestPath.empty()
        ? (resourceRoot / "hachimi" / "ura" / "manifest.json")
        : Paths::FromUtf8(config.manifestPath);
    if (manifestPath.is_relative())
        manifestPath = resourceRoot / manifestPath;
    manifestPath = std::filesystem::absolute(manifestPath).lexically_normal();

    // Follow "extends" from the selected scenario back to its base package.
    std::vector<ManifestLayer> layers;
    std::set<std::string> visited;
    for (auto current = manifestPath;;)
    {
        if (!visited.insert(PathKey(current)).second)
        {
            m_diagnostics.push_back("Career manifest extends chain has a cycle at " + Paths::ToUtf8(current));
            return;
        }
        if (layers.size() >= kMaxManifestChain)
        {
            m_diagnostics.push_back("Career manifest extends chain is deeper than "
                + std::to_string(kMaxManifestChain) + " packages.");
            return;
        }
        const auto document = ReadSourceJson(current);
        if (!document || !document->is_object() || document->value("schemaVersion", 0) != 2
            || !document->contains("scenarioId") || !(*document)["scenarioId"].is_string())
        {
            m_diagnostics.push_back("Career manifest is missing, not schema v2, or malformed: "
                + Paths::ToUtf8(current));
            return;
        }
        auto scenarioId = (*document)["scenarioId"].get<std::string>();
        if (scenarioId.empty())
        {
            m_diagnostics.push_back("Career manifest has an empty scenarioId.");
            return;
        }
        layers.push_back({current, *document, std::move(scenarioId)});
        const auto extends = document->find("extends");
        if (extends == document->end()) break;
        const auto base = extends->is_string()
            ? ResolveInsideRoot(resourceRoot, current.parent_path(), extends->get<std::string>())
            : std::filesystem::path{};
        if (base.empty())
        {
            m_diagnostics.push_back("Career manifest extends must name a manifest inside the resource root: "
                + Paths::ToUtf8(current));
            return;
        }
        current = base;
    }
    std::reverse(layers.begin(), layers.end());

    // A scenario patch may list shared layouts ("layouts"): screen, execution
    // and catalog patches that several scenarios with the same screen layout
    // use. Each layout composes as its own patch layer directly below the
    // scenario that lists it, so the scenario's own patches still apply on top.
    {
        std::vector<ManifestLayer> expanded;
        std::set<std::string> seenLayouts;
        for (std::size_t index = 0; index < layers.size(); ++index)
        {
            const auto& layer = layers[index];
            if (const auto list = layer.document.find("layouts"); list != layer.document.end())
            {
                if (index == 0 || !list->is_array())
                {
                    m_diagnostics.push_back("Career manifest layouts must be an array in a scenario patch: "
                        + Paths::ToUtf8(layer.path));
                    return;
                }
                for (const auto& reference : *list)
                {
                    const auto path = reference.is_string()
                        ? ResolveInsideRoot(resourceRoot, layer.path.parent_path(), reference.get<std::string>())
                        : std::filesystem::path{};
                    if (path.empty())
                    {
                        m_diagnostics.push_back("Career manifest layout must name a file inside the resource root: "
                            + reference.dump());
                        return;
                    }
                    if (!seenLayouts.insert(PathKey(path)).second)
                    {
                        m_diagnostics.push_back("Career layout is listed more than once: " + Paths::ToUtf8(path));
                        return;
                    }
                    const auto document = ReadSourceJson(path);
                    if (!document || !document->is_object() || document->value("schemaVersion", 0) != 1
                        || !document->contains("layoutId") || !(*document)["layoutId"].is_string()
                        || (*document)["layoutId"].get<std::string>().empty())
                    {
                        m_diagnostics.push_back("Career layout is missing, not schema v1, or has no layoutId: "
                            + Paths::ToUtf8(path));
                        return;
                    }
                    for (const auto* key : {"scenarioId", "extends", "layouts", "moduleType", "dataVersion",
                             "definition", "objectives", "races", "events"})
                        if (document->contains(key))
                        {
                            m_diagnostics.push_back(std::string("Career layout may only declare screens, execution "
                                "and resourceCatalog, not ") + key + ": " + Paths::ToUtf8(path));
                            return;
                        }
                    expanded.push_back({path, *document, (*document)["layoutId"].get<std::string>(), true});
                }
            }
            expanded.push_back(layer);
        }
        layers = std::move(expanded);
    }

    const auto& baseLayer = layers.front();
    const auto& leafLayer = layers.back();

    // The base package carries the complete flow; patches may omit any list.
    const auto& base = baseLayer.document;
    if (!base.contains("screens") || !base["screens"].is_array()
        || !base.contains("execution") || !base["execution"].is_array()
        || !base.contains("resourceCatalog") || !base["resourceCatalog"].is_string())
    {
        m_diagnostics.push_back("Career manifest is missing, not schema v2, or malformed: "
            + Paths::ToUtf8(baseLayer.path));
        return;
    }
    for (const auto& layer : layers)
        for (const auto* key : {"screens", "execution"})
            if (layer.document.contains(key) && !layer.document[key].is_array())
            {
                m_diagnostics.push_back(std::string("Career manifest ") + key + " must be an array: "
                    + Paths::ToUtf8(layer.path));
                return;
            }

    m_manifestDocument = leafLayer.document;
    m_scenarioId = leafLayer.scenarioId;
    for (const auto& layer : layers)
        (layer.isLayout ? m_layoutChain : m_scenarioChain).push_back(layer.scenarioId);
    // The nearest layer that declares a value wins.
    auto nearest = [&](const char* key) -> const Json* {
        for (auto layer = layers.rbegin(); layer != layers.rend(); ++layer)
            if (const auto found = layer->document.find(key); found != layer->document.end())
                return &*found;
        return nullptr;
    };
    if (const auto* version = nearest("dataVersion"); version && version->is_string())
        m_resourceVersion = version->get<std::string>();
    m_moduleId = m_scenarioId;
    if (const auto* moduleType = nearest("moduleType"))
    {
        const std::string prefix = "builtin:";
        const auto value = moduleType->is_string() ? moduleType->get<std::string>() : std::string{};
        if (value.size() <= prefix.size() || value.compare(0, prefix.size(), prefix) != 0)
        {
            m_diagnostics.push_back("Career manifest moduleType must be builtin:<moduleId>: " + moduleType->dump());
            return;
        }
        m_moduleId = value.substr(prefix.size());
    }

    // Scenario documents compose from base to leaf. The definition is a JSON
    // merge patch; the item lists merge by id (see MergeScenarioItems).
    for (const auto& [name, items, idKey] : kScenarioDocuments)
    {
        std::optional<Json> composed;
        for (const auto& layer : layers)
        {
            const auto reference = layer.document.find(name);
            if (reference == layer.document.end()) continue;
            if (!reference->is_string())
            {
                m_diagnostics.push_back(std::string("Career scenario document reference is invalid: ") + name);
                return;
            }
            const auto path = ResolveInsideRoot(resourceRoot, layer.path.parent_path(), reference->get<std::string>());
            const auto document = path.empty() ? std::optional<Json>{} : ReadSourceJson(path);
            if (!document || !document->is_object()
                || document->value("scenarioId", std::string{}) != layer.scenarioId)
            {
                m_diagnostics.push_back(std::string("Career scenario document is missing or mismatched: ") + name);
                return;
            }
            if (!composed)
            {
                if (document->contains("removes"))
                {
                    m_diagnostics.push_back(std::string("Career scenario document removes items but has no base: ") + name);
                    return;
                }
                composed = *document;
            }
            else if (!items)
                composed->merge_patch(*document);
            else if (const auto error = MergeScenarioItems(*composed, *document, items, idKey); !error.empty())
            {
                m_diagnostics.push_back("Career scenario " + std::string(name) + " patch " + error);
                return;
            }
        }
        if (composed)
            m_scenarioDocuments.emplace(name, std::move(*composed));
    }

    for (const auto& layer : layers)
    {
        const auto reference = layer.document.find("resourceCatalog");
        if (reference == layer.document.end()) continue;
        const auto catalogPath = reference->is_string()
            ? ResolveInsideRoot(resourceRoot, layer.path.parent_path(), reference->get<std::string>())
            : std::filesystem::path{};
        if (catalogPath.empty())
        {
            m_diagnostics.push_back("Career manifest resourceCatalog path leaves the configured resource root.");
            return;
        }
        const auto catalogJson = ReadSourceJson(catalogPath);
        const bool loaded = catalogJson && (&layer == &baseLayer
            ? m_catalog.Load(*catalogJson, catalogPath.parent_path(), resourceRoot, m_diagnostics)
            : m_catalog.LoadOverlay(*catalogJson, catalogPath.parent_path(), resourceRoot, m_diagnostics));
        if (!loaded)
        {
            m_diagnostics.push_back("Career catalog is missing or has an unsupported schema: "
                + Paths::ToUtf8(catalogPath));
            return;
        }
    }

    std::vector<std::pair<std::filesystem::path, const ManifestLayer*>> profileFiles;
    for (const auto& layer : layers)
        for (const auto& reference : layer.document.value("screens", Json::array()))
        {
            if (!reference.is_string())
                continue;
            const auto resolved = ResolveInsideRoot(resourceRoot, layer.path.parent_path(), reference.get<std::string>());
            if (resolved.empty())
            {
                m_diagnostics.push_back("Career screen profile path leaves the configured resource root.");
                return;
            }
            profileFiles.emplace_back(resolved, &layer);
        }
    if (profileFiles.empty() || base["execution"].empty())
    {
        m_diagnostics.push_back("Career manifest requires ordered non-empty screen and execution fragment arrays.");
        return;
    }

    std::unordered_map<std::string, std::string> taskErrors;
    for (const auto& layer : layers)
        for (const auto& reference : layer.document.value("execution", Json::array()))
        {
            if (!reference.is_string())
                continue;
            const auto executionPath = ResolveInsideRoot(
                resourceRoot, layer.path.parent_path(), reference.get<std::string>());
            if (executionPath.empty())
            {
                m_diagnostics.push_back("Career execution fragment path leaves the configured resource root.");
                return;
            }
            if (!LoadExecutionFragment(executionPath, taskErrors))
                return;
        }
    m_execution.baseDirectory = Paths::ToUtf8(resourceRoot);
    m_executionLoaded = !m_execution.tasks.empty();

    std::vector<RawScreen> rawScreens;
    auto findRaw = [&](const std::string& screenId) {
        return std::find_if(rawScreens.begin(), rawScreens.end(), [&](const RawScreen& raw) {
            return raw.item["screenId"].get<std::string>() == screenId;
        });
    };
    for (const auto& [profilePath, layer] : profileFiles)
    {
        const auto profile = ReadSourceJson(profilePath);
        if (!profile || !profile->is_object() || !profile->contains("screens")
            || !(*profile)["screens"].is_array())
        {
            m_diagnostics.push_back("Career screen profile could not be loaded: " + Paths::ToUtf8(profilePath));
            continue;
        }
        // A profile belongs to the package that lists it: a scenario profile
        // names its scenarioId, a layout profile its layoutId.
        const char* ownerKey = layer->isLayout ? "layoutId" : "scenarioId";
        if (!profile->contains(ownerKey) || !(*profile)[ownerKey].is_string()
            || Text::ToLower((*profile)[ownerKey].get<std::string>()) != Text::ToLower(layer->scenarioId))
        {
            m_diagnostics.push_back(std::string("Career screen profile ") + ownerKey + " does not match manifest: "
                + Paths::ToUtf8(profilePath));
            return;
        }
        const bool isPatch = layer != &baseLayer;
        bool listsValid = true;
        const auto overrides = ReadIdList(*profile, "overrides", listsValid);
        const auto removes = ReadIdList(*profile, "removes", listsValid);
        const bool hasExtensions = profile->contains("extendTemplates")
            || std::any_of(kScreenListExtensions.begin(), kScreenListExtensions.end(),
                [&](const auto& extension) { return profile->contains(extension.key); });
        if (!listsValid || (!isPatch && (!overrides.empty() || !removes.empty() || hasExtensions)))
        {
            m_diagnostics.push_back("Career screen profile has invalid patch lists (overrides/removes/extend* "
                "are only allowed in a scenario patch): " + Paths::ToUtf8(profilePath));
            return;
        }

        for (auto option = profile->begin(); option != profile->end(); ++option)
        {
            if (std::find(kReservedProfileKeys.begin(), kReservedProfileKeys.end(), option.key())
                != kReservedProfileKeys.end())
                continue;
            if (isPatch && m_profileOptions.contains(option.key()))
                m_profileOptions[option.key()].merge_patch(option.value());
            else
                m_profileOptions[option.key()] = option.value();
        }

        for (const auto& screenId : removes)
        {
            const auto found = findRaw(screenId);
            if (found == rawScreens.end())
            {
                m_diagnostics.push_back("Career screen patch removes a screen the base does not define: " + screenId);
                return;
            }
            rawScreens.erase(found);
        }

        std::set<std::string> overridden;
        for (const auto& item : (*profile)["screens"])
        {
            if (!item.is_object() || !item.contains("screenId") || !item["screenId"].is_string())
                continue;
            const auto screenId = item["screenId"].get<std::string>();
            const auto existing = findRaw(screenId);
            if (existing != rawScreens.end())
            {
                if (!overrides.contains(screenId))
                {
                    m_diagnostics.push_back("Duplicate screen id across career profiles: " + screenId);
                    return;
                }
                *existing = {item, profilePath};
                overridden.insert(screenId);
                continue;
            }
            rawScreens.push_back({item, profilePath});
        }
        for (const auto& screenId : overrides)
            if (!overridden.contains(screenId))
            {
                m_diagnostics.push_back("Career screen patch lists '" + screenId
                    + "' in overrides but the base does not define it or the patch does not replace it.");
                return;
            }

        // extendActions / extendOcrRegions add or replace entries of a base
        // screen's list by semanticId; the screen's recognition is unchanged.
        for (const auto& [key, listName] : kScreenListExtensions)
            for (const auto& extension : profile->value(key, Json::array()))
            {
                const auto screenId = extension.is_object() ? extension.value("screenId", std::string{}) : std::string{};
                const auto target = findRaw(screenId);
                if (target == rawScreens.end() || !extension.contains(listName) || !extension[listName].is_array())
                {
                    m_diagnostics.push_back(std::string("Career screen patch ") + key + " needs an existing screenId and a "
                        + listName + " array: " + extension.dump());
                    return;
                }
                auto& list = target->item[listName];
                if (!list.is_array()) list = Json::array();
                for (const auto& entry : extension[listName])
                {
                    const auto semanticId = entry.is_object() ? entry.value("semanticId", std::string{}) : std::string{};
                    if (semanticId.empty())
                    {
                        m_diagnostics.push_back(std::string("Career screen patch ") + key
                            + " entry needs a semanticId: " + entry.dump());
                        return;
                    }
                    auto same = std::find_if(list.begin(), list.end(), [&](const Json& current) {
                        return current.is_object() && Text::ToLower(current.value("semanticId", std::string{}))
                            == Text::ToLower(semanticId);
                    });
                    if (same != list.end()) *same = entry;
                    else list.push_back(entry);
                }
            }

        // extendTemplates adds alternative recognition templates to a base screen,
        // for a screen whose look changes in the scenario (e.g. its header text).
        // Paths are relative to the patch profile and are rebased onto the base screen's.
        for (const auto& extension : profile->value("extendTemplates", Json::array()))
        {
            const auto screenId = extension.is_object() ? extension.value("screenId", std::string{}) : std::string{};
            const auto target = findRaw(screenId);
            const bool valid = target != rawScreens.end() && extension.contains("templates")
                && extension["templates"].is_array() && !extension["templates"].empty()
                && std::all_of(extension["templates"].begin(), extension["templates"].end(),
                    [](const Json& path) { return path.is_string(); });
            if (!valid)
            {
                m_diagnostics.push_back("Career screen patch extendTemplates needs an existing screenId and a "
                    "non-empty templates array of paths: " + extension.dump());
                return;
            }
            auto& templates = target->item["recognition"]["templates"];
            if (!templates.is_array()) templates = Json::array();
            for (const auto& path : extension["templates"])
            {
                const auto absolute = (profilePath.parent_path() / Paths::FromUtf8(path.get<std::string>())).lexically_normal();
                templates.push_back(Paths::ToUtf8(absolute.lexically_relative(target->profilePath.parent_path())));
            }
        }
    }

    for (const auto& raw : rawScreens)
    {
        m_screenOrigins.emplace_back(raw.item["screenId"].get<std::string>(), Paths::ToUtf8(raw.profilePath));
        m_screens.push_back(ParseScreen(raw.item, raw.profilePath, taskErrors));
    }

    std::stable_sort(m_screens.begin(), m_screens.end(), [](const auto& left, const auto& right) {
        return left.priority < right.priority;
    });
    m_ready = m_executionLoaded && std::any_of(m_screens.begin(), m_screens.end(), [](const auto& screen) {
        return screen.screenId == "career_main" && !screen.templates.empty();
    });
    if (!m_ready)
        m_diagnostics.push_back("Career runtime has no usable career_main screen definition.");
}

nlohmann::json InspectCareerPackage(
    const std::filesystem::path& manifestPath,
    const std::filesystem::path& resourceRoot,
    const std::vector<CareerJsonOverride>& overrides)
{
    if (Paths::ToUtf8(manifestPath).find('\0') != std::string::npos
        || Paths::ToUtf8(resourceRoot).find('\0') != std::string::npos)
    {
        return Json{
            {"version", 1}, {"valid", false}, {"ready", false},
            {"manifest_path", ""}, {"resource_root", ""}, {"manifest", nullptr},
            {"files", Json::array()},
            {"execution", Json{{"definition", Json::object()}, {"task_order", Json::array()},
                {"fragment_paths", Json::array()}, {"base_directory", ""}}},
            {"diagnostics", Json::array({"Career manifest and resourceRoot paths must not contain NUL bytes."})}};
    }

    const auto absoluteRoot = AbsoluteNormalized(resourceRoot);
    const auto absoluteManifest = AbsoluteNormalized(manifestPath);
    Json result{
        {"version", 1},
        {"valid", false},
        {"ready", false},
        {"manifest_path", Paths::ToUtf8(absoluteManifest)},
        {"resource_root", Paths::ToUtf8(absoluteRoot)},
        {"manifest", nullptr},
        {"files", Json::array()},
        {"execution", Json{
            {"definition", Json::object()},
            {"task_order", Json::array()},
            {"fragment_paths", Json::array()},
            {"base_directory", Paths::ToUtf8(absoluteRoot)}}},
        {"diagnostics", Json::array()},
    };
    auto addDiagnostic = [&](std::string message) {
        result["diagnostics"].push_back(std::move(message));
    };

    std::unordered_map<std::string, std::string> overridesByPath;
    std::map<std::string, CareerSourceJsonFile> filesByPath;
    std::size_t invalidOverrideIndex = 0;
    for (const auto& overrideFile : overrides)
    {
        if (overrideFile.path.find('\0') != std::string::npos)
        {
            filesByPath.emplace("\xffinvalid-override-" + std::to_string(invalidOverrideIndex++),
                CareerSourceJsonFile{overrideFile.path, overrideFile.rawJson});
            addDiagnostic("Career JSON override path and content must not contain NUL bytes.");
            continue;
        }
        const auto normalizedPath = Paths::FromUtf8(overrideFile.path);
        const auto absolutePath = AbsoluteNormalized(normalizedPath);
        const auto normalizedPathUtf8 = Paths::ToUtf8(absolutePath);
        const auto pathKey = PathKey(absolutePath);
        if (overrideFile.rawJson.find('\0') != std::string::npos)
        {
            filesByPath.insert_or_assign(pathKey, CareerSourceJsonFile{normalizedPathUtf8, overrideFile.rawJson});
            addDiagnostic("Career JSON override path and content must not contain NUL bytes.");
            continue;
        }
        filesByPath.insert_or_assign(pathKey, CareerSourceJsonFile{normalizedPathUtf8, overrideFile.rawJson});
        if (!normalizedPath.is_absolute())
        {
            addDiagnostic("Career JSON override paths must be absolute: " + overrideFile.path);
            continue;
        }
        if (!IsWithinPath(absolutePath, absoluteRoot))
        {
            addDiagnostic("Career JSON override path leaves resourceRoot: " + normalizedPathUtf8);
            continue;
        }
        if (!overridesByPath.emplace(pathKey, overrideFile.rawJson).second)
        {
            addDiagnostic("Career JSON override paths must be unique: " + normalizedPathUtf8);
            continue;
        }
        try
        {
            (void)Json::parse(overrideFile.rawJson);
        }
        catch (const std::exception& exception)
        {
            addDiagnostic("Career JSON override is invalid JSON at " + normalizedPathUtf8 + ": " + exception.what());
        }
    }

    if (!IsWithinPath(absoluteManifest, absoluteRoot))
        addDiagnostic("Career manifest path must remain inside resourceRoot: " + Paths::ToUtf8(absoluteManifest));
    if (!std::filesystem::is_directory(absoluteRoot))
        addDiagnostic("Career resourceRoot is not an existing directory: " + Paths::ToUtf8(absoluteRoot));

    if (!result["diagnostics"].empty())
    {
        for (const auto& [key, file] : filesByPath)
        {
            (void)key;
            result["files"].push_back({{"path", file.path}, {"raw_json", file.rawJson}});
        }
        return result;
    }

    try
    {
        CareerRuntimeConfig config;
        config.resourceDirectory = absoluteRoot;
        config.manifestPath = Paths::ToUtf8(absoluteManifest);
        CareerVisualResources resources(config, {}, overrides);

        if (resources.GetManifestDocument().is_object())
            result["manifest"] = resources.GetManifestDocument();
        // Shows what a scenario patch composed: its chain and each screen's source file.
        Json screenOrigins = Json::array();
        for (const auto& [screenId, profilePath] : resources.GetScreenOrigins())
            screenOrigins.push_back({{"screen_id", screenId}, {"profile_path", profilePath}});
        result["composition"] = {
            {"scenario_chain", resources.GetScenarioChain()},
            {"layouts", resources.GetLayoutChain()},
            {"module_id", resources.GetModuleId()},
            {"screens", std::move(screenOrigins)}};

        Json definition = resources.GetExecutionDocument();
        if (!definition.is_object())
            definition = Json::object();
        definition["tasks"] = resources.GetExecutionDocument().value("tasks", Json::object());
        result["execution"]["definition"] = std::move(definition);
        result["execution"]["task_order"] = resources.GetExecutionDefinition().taskOrder;
        result["execution"]["fragment_paths"] = resources.GetExecutionFragmentPaths();

        auto addFile = [&](const CareerSourceJsonFile& file) {
            filesByPath.insert_or_assign(PathKey(Paths::FromUtf8(file.path)), file);
        };
        for (const auto& file : resources.GetSourceJsonFiles())
            addFile(file);

        // Developer Tools has historically shown every JSON document next to a
        // scenario manifest, including optional metadata such as events and
        // localization. File discovery is presentation-only; package semantics
        // above still come exclusively from CareerVisualResources.
        std::error_code iterationError;
        std::filesystem::recursive_directory_iterator iterator(
            absoluteManifest.parent_path(), std::filesystem::directory_options::skip_permission_denied,
            iterationError);
        const std::filesystem::recursive_directory_iterator end;
        for (; !iterationError && iterator != end; iterator.increment(iterationError))
        {
            std::error_code typeError;
            if (iterator->is_symlink(typeError) || typeError || !iterator->is_regular_file(typeError)
                || typeError || iterator->path().extension() != ".json")
                continue;

            const auto path = AbsoluteNormalized(iterator->path());
            const auto key = PathKey(path);
            if (filesByPath.contains(key))
                continue;

            std::optional<std::string> content;
            if (const auto override = overridesByPath.find(key); override != overridesByPath.end())
                content = override->second;
            else
            {
                std::ifstream file(path, std::ios::binary);
                if (file.is_open())
                    content.emplace(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            }
            if (!content)
            {
                addDiagnostic("Could not read Career package JSON file: " + Paths::ToUtf8(path));
                continue;
            }
            try
            {
                (void)Json::parse(*content);
            }
            catch (const std::exception& exception)
            {
                addDiagnostic("Career package JSON is invalid at " + Paths::ToUtf8(path) + ": " + exception.what());
            }
            addFile({Paths::ToUtf8(path), std::move(*content)});
        }
        if (iterationError)
            addDiagnostic("Could not enumerate Career package JSON files: " + iterationError.message());

        for (const auto& overrideFile : overrides)
        {
            const auto path = AbsoluteNormalized(Paths::FromUtf8(overrideFile.path));
            addFile({Paths::ToUtf8(path), overrideFile.rawJson});
        }

        result["ready"] = resources.IsReady();
        for (const auto& diagnostic : resources.GetLoadDiagnostics())
            addDiagnostic(diagnostic);
        for (const auto& screen : resources.GetScreens())
        {
            for (const auto& [semanticId, action] : screen.actions)
            {
                (void)semanticId;
                if (action.valid || action.error.empty())
                    continue;
                const auto message = screen.screenId + ": " + action.error;
                const bool alreadyReported = std::any_of(
                    result["diagnostics"].begin(), result["diagnostics"].end(),
                    [&](const Json& current) {
                        return current.is_string() && current.get<std::string>() == message;
                    });
                if (!alreadyReported)
                    addDiagnostic(message);
            }
        }
        result["valid"] = resources.IsReady() && resources.GetLoadDiagnostics().empty()
            && result["diagnostics"].empty();
    }
    catch (const std::exception& exception)
    {
        addDiagnostic(std::string("Career package inspection failed: ") + exception.what());
    }

    for (const auto& [key, file] : filesByPath)
    {
        (void)key;
        result["files"].push_back({{"path", file.path}, {"raw_json", file.rawJson}});
    }
    return result;
}

} // namespace UmaAssistant::Career
