#include "ScreenRecoveryNavigator.hpp"

#include "Common/PathEncoding.hpp"
#include "Resources/ImageTransforms.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <cctype>
#include <unordered_map>

namespace UmaAssistant::GameTasks
{
namespace
{
using Json = nlohmann::json;
using TaskEngine::ScreenRecoveryOutcome;

constexpr int kReferenceWidth = 900;
constexpr int kReferenceHeight = 1600;
// The coarse pass runs at one third of the reference size. A dialog button
// label stays about 30x10 pixels there, enough to locate it cheaply before
// the full-resolution pass verifies only a few candidate windows.
constexpr int kCoarseDivisor = 3;
constexpr int kCoarseWidth = kReferenceWidth / kCoarseDivisor;
constexpr int kCoarseHeight = kReferenceHeight / kCoarseDivisor;
constexpr int kRefineRadius = kCoarseDivisor + 2;
constexpr std::size_t kCoarseCandidates = 3;
constexpr double kCoarseThreshold = 0.60;

bool EqualsIgnoreCase(std::string_view left, std::string_view right)
{
    return left.size() == right.size()
        && std::equal(left.begin(), left.end(), right.begin(), [](char a, char b) {
               return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
           });
}

struct Peak
{
    double score{};
    int x{};
    int y{};
};

// Zero-mean normalized cross-correlation on the gray plane. A flat patch has
// no correlation, so an empty white panel can never satisfy a text template.
double Ncc(const Vision::GrayImage& image, int left, int top, const Vision::GrayImage& templ,
    double templMean, double templNorm)
{
    if (templNorm <= 0.0) return 0.0;
    double sum = 0.0, sumSquares = 0.0, cross = 0.0;
    const auto count = static_cast<double>(templ.width) * templ.height;
    for (int y = 0; y < templ.height; ++y)
    {
        const auto* row = image.gray.data() + static_cast<std::size_t>(top + y) * image.width + left;
        const auto* trow = templ.gray.data() + static_cast<std::size_t>(y) * templ.width;
        for (int x = 0; x < templ.width; ++x)
        {
            const double value = row[x];
            sum += value;
            sumSquares += value * value;
            cross += value * (trow[x] - templMean);
        }
    }
    const double variance = sumSquares - sum * sum / count;
    if (variance <= 1e-6) return 0.0;
    return cross / (std::sqrt(variance) * templNorm);
}

void TemplateStats(const Vision::GrayImage& templ, double& mean, double& norm)
{
    double sum = 0.0;
    for (auto value : templ.gray) sum += value;
    mean = templ.gray.empty() ? 0.0 : sum / static_cast<double>(templ.gray.size());
    double squares = 0.0;
    for (auto value : templ.gray) squares += (value - mean) * (value - mean);
    norm = std::sqrt(squares);
}

std::array<int, 4> ClampRoi(std::array<int, 4> roi, int width, int height)
{
    const int x = std::clamp(roi[0], 0, width);
    const int y = std::clamp(roi[1], 0, height);
    const int right = std::clamp(roi[0] + roi[2], x, width);
    const int bottom = std::clamp(roi[1] + roi[3], y, height);
    return {x, y, right - x, bottom - y};
}

std::vector<Peak> CoarsePeaks(const Vision::GrayImage& image, const Vision::GrayImage& templ,
    std::array<int, 4> roi)
{
    std::vector<Peak> peaks;
    roi = ClampRoi(roi, image.width, image.height);
    const int maxX = roi[0] + roi[2] - templ.width;
    const int maxY = roi[1] + roi[3] - templ.height;
    if (templ.width <= 0 || templ.height <= 0 || maxX < roi[0] || maxY < roi[1]) return peaks;
    double mean = 0.0, norm = 0.0;
    TemplateStats(templ, mean, norm);
    for (int y = roi[1]; y <= maxY; ++y)
        for (int x = roi[0]; x <= maxX; ++x)
        {
            const double score = Ncc(image, x, y, templ, mean, norm);
            if (score < kCoarseThreshold) continue;
            // Keep a few separated peaks: two similar labels on one dialog
            // must both reach the full-resolution check.
            auto near = std::find_if(peaks.begin(), peaks.end(), [&](const Peak& peak) {
                return std::abs(peak.x - x) <= templ.width && std::abs(peak.y - y) <= templ.height;
            });
            if (near != peaks.end())
            {
                if (score > near->score) *near = {score, x, y};
            }
            else
                peaks.push_back({score, x, y});
            std::sort(peaks.begin(), peaks.end(), [](const Peak& a, const Peak& b) { return a.score > b.score; });
            if (peaks.size() > kCoarseCandidates) peaks.pop_back();
        }
    return peaks;
}

Peak RefinePeak(const Vision::GrayImage& image, const Vision::GrayImage& templ, int centerX, int centerY)
{
    double mean = 0.0, norm = 0.0;
    TemplateStats(templ, mean, norm);
    Peak best{-1.0, centerX, centerY};
    for (int y = centerY - kRefineRadius; y <= centerY + kRefineRadius; ++y)
        for (int x = centerX - kRefineRadius; x <= centerX + kRefineRadius; ++x)
        {
            if (x < 0 || y < 0 || x + templ.width > image.width || y + templ.height > image.height) continue;
            const double score = Ncc(image, x, y, templ, mean, norm);
            if (score > best.score) best = {score, x, y};
        }
    return best;
}

// Escape labels are brown lettering. Gray correlation alone could accept a
// differently colored control with the same shape, so the colored strokes of
// the template must also be present at the matched location.
double BrownStrokeSimilarity(const Vision::GrayImage& image, const Vision::GrayImage& templ, int left, int top)
{
    if (image.rgba.size() != static_cast<std::size_t>(image.width) * image.height * 4
        || templ.rgba.size() != static_cast<std::size_t>(templ.width) * templ.height * 4)
        return 1.0;
    double error = 0.0;
    int pixels = 0;
    for (int y = 0; y < templ.height; ++y)
        for (int x = 0; x < templ.width; ++x)
        {
            const auto offset = (static_cast<std::size_t>(y) * templ.width + x) * 4;
            const int r = templ.rgba[offset], g = templ.rgba[offset + 1], b = templ.rgba[offset + 2];
            if (r <= g || g <= b || r - b < 40) continue;
            const auto actual = (static_cast<std::size_t>(top + y) * image.width + left + x) * 4;
            error += std::abs(static_cast<int>(image.rgba[actual]) - r)
                + std::abs(static_cast<int>(image.rgba[actual + 1]) - g)
                + std::abs(static_cast<int>(image.rgba[actual + 2]) - b);
            ++pixels;
        }
    return pixels == 0 ? 0.0 : 1.0 - error / (pixels * 765.0);
}

std::optional<Vision::GrayImage> NormalizeFrame(const TaskEngine::TaskFrameSnapshot* frame)
{
    if (!frame || frame->width <= 0 || frame->height <= 0) return std::nullopt;
    const auto count = static_cast<std::size_t>(frame->width) * static_cast<std::size_t>(frame->height);
    if (frame->grayPixels.size() != count || frame->rgbaPixels.size() != count * 4) return std::nullopt;
    Vision::GrayImage image{frame->width, frame->height, frame->grayPixels, frame->rgbaPixels};
    if (image.width != kReferenceWidth || image.height != kReferenceHeight)
        image = Resources::resize_image(image, kReferenceWidth, kReferenceHeight);
    return image;
}

// Mean absolute difference on a coarse grid. Animated screens (event text,
// race playback, loading spinners) are left alone until they settle.
bool FramesAreStable(const TaskEngine::TaskFrameSnapshot* first, const TaskEngine::TaskFrameSnapshot* second)
{
    if (!first || !second || first->width != second->width || first->height != second->height
        || first->sessionGeneration != second->sessionGeneration
        || first->geometryGeneration != second->geometryGeneration)
        return false;
    const auto count = static_cast<std::size_t>(first->width) * static_cast<std::size_t>(first->height);
    if (first->grayPixels.size() != count || second->grayPixels.size() != count) return false;
    constexpr int columns = 48, rows = 84;
    double difference = 0.0;
    for (int row = 0; row < rows; ++row)
        for (int column = 0; column < columns; ++column)
        {
            const auto x = static_cast<std::size_t>((column * 2 + 1) * first->width / (columns * 2));
            const auto y = static_cast<std::size_t>((row * 2 + 1) * first->height / (rows * 2));
            const auto offset = y * static_cast<std::size_t>(first->width) + x;
            difference += std::abs(static_cast<int>(first->grayPixels[offset]) - second->grayPixels[offset]);
        }
    return difference / (columns * rows) < 3.0;
}

std::vector<std::string> ReadStrings(const Json& value, const char* key)
{
    std::vector<std::string> result;
    if (!value.contains(key)) return result;
    for (const auto& item : value.at(key))
        result.push_back(item.get<std::string>());
    return result;
}
} // namespace

std::filesystem::path ScreenRecoveryDirectory(const std::filesystem::path& resourceRoot)
{
    return resourceRoot / "hachimi" / "common" / "recovery";
}

bool IsSceneListed(const std::vector<std::string>& scenes, std::string_view scene)
{
    return std::any_of(scenes.begin(), scenes.end(), [scene](const std::string& listed) {
        return listed == "*" || EqualsIgnoreCase(listed, scene);
    });
}

std::optional<ScreenRecoveryConfig> LoadScreenRecoveryConfig(
    const std::filesystem::path& resourceRoot, std::string& error)
{
    error.clear();
    const auto path = ScreenRecoveryDirectory(resourceRoot) / "recovery.json";
    try
    {
        std::ifstream file(path);
        if (!file)
        {
            error = "Screen recovery rules are missing: " + Paths::ToUtf8(path);
            return std::nullopt;
        }
        const auto root = Json::parse(file);
        if (root.value("schemaVersion", 1) != 1)
        {
            error = "Unsupported screen recovery schema version.";
            return std::nullopt;
        }
        ScreenRecoveryConfig config;
        config.settleMilliseconds = std::clamp(root.value("settleMs", 900), 100, 5000);
        config.stableCheckMilliseconds = std::clamp(root.value("stableCheckMs", 600), 100, 5000);
        config.maxTapsPerRule = std::clamp(root.value("maxTapsPerRule", 2), 1, 5);
        if (root.contains("backKey"))
        {
            const auto& back = root.at("backKey");
            config.backKeyCode = back.value("keyCode", std::string("KEYCODE_BACK"));
            config.maxBackKeyPresses = std::clamp(back.value("maxPresses", 1), 0, 3);
            config.backKeyDeniedScenes = ReadStrings(back, "deniedScenes");
        }
        config.restartScenes = ReadStrings(root, "restartScenes");
        for (const auto& item : root.at("rules"))
        {
            ScreenEscapeRule rule;
            rule.id = item.at("id").get<std::string>();
            rule.kind = item.value("kind", std::string("close"));
            rule.templatePath = item.at("template").get<std::string>();
            rule.threshold = item.value("threshold", 0.88);
            rule.colorThreshold = item.value("colorThreshold", 0.85);
            rule.deniedScenes = ReadStrings(item, "deniedScenes");
            for (const auto& roi : item.at("rois"))
            {
                const auto values = roi.get<std::vector<int>>();
                if (values.size() != 4 || values[2] <= 0 || values[3] <= 0)
                {
                    error = "Screen recovery rule '" + rule.id + "' has an invalid ROI.";
                    return std::nullopt;
                }
                rule.rois.push_back({values[0], values[1], values[2], values[3]});
            }
            if (rule.id.empty() || rule.templatePath.empty() || rule.rois.empty()
                || rule.threshold <= 0.0 || rule.threshold > 1.0)
            {
                error = "Screen recovery rule '" + rule.id + "' is incomplete.";
                return std::nullopt;
            }
            config.rules.push_back(std::move(rule));
        }
        return config;
    }
    catch (const std::exception& exception)
    {
        error = std::string("Screen recovery rules could not be read: ") + exception.what();
        return std::nullopt;
    }
}

std::optional<ScreenEscapeMatch> DetectScreenEscape(
    const TaskEngine::TaskFrameSnapshot* frame,
    const Resources::ResourceSnapshot* resources,
    const std::filesystem::path& resourceRoot,
    const ScreenRecoveryConfig& config,
    std::string_view scene,
    const std::unordered_set<std::string>& blockedRules)
{
    if (!resources) return std::nullopt;
    const auto image = NormalizeFrame(frame);
    if (!image) return std::nullopt;
    std::optional<Vision::GrayImage> coarse;
    const auto directory = ScreenRecoveryDirectory(resourceRoot);
    for (const auto& rule : config.rules)
    {
        if (blockedRules.count(rule.id) != 0 || IsSceneListed(rule.deniedScenes, scene)) continue;
        const auto prepared = resources->load_template(
            Paths::ToUtf8(directory / Paths::FromUtf8(rule.templatePath)), Resources::TemplatePreparation::original);
        if (!prepared) continue;
        const auto& templ = prepared->image;
        if (!coarse) coarse = Resources::resize_image(*image, kCoarseWidth, kCoarseHeight);
        const auto coarseTemplate = Resources::resize_image(templ,
            (std::max)(1, (templ.width + kCoarseDivisor / 2) / kCoarseDivisor),
            (std::max)(1, (templ.height + kCoarseDivisor / 2) / kCoarseDivisor));
        for (const auto& roi : rule.rois)
        {
            const std::array<int, 4> coarseRoi{roi[0] / kCoarseDivisor, roi[1] / kCoarseDivisor,
                (roi[2] + kCoarseDivisor - 1) / kCoarseDivisor, (roi[3] + kCoarseDivisor - 1) / kCoarseDivisor};
            for (const auto& peak : CoarsePeaks(*coarse, coarseTemplate, coarseRoi))
            {
                const auto refined = RefinePeak(*image, templ,
                    peak.x * kCoarseDivisor, peak.y * kCoarseDivisor);
                if (refined.score < rule.threshold) continue;
                const auto bounded = ClampRoi(roi, kReferenceWidth, kReferenceHeight);
                if (refined.x < bounded[0] - kRefineRadius || refined.y < bounded[1] - kRefineRadius
                    || refined.x + templ.width > bounded[0] + bounded[2] + kRefineRadius
                    || refined.y + templ.height > bounded[1] + bounded[3] + kRefineRadius)
                    continue;
                if (BrownStrokeSimilarity(*image, templ, refined.x, refined.y) < rule.colorThreshold) continue;
                ScreenEscapeMatch result;
                result.ruleId = rule.id;
                result.kind = rule.kind;
                result.match = TaskEngine::TaskMatchResult{true, refined.score, refined.x, refined.y,
                    templ.width, templ.height, kReferenceWidth, kReferenceHeight,
                    frame->frameId, frame->sessionGeneration, frame->geometryGeneration};
                return result;
            }
        }
    }
    return std::nullopt;
}

ScreenRecoveryResult RunScreenRecovery(
    TaskEngine::ITaskExecutionContext& context,
    const TaskEngine::ScreenRecoveryRequest& request,
    const ScreenRecoveryConfig& config,
    const Resources::ResourceSnapshot* resources,
    const std::filesystem::path& resourceRoot)
{
    using Clock = std::chrono::steady_clock;
    ScreenRecoveryResult result;
    const auto started = Clock::now();
    const auto deadline = started + std::chrono::milliseconds((std::max)(1000, request.timeoutMilliseconds));
    std::unordered_map<std::string, int> ruleTaps;
    std::unordered_set<std::string> blocked;
    int backPresses = 0;
    const bool backKeyAllowed = !config.backKeyCode.empty()
        && !IsSceneListed(config.backKeyDeniedScenes, request.scene);

    auto finish = [&](ScreenRecoveryOutcome outcome) {
        result.outcome = outcome;
        return result;
    };

    for (int step = 0; step < (std::max)(1, request.maxSteps); ++step)
    {
        if (context.IsCancelled()) return finish(ScreenRecoveryOutcome::Failed);
        if (Clock::now() >= deadline) break;
        if (!context.CaptureScreen())
        {
            if (context.IsCancelled()) return finish(ScreenRecoveryOutcome::Failed);
            context.Sleep(250);
            continue;
        }
        if (request.isExpected && request.isExpected())
            return finish(ScreenRecoveryOutcome::ReachedExpected);

        auto frame = context.GetCurrentFrame();
        if (request.requireStableScreen)
        {
            context.Sleep(config.stableCheckMilliseconds);
            if (context.IsCancelled()) return finish(ScreenRecoveryOutcome::Failed);
            if (!context.CaptureScreen()) continue;
            auto second = context.GetCurrentFrame();
            if (!FramesAreStable(frame.get(), second.get()))
            {
                context.Log("DEBUG", "Screen recovery is waiting for an animated screen to settle.");
                continue;
            }
            if (request.isExpected && request.isExpected())
                return finish(ScreenRecoveryOutcome::ReachedExpected);
            frame = std::move(second);
        }

        const auto escape = DetectScreenEscape(frame.get(), resources, resourceRoot, config, request.scene, blocked);
        if (escape)
        {
            if (++ruleTaps[escape->ruleId] >= config.maxTapsPerRule)
                blocked.insert(escape->ruleId);
            context.Log("INFO", "Screen recovery taps '" + escape->ruleId + "' ("
                + escape->kind + ", score " + std::to_string(escape->match.score).substr(0, 5) + ").");
            context.SetCoordinateReference(kReferenceWidth, kReferenceHeight);
            if (!context.TapMatch(escape->match.CenterX(), escape->match.CenterY(), escape->match))
            {
                if (context.IsCancelled()) return finish(ScreenRecoveryOutcome::Failed);
                // A rejected tap is not evidence that the page changed.
                blocked.insert(escape->ruleId);
                continue;
            }
            ++result.inputs;
            result.actions.push_back(escape->ruleId);
            context.Sleep(config.settleMilliseconds);
            continue;
        }

        if (backKeyAllowed && backPresses < config.maxBackKeyPresses)
        {
            ++backPresses;
            context.Log("INFO", "Screen recovery found no escape control; sending " + config.backKeyCode + ".");
            if (!context.SendKey(config.backKeyCode))
            {
                if (context.IsCancelled()) return finish(ScreenRecoveryOutcome::Failed);
                continue;
            }
            ++result.inputs;
            result.actions.push_back("back-key");
            context.Sleep(config.settleMilliseconds);
            continue;
        }
        break;
    }
    return finish(result.inputs > 0 ? ScreenRecoveryOutcome::Progressed : ScreenRecoveryOutcome::NoEscape);
}

} // namespace UmaAssistant::GameTasks
