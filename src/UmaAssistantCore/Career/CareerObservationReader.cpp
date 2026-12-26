#include "CareerObservationReader.hpp"
#include "Common/Text.hpp"
#include "UmaAssistantCore/Career/CareerCatalog.hpp"
#include "UmaAssistantCore/Career/Flows/CareerClawMachineFlow.hpp"

#include "UmaAssistantCore/Common/PathEncoding.hpp"
#include "UmaAssistantCore/Recognition/WindowsOcrRecognizer.hpp"
#include "UmaAssistantCore/Resources/ImageTransforms.hpp"
#include "UmaAssistantCore/TaskEngine/RecognitionPipeline.hpp"
#include "UmaAssistantCore/Vision/TemplateMatcher.hpp"
#include "UmaAssistantCore/Vision/ColorAnalysis.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <regex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace UmaAssistant::Career
{

namespace
{

struct CoordinateScope
{
    TaskEngine::ITaskExecutionContext& context;
    std::pair<int, int> prior;

    explicit CoordinateScope(TaskEngine::ITaskExecutionContext& executionContext)
        : context(executionContext), prior(executionContext.GetCoordinateReference())
    {
        context.SetCoordinateReference(kReferenceWidth, kReferenceHeight);
    }

    ~CoordinateScope()
    {
        context.SetCoordinateReference(prior.first, prior.second);
    }
};

std::string NormalizeText(const std::string& value)
{
    std::string normalized;
    normalized.reserve(value.size());
    for (unsigned char c : value)
    {
        if (std::isalnum(c))
            normalized.push_back(static_cast<char>(std::tolower(c)));
    }
    return normalized;
}

std::optional<std::uint64_t> PageSignature(
    const TaskEngine::TaskFrameSnapshot& frame, const TaskEngine::TaskRoi& roi)
{
    if (frame.width <= 0 || frame.height <= 0
        || frame.grayPixels.size() != static_cast<std::size_t>(frame.width) * frame.height
        || roi.x < 0 || roi.y < 0 || roi.width <= 0 || roi.height <= 0
        || roi.x >= kReferenceWidth || roi.y >= kReferenceHeight || roi.width > kReferenceWidth - roi.x || roi.height > kReferenceHeight - roi.y)
        return {};
    const int x = static_cast<int>(std::lround(roi.x * frame.width / static_cast<double>(kReferenceWidth)));
    const int y = static_cast<int>(std::lround(roi.y * frame.height / static_cast<double>(kReferenceHeight)));
    const int width = static_cast<int>(std::lround(roi.width * frame.width / static_cast<double>(kReferenceWidth)));
    const int height = static_cast<int>(std::lround(roi.height * frame.height / static_cast<double>(kReferenceHeight)));
    if (width <= 0 || height <= 0 || x + width > frame.width || y + height > frame.height) return {};
    std::uint64_t hash = 14695981039346656037ull;
    for (int row = y; row < y + height; ++row)
        for (int column = x; column < x + width; ++column)
        {
            hash ^= frame.grayPixels[static_cast<std::size_t>(row) * frame.width + column];
            hash *= 1099511628211ull;
        }
    return hash;
}

std::uint64_t EventSignature(const std::vector<TaskEngine::TaskOcrDetection>& detections)
{
    std::vector<TaskEngine::TaskOcrDetection> ordered;
    std::unordered_set<std::string> uniqueText;
    ordered.reserve(detections.size());
    for (const auto& detection : detections)
    {
        const auto normalized = NormalizeText(detection.text);
        if (!normalized.empty() && std::isfinite(detection.confidence)
            && detection.confidence >= 0.5)
        {
            ordered.push_back(detection);
            uniqueText.insert(normalized);
        }
    }
    if (uniqueText.size() < 2)
        return 0;
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& left, const auto& right) {
        if (left.y != right.y) return left.y < right.y;
        return left.x < right.x;
    });
    if (ordered.empty())
        return 0;
    std::uint64_t hash = 14695981039346656037ull;
    for (const auto& detection : ordered)
    {
        const auto normalized = NormalizeText(detection.text);
        for (const unsigned char value : normalized)
        {
            hash ^= value;
            hash *= 1099511628211ull;
        }
        hash ^= 0xff;
        hash *= 1099511628211ull;
    }
    return hash == 0 ? 1 : hash;
}

bool ContainsExpectedText(
    const std::vector<TaskEngine::TaskOcrDetection>& detections,
    const std::string& expected)
{
    const auto needle = NormalizeText(expected);
    if (needle.empty())
        return true;
    return std::any_of(detections.begin(), detections.end(), [&](const auto& detection) {
        return NormalizeText(detection.text).find(needle) != std::string::npos;
    });
}

TaskEngine::TaskRoi ToRoi(const std::vector<int>& bounds)
{
    return {bounds[0], bounds[1], bounds[2], bounds[3]};
}

bool SameFrame(
    TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& expected)
{
    const auto current = context.GetCurrentFrame();
    return current && expected && current.get() == expected.get()
        && current->frameId == expected->frameId;
}

std::optional<TaskEngine::TaskMatchResult> MatchCatalogAsset(
    TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame,
    const CareerVisualResources& resources,
    const std::string& assetId,
    const std::string& regionId)
{
    const auto* asset = resources.FindAsset(assetId);
    const auto* region = resources.FindRegion(regionId);
    if (!asset || !region || !region->is_object() || !region->contains("roi")
        || !(*region)["roi"].is_array() || (*region)["roi"].size() < 4)
        return std::nullopt;
    TaskEngine::TaskRoi roi{};
    try
    {
        roi = {(*region)["roi"][0].get<int>(), (*region)["roi"][1].get<int>(),
            (*region)["roi"][2].get<int>(), (*region)["roi"][3].get<int>()};
    }
    catch (...) { return std::nullopt; }
    const auto match = context.MatchTemplateAdvanced(
        asset->path, asset->threshold, roi, "MatchTemplateColor", kReferenceWidth, kReferenceHeight, {});
    if (!SameFrame(context, frame)
        || (match.frameId != 0 && frame->frameId != 0 && match.frameId != frame->frameId))
        return std::nullopt;
    return match;
}

Vision::GrayImage ToVisionImage(const TaskEngine::TaskFrameSnapshot& frame)
{
    return {frame.width, frame.height, frame.grayPixels, frame.rgbaPixels};
}

bool HasMatchingGlyphColors(const TaskEngine::TaskFrameSnapshot& frame, const Vision::GrayImage& marker,
    const TaskEngine::TaskMatchResult& match, double threshold)
{
    if (frame.rgbaPixels.size() < static_cast<std::size_t>(frame.width) * frame.height * 4
        || marker.rgba.size() < static_cast<std::size_t>(marker.width) * marker.height * 4) return false;
    double error = 0;
    int count = 0;
    for (int y = 0; y < marker.height; ++y)
        for (int x = 0; x < marker.width; ++x)
        {
            auto const offset = (static_cast<std::size_t>(y) * marker.width + x) * 4;
            int const r = marker.rgba[offset], g = marker.rgba[offset + 1], b = marker.rgba[offset + 2];
            if (marker.rgba[offset + 3] < 128 || std::max({r, g, b}) - std::min({r, g, b}) < 40) continue;
            int const sx = static_cast<int>((match.x + (x + 0.5) * match.width / marker.width) * frame.width / static_cast<double>(kReferenceWidth));
            int const sy = static_cast<int>((match.y + (y + 0.5) * match.height / marker.height) * frame.height / static_cast<double>(kReferenceHeight));
            if (sx < 0 || sy < 0 || sx >= frame.width || sy >= frame.height) return false;
            auto const pixel = (static_cast<std::size_t>(sy) * frame.width + sx) * 4;
            error += std::abs(static_cast<int>(frame.rgbaPixels[pixel]) - r)
                + std::abs(static_cast<int>(frame.rgbaPixels[pixel + 1]) - g)
                + std::abs(static_cast<int>(frame.rgbaPixels[pixel + 2]) - b);
            ++count;
        }
    return count > 0 && 1 - error / (count * 765.0) >= threshold;
}

std::optional<Vision::MatchResult> MatchClawMarker(
    TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame,
    const CareerVisualScreenDefinition& screen,
    const CareerClawMachineSettings& settings)
{
    if (!frame || screen.templates.empty())
        return std::nullopt;
    const auto image = ToVisionImage(*frame);
    for (const auto& definition : screen.templates)
    {
        const auto marker = context.LoadTemplateImage(definition.path);
        if (!marker)
            continue;
        auto match = CareerClawVision::MatchMarker(
            image, *marker, settings, definition.threshold, true, kReferenceWidth, kReferenceHeight);
        if (!SameFrame(context, frame))
            return std::nullopt;
        if (match.found)
            return match;
    }
    return std::nullopt;
}

CareerDomain::CareerScreenKind ClassifyScreen(const CareerVisualScreenDefinition& screen)
{
    const auto id = Text::ToLower(screen.screenId);
    const auto flow = Text::ToLower(screen.flow);
    if (id == "career_skills") return CareerDomain::CareerScreenKind::SkillLearning;
    if (id == "career_main") return CareerDomain::CareerScreenKind::MainTurn;
    if (id == "training_selection") return CareerDomain::CareerScreenKind::TrainingSelect;
    if (id == "training_result") return CareerDomain::CareerScreenKind::TrainingResult;
    if (id == "infirmary_confirmation" || id == "infirmary")
        return CareerDomain::CareerScreenKind::Infirmary;
    if (id == "rest_confirmation" || id == "summer_rest_confirmation")
        return CareerDomain::CareerScreenKind::Rest;
    if (id.find("claw_machine") != std::string::npos)
        return CareerDomain::CareerScreenKind::ClawMachine;
    if (id.find("recreation") != std::string::npos)
        return CareerDomain::CareerScreenKind::Recreation;
    if (id == "goal_objective_complete"
        || id.find("goal_update") != std::string::npos
        || id.find("goal_complete") != std::string::npos
        || id.find("goal_incomplete") != std::string::npos)
        return CareerDomain::CareerScreenKind::GoalUpdate;
    if (id == "career_complete" || id == "career_complete_close"
        || flow == "settlement")
        return CareerDomain::CareerScreenKind::Settlement;
    if (flow == "event")
        return CareerDomain::CareerScreenKind::EventChoice;
    if (flow == "race")
    {
        if (id.find("runner_result") != std::string::npos || id == "race_result"
            || id.find("reward") != std::string::npos || id.find("trophy") != std::string::npos)
            return CareerDomain::CareerScreenKind::RaceResult;
        if (id.find("runner") != std::string::npos || id.find("playback") != std::string::npos
            || id.find("live") != std::string::npos || id.find("attributes") != std::string::npos)
            return CareerDomain::CareerScreenKind::RaceExecution;
        if (id.find("race") != std::string::npos)
            return CareerDomain::CareerScreenKind::RaceEntry;
    }
    if (screen.interrupt || id.find("confirmation") != std::string::npos || id.find("warning") != std::string::npos)
        return CareerDomain::CareerScreenKind::ConfirmationDialog;
    return CareerDomain::CareerScreenKind::Unknown;
}

bool IsHomeScreen(const std::string& screenId)
{
    const auto id = Text::ToLower(screenId);
    return id == "home" || id == "home_unselected";
}

bool IsReturningHomeScreen(const std::string& screenId)
{
    return CareerTransitionPolicy::IsCareerEnd(screenId) || Text::ToLower(screenId) == "home_unselected";
}

bool IsEligibleAfterSettlement(const CareerVisualScreenDefinition& screen, bool returningHome)
{
    if (returningHome)
        return IsHomeScreen(screen.screenId) || CareerTransitionPolicy::IsCareerEnd(screen.screenId);
    return Text::ToLower(screen.flow) == "settlement";
}

// Share of the roi's pixels whose RGB lies inside min..max (inclusive).
double ColorRatio(const TaskEngine::TaskFrameSnapshot& frame, const TaskEngine::TaskRoi& roi,
    const std::array<int, 3>& min, const std::array<int, 3>& max)
{
    if (frame.width <= 0 || frame.height <= 0
        || frame.rgbaPixels.size() != static_cast<std::size_t>(frame.width) * frame.height * 4)
        return 0.0;
    const auto scaleX = frame.width / static_cast<double>(kReferenceWidth);
    const auto scaleY = frame.height / static_cast<double>(kReferenceHeight);
    const int left = std::clamp(static_cast<int>(std::lround(roi.x * scaleX)), 0, frame.width);
    const int top = std::clamp(static_cast<int>(std::lround(roi.y * scaleY)), 0, frame.height);
    const int right = std::clamp(static_cast<int>(std::lround((roi.x + roi.width) * scaleX)), left, frame.width);
    const int bottom = std::clamp(static_cast<int>(std::lround((roi.y + roi.height) * scaleY)), top, frame.height);
    std::size_t total = 0;
    std::size_t inside = 0;
    for (int y = top; y < bottom; ++y)
        for (int x = left; x < right; ++x)
        {
            const auto* pixel = &frame.rgbaPixels[(static_cast<std::size_t>(y) * frame.width + x) * 4];
            ++total;
            bool match = true;
            for (int channel = 0; channel < 3; ++channel)
                match = match && pixel[channel] >= min[channel] && pixel[channel] <= max[channel];
            if (match) ++inside;
        }
    return total == 0 ? 0.0 : static_cast<double>(inside) / static_cast<double>(total);
}

// Reading order for a region of one or more text rows: detections whose vertical
// centres are within half a glyph height share a row, rows top to bottom, each left to right.
std::string JoinTextByRows(const std::vector<TaskEngine::TaskOcrDetection>& detections)
{
    std::vector<TaskEngine::TaskOcrDetection> ordered;
    for (const auto& detection : detections)
        if (!detection.text.empty()) ordered.push_back(detection);
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& left, const auto& right) {
        return left.CenterY() < right.CenterY();
    });
    std::vector<std::vector<TaskEngine::TaskOcrDetection>> rows;
    for (const auto& detection : ordered)
    {
        if (!rows.empty())
        {
            const auto& last = rows.back().front();
            const int tolerance = (std::max)(4, (std::max)(last.height, detection.height) / 2);
            if (std::abs(detection.CenterY() - last.CenterY()) <= tolerance)
            {
                rows.back().push_back(detection);
                continue;
            }
        }
        rows.push_back({detection});
    }
    std::string text;
    for (auto& row : rows)
    {
        std::stable_sort(row.begin(), row.end(), [](const auto& left, const auto& right) { return left.x < right.x; });
        for (const auto& detection : row)
        {
            if (!text.empty()) text.push_back(' ');
            text += detection.text;
        }
    }
    return text;
}

std::string JoinText(const std::vector<TaskEngine::TaskOcrDetection>& detections)
{
    std::vector<TaskEngine::TaskOcrDetection> ordered = detections;
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& left, const auto& right) {
        if (left.y != right.y) return left.y < right.y;
        return left.x < right.x;
    });
    std::string text;
    for (const auto& detection : ordered)
    {
        if (detection.text.empty()) continue;
        if (!text.empty()) text.push_back(' ');
        text += detection.text;
    }
    return text;
}

double DetectionConfidence(const std::vector<TaskEngine::TaskOcrDetection>& detections)
{
    double confidence = 1.0;
    bool found = false;
    for (const auto& detection : detections)
    {
        if (detection.text.empty() || !std::isfinite(detection.confidence)) continue;
        confidence = std::min(confidence, std::clamp(detection.confidence, 0.0, 1.0));
        found = true;
    }
    return found ? confidence : 0.0;
}

// Reads white lettering on a colored badge: isolate the white text, enlarge it
// and read only this captured frame. Tesseract reads nothing from these raw
// crops (its per-channel Otsu threshold merges the letters with the badge), so
// every platform reads the same processed image. Empty when the frame changed.
struct ProcessedText
{
    std::string text;
    double confidence{};
};

std::optional<ProcessedText> ReadWhiteText(TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame,
    const TaskEngine::TaskRoi& roi)
{
    if (!frame || frame->width <= 0 || frame->height <= 0
        || frame->grayPixels.size() != static_cast<std::size_t>(frame->width) * frame->height
        || frame->rgbaPixels.size() != frame->grayPixels.size() * 4)
        return ProcessedText{};
    const auto crop = Resources::crop_image(ToVisionImage(*frame),
        static_cast<int>(std::lround(roi.x * frame->width / static_cast<double>(kReferenceWidth))),
        static_cast<int>(std::lround(roi.y * frame->height / static_cast<double>(kReferenceHeight))),
        static_cast<int>(std::lround(roi.width * frame->width / static_cast<double>(kReferenceWidth))),
        static_cast<int>(std::lround(roi.height * frame->height / static_cast<double>(kReferenceHeight))));
    UmaColorRule whiteText{};
    whiteText.minimum_red = whiteText.minimum_green = whiteText.minimum_blue = 220;
    whiteText.maximum_red = whiteText.maximum_green = whiteText.maximum_blue = 255;
    whiteText.minimum_red_green = whiteText.minimum_green_blue = -35;
    whiteText.maximum_red_green = whiteText.maximum_green_blue = 35;
    const auto masked = Vision::binarize_color(crop, whiteText);
    const auto enlarged = Resources::resize_image(masked, masked.width * 4, masked.height * 4);
    const auto detections = context.RecognizeImageText(enlarged, "en-US");
    if (!SameFrame(context, frame) || context.IsCancelled()) return std::nullopt;
    return ProcessedText{JoinText(detections), DetectionConfidence(detections)};
}

// Reads the white digits inside roi with the numeric reader (the same
// Tesseract worker on every platform), or digits of the given color range.
// Empty optional when the frame changed.
std::optional<Recognition::NumericOcrBatchReading> ReadWhiteDigits(TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame,
    const TaskEngine::TaskRoi& roi, const std::string& key,
    const CareerOcrRegionDefinition* colorRange = nullptr)
{
    if (!frame || frame->width <= 0 || frame->height <= 0
        || frame->grayPixels.size() != static_cast<std::size_t>(frame->width) * frame->height
        || frame->rgbaPixels.size() != frame->grayPixels.size() * 4)
        return Recognition::NumericOcrBatchReading{};
    const auto crop = Resources::crop_image(ToVisionImage(*frame),
        static_cast<int>(std::lround(roi.x * frame->width / static_cast<double>(kReferenceWidth))),
        static_cast<int>(std::lround(roi.y * frame->height / static_cast<double>(kReferenceHeight))),
        static_cast<int>(std::lround(roi.width * frame->width / static_cast<double>(kReferenceWidth))),
        static_cast<int>(std::lround(roi.height * frame->height / static_cast<double>(kReferenceHeight))));
    UmaColorRule whiteDigits{};
    whiteDigits.minimum_red = whiteDigits.minimum_green = whiteDigits.minimum_blue = 220;
    whiteDigits.maximum_red = whiteDigits.maximum_green = whiteDigits.maximum_blue = 255;
    whiteDigits.minimum_red_green = whiteDigits.minimum_green_blue = -35;
    whiteDigits.maximum_red_green = whiteDigits.maximum_green_blue = 35;
    if (colorRange && colorRange->hasColorRange)
    {
        whiteDigits.minimum_red = colorRange->colorMin[0];
        whiteDigits.minimum_green = colorRange->colorMin[1];
        whiteDigits.minimum_blue = colorRange->colorMin[2];
        whiteDigits.maximum_red = colorRange->colorMax[0];
        whiteDigits.maximum_green = colorRange->colorMax[1];
        whiteDigits.maximum_blue = colorRange->colorMax[2];
        whiteDigits.minimum_red_green = whiteDigits.minimum_green_blue = -255;
        whiteDigits.maximum_red_green = whiteDigits.maximum_green_blue = 255;
    }
    const auto readings = context.RecognizeNumericImages({{key, Vision::binarize_color(crop, whiteDigits),
        (std::numeric_limits<int>::max)(), false, Recognition::NumericOcrFormat::UnsignedInteger}});
    if (!SameFrame(context, frame) || context.IsCancelled()) return std::nullopt;
    const auto found = readings.find(key);
    return found != readings.end() ? found->second : Recognition::NumericOcrBatchReading{};
}

// Fallback for outlined mood badges (e.g. orange NORMAL pill) when raw OCR
// misses the lettering on Tesseract or older Apple Vision models.
std::optional<std::pair<std::string, double>> ReadMoodFallback(
    TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame,
    const TaskEngine::TaskRoi& roi)
{
    if (!SameFrame(context, frame) || context.IsCancelled()) return std::nullopt;
    try
    {
        // The orange Normal badge loses all lettering without the white mask.
        const auto processed = ReadWhiteText(context, frame, roi);
        if (!processed) return std::nullopt;
        if (processed->confidence > 0.0 && CareerObservationReader::ParseMood(processed->text))
            return std::pair<std::string, double>{processed->text, processed->confidence};
        context.Log("DEBUG", "Career mood processed crop remained unreadable: " + processed->text);
    }
    catch (...) {}
    return std::nullopt;
}

std::optional<std::pair<int, double>> ReadCountdownFallback(
    TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame,
    const CareerOcrRegionDefinition& region)
{
    if (!frame || frame->width <= 0 || frame->height <= 0
        || frame->grayPixels.size() < static_cast<std::size_t>(frame->width) * frame->height)
        return std::nullopt;
    const auto image = ToVisionImage(*frame);
    const auto cropRegion = [&](const TaskEngine::TaskRoi& roi) {
        return Resources::crop_image(image,
            static_cast<int>(std::lround(roi.x * frame->width / static_cast<double>(kReferenceWidth))),
            static_cast<int>(std::lround(roi.y * frame->height / static_cast<double>(kReferenceHeight))),
            static_cast<int>(std::lround(roi.width * frame->width / static_cast<double>(kReferenceWidth))),
            static_cast<int>(std::lround(roi.height * frame->height / static_cast<double>(kReferenceHeight))));
    };
    // Every platform reads these outlined digits with the same numeric reader:
    // text OCR misreads them (Vision 11 as 17, Tesseract a recolored 11 as 1).
    try
    {
        if (!region.numericRoi || !SameFrame(context, frame) || context.IsCancelled()) return std::nullopt;
        const auto rawCrop = cropRegion(*region.numericRoi);
        UmaColorRule whiteDigits{};
        whiteDigits.minimum_red = whiteDigits.minimum_green = whiteDigits.minimum_blue = 220;
        whiteDigits.maximum_red = whiteDigits.maximum_green = whiteDigits.maximum_blue = 255;
        whiteDigits.minimum_red_green = whiteDigits.minimum_green_blue = -35;
        whiteDigits.maximum_red_green = whiteDigits.maximum_green_blue = 35;
        auto crop = Vision::binarize_color(rawCrop, whiteDigits);
        // Some scenario phases paint coloured digits on a white card instead of white
        // digits on a coloured shell; then the white pixels are the background.
        const auto whitePixels = std::count(crop.gray.begin(), crop.gray.end(), std::uint8_t{0});
        // The card's own edge is cleared so it is not read as a glyph.
        if (whitePixels * 2 > static_cast<std::ptrdiff_t>(crop.gray.size()))
            for (int y = 0; y < crop.height; ++y)
                for (int x = 0; x < crop.width; ++x)
                {
                    const auto index = static_cast<std::size_t>(y) * crop.width + x;
                    const bool edge = x < 2 || y < 2 || x >= crop.width - 2 || y >= crop.height - 2;
                    const auto value = static_cast<std::uint8_t>(edge ? 255 : 255 - crop.gray[index]);
                    crop.gray[index] = value;
                    crop.rgba[index * 4] = crop.rgba[index * 4 + 1] = crop.rgba[index * 4 + 2] = value;
                }
        // Trim excess white margins around narrow digits (e.g. "1" / "11"):
        // Tesseract misreads them as "T"/"i"/"]" when centered inside a wide ROI.
        int minX = crop.width;
        int minY = crop.height;
        int maxX = -1;
        int maxY = -1;
        for (int y = 0; y < crop.height; ++y)
            for (int x = 0; x < crop.width; ++x)
                if (crop.gray[static_cast<std::size_t>(y) * crop.width + x] == 0)
                {
                    minX = (std::min)(minX, x);
                    minY = (std::min)(minY, y);
                    maxX = (std::max)(maxX, x);
                    maxY = (std::max)(maxY, y);
                }
        if (maxX >= minX && maxY >= minY)
        {
            const int inkWidth = maxX - minX + 1;
            const int inkHeight = maxY - minY + 1;
            const int pad = (std::max)(4, inkHeight / 8);
            Vision::GrayImage tight;
            tight.width = inkWidth + pad * 2;
            tight.height = inkHeight + pad * 2;
            tight.gray.assign(static_cast<std::size_t>(tight.width) * tight.height, 255);
            tight.rgba.assign(tight.gray.size() * 4u, 255);
            for (int y = minY; y <= maxY; ++y)
                for (int x = minX; x <= maxX; ++x)
                {
                    const auto value = crop.gray[static_cast<std::size_t>(y) * crop.width + x];
                    const auto dst = static_cast<std::size_t>(y - minY + pad) * tight.width + (x - minX + pad);
                    tight.gray[dst] = value;
                    tight.rgba[dst * 4u] = tight.rgba[dst * 4u + 1u] = tight.rgba[dst * 4u + 2u] = value;
                }
            crop = std::move(tight);
        }
        if (!SameFrame(context, frame) || context.IsCancelled()) return std::nullopt;
        const auto readings = context.RecognizeNumericImages({
            {"objective.turns_left", crop, (std::numeric_limits<int>::max)(), false,
                Recognition::NumericOcrFormat::UnsignedInteger},
            {"objective.turns_left_card", cropRegion(region.roi), (std::numeric_limits<int>::max)(), false,
                Recognition::NumericOcrFormat::UnsignedInteger}});
        if (!SameFrame(context, frame) || context.IsCancelled()) return std::nullopt;
        const auto found = readings.find("objective.turns_left");
        const auto card = readings.find("objective.turns_left_card");
        if (found == readings.end() && card == readings.end())
        {
            // The numeric reader itself is unavailable; text is the only evidence left.
            const auto detections = context.RecognizeText("en-US", region.roi);
            if (!SameFrame(context, frame) || context.IsCancelled()) return std::nullopt;
            if (const auto value = CareerObservationReader::ParseObjectiveTurnsLeft(JoinText(detections)))
                return std::pair<int, double>{*value, DetectionConfidence(detections)};
        }
        if (found != readings.end() && card != readings.end() && found->second.value && card->second.value
            && found->second.value != card->second.value)
            return std::nullopt;
        if (found != readings.end() && found->second.value && *found->second.value >= 0)
            return std::pair<int, double>{*found->second.value, 0.82};
        if (card != readings.end() && card->second.value && *card->second.value >= 0)
            return std::pair<int, double>{*card->second.value, 0.82};
        context.Log("DEBUG", "Career countdown numeric fallback remained unreadable: digits="
            + (found != readings.end() ? found->second.rawText + " " + found->second.failureReason : std::string("unavailable"))
            + "; card=" + (card != readings.end() ? card->second.rawText + " " + card->second.failureReason : std::string("unavailable")));
        return std::nullopt;
    }
    catch (const std::exception& error)
    {
        context.Log("DEBUG", std::string("Career countdown fallback could not read this frame: ") + error.what());
        return std::nullopt;
    }
}

std::optional<CareerDomain::ObservedValue<bool>> ReadInfirmaryAvailability(
    TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame,
    const CareerVisualResources& resources)
{
    const auto* available = resources.FindAsset("career.infirmary.available");
    const auto* unavailable = resources.FindAsset("career.infirmary.unavailable");
    const auto* region = resources.FindRegion("career.infirmary.button");
    if (!available || !unavailable || !region) return std::nullopt;
    try
    {
        const double threshold = region->at("threshold").get<double>();
        const auto& metadata = region->at("metadata");
        const double scoreGap = metadata.at("scoreGap").get<double>();
        const auto& rois = metadata.at("buttonRois");
        if (!std::isfinite(threshold) || threshold < 0 || threshold > 1
            || !std::isfinite(scoreGap) || scoreGap < 0 || !rois.is_array() || rois.empty()) return std::nullopt;
        for (const auto& bounds : rois)
        {
            if (!bounds.is_array() || bounds.size() != 4
                || !std::all_of(bounds.begin(), bounds.end(), [](const auto& value) { return value.is_number_integer(); }))
                return std::nullopt;
            const TaskEngine::TaskRoi roi{bounds[0].get<int>(), bounds[1].get<int>(), bounds[2].get<int>(), bounds[3].get<int>()};
            if (roi.x < 0 || roi.y < 0 || roi.width <= 0 || roi.height <= 0
                || roi.x > kReferenceWidth - roi.width || roi.y > kReferenceHeight - roi.height) return std::nullopt;
            // main compares colored active/inactive lettering in the two
            // authored positions, including the summer-camp shifted button.
            const auto active = context.MatchTemplateAdvanced(available->path, threshold, roi,
                "MatchTemplateColor", kReferenceWidth, kReferenceHeight, {});
            if (!SameFrame(context, frame)) return std::nullopt;
            if (!active.found) continue;
            const auto inactive = context.MatchTemplateAdvanced(unavailable->path, 0, roi,
                "MatchTemplateColor", kReferenceWidth, kReferenceHeight, {});
            if (!SameFrame(context, frame)) return std::nullopt;
            if (active.score >= inactive.score + scoreGap)
                return CareerDomain::ObservedValue<bool>::Make(true, active.score,
                    CareerDomain::ObservationSource::TemplateMatch, "authored colored infirmary button score gap");
        }
        return CareerDomain::ObservedValue<bool>::Make(false, threshold,
            CareerDomain::ObservationSource::TemplateMatch, "no active infirmary button in its authored regions");
    }
    catch (const std::exception& error)
    {
        context.Log("DEBUG", std::string("Infirmary visual policy is unavailable: ") + error.what());
        return std::nullopt;
    }
}

} // namespace

CareerScreenObserver::CareerScreenObserver()
    : CareerScreenObserver(CareerRuntimeConfig{})
{
}

CareerScreenObserver::CareerScreenObserver(std::shared_ptr<CareerVisualResources> resources)
    : m_resources(std::move(resources))
{
    if (!m_resources)
        return;
    try
    {
        auto const* source = m_resources->GetScenarioDocument("events");
        if (!source) return;
        auto const& document = *source;
        if (!document.is_object() || !document.contains("events") || !document["events"].is_array())
            return;
        for (const auto& event : document["events"])
        {
            if (!event.is_object() || !event.contains("eventId") || !event["eventId"].is_string()
                || !event.contains("title") || !event["title"].is_string())
                continue;
            const auto title = NormalizeText(event["title"].get<std::string>());
            const auto id = event["eventId"].get<std::string>();
            if (!title.empty() && !id.empty())
            {
                m_eventIdsByNormalizedTitle.emplace(title, id);
                if (event.contains("ocrTitle") && event["ocrTitle"].is_object())
                {
                    auto const& recognition = event["ocrTitle"];
                    auto const screenId = recognition.value("screenId", std::string{});
                    auto const actionId = recognition.value("actionId", std::string{});
                    if (!screenId.empty() && !actionId.empty())
                        m_eventTitles.push_back({id, title, screenId, actionId});
                }
            }
        }
    }
    catch (...)
    {
        // The event catalog is optional metadata. Missing or malformed data
        // leaves the event transition recognizer on its visual signature.
    }
}

CareerScreenObserver::CareerScreenObserver(const CareerRuntimeConfig& config)
    : m_resources(std::make_shared<CareerVisualResources>(config))
{
}

void CareerScreenObserver::ResetForEntry() noexcept
{
    m_mainAnchorHint.reset();
    m_pendingConfirmationFrame.reset();
    m_careerStarted = false;
    m_settlementInProgress = false;
    m_returningHome = false;
    m_policy = {};
    m_mainTextCache.Clear();
    m_lastScreenId.clear();
}

void CareerScreenObserver::RememberObservation(const CareerDomain::CareerObservation& observation)
{
    m_pendingConfirmationFrame.reset();
    auto const* screen = m_resources ? m_resources->FindScreen(observation.screenId) : nullptr;
    if (!screen) return;
    auto const flow = Text::ToLower(screen->flow);
    if (flow == "main" || flow == "turn" || flow == "event" || flow == "race"
        || flow == "settlement" || flow == "skill") m_careerStarted = true;
    // The Complete Career entry page (and the goal page before it) can still
    // open Skills or a scenario menu; settlement starts once Complete Career is tapped.
    const auto id = Text::ToLower(screen->screenId);
    if (flow == "settlement" && id != "complete_career_entry" && id != "goal_incomplete")
        m_settlementInProgress = true;
    if (m_careerStarted && IsReturningHomeScreen(screen->screenId)) m_returningHome = true;
    if (Text::ToLower(screen->screenId) != "career_main" || Text::ToLower(m_lastScreenId) != "career_main")
        m_mainTextCache.Clear();
    m_lastScreenId = screen->screenId;
}

std::optional<int> CareerObservationReader::ParseObjectiveTurnsLeft(const std::string& text)
{
    if (text.empty())
        return std::nullopt;
    static const std::regex withUnit(
        R"((^|[^0-9])([0-9]+)\s*(turn|turns)(\s*\(s\))?\b)", std::regex::icase);
    static const std::regex standalone(R"(^\s*([0-9]+)\s*$)");
    std::smatch match;
    bool unitMatch = std::regex_search(text, match, withUnit);
    if (!unitMatch)
    {
        if (!std::regex_match(text, match, standalone))
            return std::nullopt;
    }
    try
    {
        const auto value = std::stoi(match.str(unitMatch ? 2 : 1));
        return value >= 0 ? std::optional<int>(value) : std::nullopt;
    }
    catch (...) { return std::nullopt; }
}

std::string CareerObservationReader::RowSemanticId(std::string semanticId, std::size_t row)
{
    constexpr std::string_view placeholder = "{row}";
    if (const auto at = semanticId.find(placeholder); at != std::string::npos)
        semanticId.replace(at, placeholder.size(), std::to_string(row));
    return semanticId;
}

std::optional<int> CareerObservationReader::ParseFansToGoal(const std::string& text)
{
    if (text.empty())
        return std::nullopt;
    static const std::regex fansToGo(
        R"((^|[^0-9])([0-9][0-9,]{0,6})\s*fan(s)?(\s*\(s\))?\s*to\s*go\b)",
        std::regex::icase);
    std::smatch match;
    if (!std::regex_search(text, match, fansToGo))
        return std::nullopt;
    auto digits = match.str(2);
    digits.erase(std::remove(digits.begin(), digits.end(), ','), digits.end());
    try
    {
        return std::clamp(std::stoi(digits), 0, 9999999);
    }
    catch (...) { return std::nullopt; }
}

CareerDomain::CareerObservation CareerScreenObserver::Observe(
    TaskEngine::ITaskExecutionContext& context)
{
    return ObserveScreens(context, {});
}

CareerDomain::CareerObservation CareerScreenObserver::ObserveCareer(TaskEngine::ITaskExecutionContext& context)
{
    std::vector<std::string> screens;
    if (m_resources)
        for (auto const& screen : m_resources->GetScreens())
        {
            auto const flow = Text::ToLower(screen.flow);
            if ((flow != "entry" && flow != "normal" && flow != "independent" && !IsHomeScreen(screen.screenId))
                || (m_returningHome && IsHomeScreen(screen.screenId)))
                screens.push_back(screen.screenId);
        }
    screens.push_back("career_skills");
    return ObserveScreens(context, screens, !m_careerStarted);
}

CareerDomain::CareerObservation CareerScreenObserver::ObserveScreens(
    TaskEngine::ITaskExecutionContext& context, const std::vector<std::string>& screenIds, bool allowResume)
{
    return ObserveScreensCore(context, screenIds, allowResume, {}, false);
}

CareerDomain::CareerObservation CareerScreenObserver::ObserveTransition(
    TaskEngine::ITaskExecutionContext& context, const CareerTransitionContext& transition,
    std::shared_ptr<const TaskEngine::TaskFrameSnapshot> seed)
{
    if (transition.candidates.empty()) return {};
    const bool declinedRetryResultExpected = Text::ToLower(transition.sourceScreenId) == "race_retry_dialog"
        && (Text::ToLower(transition.semanticActionId) == "cancel"
            || Text::ToLower(transition.actionOutcome) == "race.retry.declined");
    // Scenario interrupt popups join the candidates they appear with.
    auto candidates = transition.candidates;
    if (m_resources)
        for (const auto& screen : m_resources->GetScreens())
        {
            if (!screen.interrupt || std::find(candidates.begin(), candidates.end(), screen.screenId) != candidates.end())
                continue;
            const bool appears = std::any_of(screen.appearsWith.begin(), screen.appearsWith.end(), [&](const auto& id) {
                return std::find(candidates.begin(), candidates.end(), id) != candidates.end();
            });
            if (appears) candidates.push_back(screen.screenId);
        }
    return ObserveScreensCore(context, candidates, false, std::move(seed), true,
        declinedRetryResultExpected);
}

namespace
{
// Thrown when the device frame changes while one frame's evidence is read.
struct FrameChanged
{
};

void RequireFrame(TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame)
{
    if (!SameFrame(context, frame)) throw FrameChanged{};
}

void RequireMatchFrame(TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame, const TaskEngine::TaskMatchResult& match)
{
    RequireFrame(context, frame);
    if (match.frameId != 0 && frame->frameId != 0 && match.frameId != frame->frameId) throw FrameChanged{};
}

std::string MarkerAlgorithm(const CareerTemplateDefinition& marker)
{
    return marker.requiresAlphaMatching ? std::string("MatchTemplateColor") : marker.algorithm;
}

bool HasText(const std::vector<TaskEngine::TaskOcrDetection>& detections, std::initializer_list<const char*> words)
{
    return std::any_of(detections.begin(), detections.end(), [&](auto const& detection) {
        auto const text = NormalizeText(detection.text);
        return std::any_of(words.begin(), words.end(), [&](auto const* word) { return text.find(word) != std::string::npos; });
    });
}
} // namespace

bool CareerScreenObserver::IsEligible(const CareerVisualScreenDefinition& screen,
    const std::vector<std::string>& screenIds, bool allowResume) const
{
    const auto id = Text::ToLower(screen.screenId);
    const auto last = Text::ToLower(m_lastScreenId);
    if (!screenIds.empty() && std::none_of(screenIds.begin(), screenIds.end(),
        [&](auto const& allowed) { return Text::ToLower(allowed) == id; }))
        return false;
    if (m_returningHome)
        return IsEligibleAfterSettlement(screen, true);
    if (m_settlementInProgress && !IsEligibleAfterSettlement(screen, false))
        return false;
    if (m_careerStarted && IsHomeScreen(screen.screenId))
        return false;
    if (allowResume)
        return true;
    // Late settlement pages only follow the settlement chain that precedes them.
    if ((id == "follow_trainer_limit" || id == "follow_trainer_full" || id == "rewards_collected"
            || id == "all_rewards_earned" || id == "event_research_gauge" || id == "career_epithet"
            || id == "career_rating_record_updated" || id == "career_scenario_record"
            || id == "skill_evolution" || id == "skill_evolution_confirmation" || id == "skill_evolved")
        && !m_settlementInProgress)
        return false;
    if (id == "career_epithet" && last != "career_result_close" && last != "career_rating_record_updated"
        && last != "career_scenario_record" && last != "career_epithet")
        return false;
    if (id == "career_rating_record_updated" && last != "career_result_close" && last != "career_rating_record_updated"
        && last != "career_scenario_record")
        return false;
    if (id == "career_scenario_record" && last != "career_result_close" && last != "career_scenario_record"
        && last != "career_rating_record_updated")
        return false;
    if (!m_careerStarted)
        return true;
    // Goal banners are only credible after a race or while a goal probe is armed.
    const bool resumedRaceCompleted = m_policy.raceReplayCompleted && last == "race_runner";
    const bool probe = m_policy.goalProbeArmed || resumedRaceCompleted;
    if (id == "goal_objective_complete") return probe;
    if (id == "goal_update") return last == "goal_objective_complete";
    if (id == "goal_complete") return probe || last == "goal_objective_complete" || last == "goal_update";
    return true;
}

// Skill pages and purchase dialogs are catalog-backed overlays rather than
// static career profile screens. Recognize them for resume recovery.
std::optional<double> CareerScreenObserver::MatchSkillOverlay(TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame)
{
    for (const std::string marker : {"career.skill.learned.title", "career.skill.confirmation.title",
             "career.skill.exit.title"})
    {
        const bool confirmation = marker == "career.skill.confirmation.title";
        const auto match = MatchCatalogAsset(context, frame, *m_resources, marker, marker);
#if UMA_TEXT_OCR_TESSERACT // Compensates for Tesseract; Vision does not need it.
        bool found = match && match->found;
        if (!found && confirmation)
        {
            const auto* titleRegion = m_resources->FindRegion(marker);
            if (titleRegion && titleRegion->contains("roi"))
            {
                const auto bounds = (*titleRegion)["roi"].get<std::vector<int>>();
                found = bounds.size() == 4 && HasText(context.RecognizeText("en-US", ToRoi(bounds)), {"confirmation"});
            }
        }
        if (found)
        {
            // "Confirmation" is shared with Final Confirmation. It only
            // identifies a skill purchase together with its Learn button.
            if (confirmation)
            {
                const auto detections = context.RecognizeText("en-US");
                RequireFrame(context, frame);
                if (!HasText(detections, {"learn", "skill"})) continue;
            }
            return match ? match->score : 1.0;
        }
#else
        if (match && match->found)
        {
            // "Confirmation" is shared with Final Confirmation. It only
            // identifies a skill purchase together with its Learn button.
            if (confirmation)
            {
                const auto learn = MatchCatalogAsset(context, frame, *m_resources,
                    "career.skill.confirmation.learn", "career.skill.confirmation.learn");
                RequireFrame(context, frame);
                if (!learn || !learn->found) continue;
                const auto* learnRegion = m_resources->FindRegion("career.skill.confirmation.learn");
                if (!learnRegion || !learnRegion->contains("roi")) continue;
                const auto bounds = (*learnRegion)["roi"].get<std::vector<int>>();
                if (bounds.size() != 4) continue;
                const auto text = context.RecognizeText("en-US", ToRoi(bounds));
                RequireFrame(context, frame);
                if (std::none_of(text.begin(), text.end(), [](auto const& d) { return NormalizeText(d.text) == "learn"; }))
                    continue;
            }
            return match->score;
        }
#endif
        RequireFrame(context, frame);
    }
    return std::nullopt;
}

// Matches a screen's primary markers. Event pages may instead be identified by
// their OCR title plus the authored option glyph.
std::optional<double> CareerScreenObserver::MatchScreenMarkers(TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame, const CareerVisualScreenDefinition& screen,
    const std::optional<CareerClawMachineSettings>& clawSettings, bool declinedRetryResultExpected,
    ScreenSample& sample)
{
    const auto id = Text::ToLower(screen.screenId);
    std::optional<double> best;
    if (id.find("claw_machine") != std::string::npos && clawSettings)
    {
        const auto claw = MatchClawMarker(context, frame, screen, *clawSettings);
        RequireFrame(context, frame);
        if (claw && claw->found) best = claw->score;
    }
    else
    {
        for (const auto& marker : screen.templates)
        {
            const auto match = context.MatchTemplateAdvanced(
                marker.path, marker.threshold, marker.roi, MarkerAlgorithm(marker), kReferenceWidth, kReferenceHeight, {});
            RequireMatchFrame(context, frame, match);
            bool verified = match.found;
            if (verified && id == "event_choice")
            {
                // The Effects crop has a large white backing. A high
                // correlation alone can match unrelated white panels.
                const auto image = context.LoadTemplateImage(marker.path);
                verified = image && HasMatchingGlyphColors(*frame, *image, match, marker.threshold);
            }
            if (verified && (!best || match.score > *best)) best = match.score;
            if (best && *best >= 0.985) break;
        }
    }
    if (!best && Text::ToLower(screen.flow) == "event")
        best = MatchEventByTitle(context, frame, screen, sample);
    // View Results and declining a retry can both omit Replay. The visible
    // Next marker is sufficient only within those proven race transitions;
    // never persist this fallback into an unrelated page.
    if (!best && id == "race_runner_result" && !screen.requiredTemplates.empty()
        && ((m_policy.raceRunnerResultExpected && Text::ToLower(m_lastScreenId) == "race_runner") || declinedRetryResultExpected))
    {
        const auto& marker = screen.requiredTemplates.front();
        const auto next = context.MatchTemplateAdvanced(marker.path, marker.threshold, marker.roi,
            MarkerAlgorithm(marker), kReferenceWidth, kReferenceHeight, {});
        RequireMatchFrame(context, frame, next);
        if (next.found) best = next.score;
    }
    return best;
}

std::optional<double> CareerScreenObserver::MatchEventByTitle(TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame, const CareerVisualScreenDefinition& screen,
    ScreenSample& sample)
{
    const auto id = Text::ToLower(screen.screenId);
    const auto titleRegion = std::find_if(screen.ocrRegions.begin(), screen.ocrRegions.end(),
        [](auto const& region) { return Text::ToLower(region.semanticId) == "event.title"; });
    const bool hasCatalogTitles = std::any_of(m_eventTitles.begin(), m_eventTitles.end(),
        [&](auto const& definition) { return Text::ToLower(definition.screenId) == id; });
    const auto title = titleRegion != screen.ocrRegions.end() && hasCatalogTitles
        ? JoinText(context.RecognizeText("en-US", titleRegion->roi)) : std::string{};
    RequireFrame(context, frame);
    const auto normalizedTitle = NormalizeText(title);
    if (normalizedTitle.empty()) return std::nullopt;
    for (auto const& definition : m_eventTitles)
    {
        if (Text::ToLower(definition.screenId) != id || normalizedTitle != definition.title) continue;
        auto const* action = m_resources->FindAction(screen.screenId, definition.actionId);
        auto const* task = action ? m_resources->FindExecutionTask(action->taskName) : nullptr;
        if (!task || !task->templatePath || !task->roi || task->roi->size() < 4) continue;
        // Match the authored colored option glyph, excluding a grayscale-only
        // correlation with dialogue clothing.
        auto const match = context.MatchTemplateAdvanced(*task->templatePath, task->templateThreshold,
            ToRoi(*task->roi), "MatchTemplateColor", kReferenceWidth, kReferenceHeight, {});
        RequireFrame(context, frame);
        if (!match.found) continue;
        auto const image = context.LoadTemplateImage(*task->templatePath);
        if (!image || !HasMatchingGlyphColors(*frame, *image, match, task->templateThreshold)) continue;
        sample.eventId = definition.eventId;
        sample.eventTitle = title;
        sample.eventActionId = definition.actionId;
        return match.score;
    }
    return std::nullopt;
}

// Confirms a marker match with the screen's secondary evidence.
bool CareerScreenObserver::VerifyScreen(TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame, const CareerVisualScreenDefinition& screen,
    bool eventIdentified)
{
    const auto id = Text::ToLower(screen.screenId);
    // Scenario/trainee/legacy selection retain the selected Home tab. The tab
    // alone is not proof that the Career entry button is still available.
    if (id == "home")
    {
        const auto* entry = m_resources->FindAction("home", "home.career");
        const auto entryMatch = entry
            ? TaskEngine::RecognitionPipeline::EvaluateSameFrameMonitors(
                m_resources->GetExecutionDefinition(), {entry->taskName}, context)
            : std::nullopt;
        RequireFrame(context, frame);
        if (!entryMatch) return false;
    }

    if (id != "goal_complete")
    {
        for (const auto& marker : screen.requiredTemplates)
        {
            const auto algorithm = MarkerAlgorithm(marker);
            TaskEngine::TaskMatchResult required;
            // The main Training button stays in place across turns. This is a
            // search hint, not cached visual proof: rematch each frame and fall
            // back to the full authored ROI on miss.
            const auto& hint = m_mainAnchorHint;
            if (id == "career_main" && marker.roi && hint && hint->path == marker.path
                && hint->width == frame->width && hint->height == frame->height
                && hint->session == frame->sessionGeneration && hint->geometry == frame->geometryGeneration
                && hint->match.referenceWidth == kReferenceWidth && hint->match.referenceHeight == kReferenceHeight)
            {
                const auto& old = hint->match;
                const int left = (std::max)(marker.roi->x, old.x - 8);
                const int top = (std::max)(marker.roi->y, old.y - 8);
                const int right = (std::min)(marker.roi->x + marker.roi->width, old.x + old.width + 8);
                const int bottom = (std::min)(marker.roi->y + marker.roi->height, old.y + old.height + 8);
                if (old.width > 0 && old.height > 0 && right > left && bottom > top)
                    required = context.MatchTemplateAdvanced(marker.path, marker.threshold,
                        TaskEngine::TaskRoi{left, top, right - left, bottom - top}, algorithm, kReferenceWidth, kReferenceHeight, {});
            }
            if (!required.found && SameFrame(context, frame))
                required = context.MatchTemplateAdvanced(marker.path, marker.threshold, marker.roi, algorithm, kReferenceWidth, kReferenceHeight, {});
            RequireMatchFrame(context, frame, required);
            if (!required.found) return false;
            if (id == "career_main")
                m_mainAnchorHint = MainAnchorHint{marker.path, required, frame->width, frame->height,
                    frame->sessionGeneration, frame->geometryGeneration};
        }
    }
    // career_main requires its header and action button together; this rejects
    // race and overlay frames which retain the shared Career title.
    if (id == "career_main" && screen.requiredTemplates.empty()) return false;

    if (!screen.verifyRequiredText || screen.requiredText.empty() || id == "goal_complete" || eventIdentified)
        return true;
    const auto detections = context.RecognizeText("en-US");
    RequireFrame(context, frame);
    if (id == "career_main") return true;
    const bool allMatch = std::all_of(screen.requiredText.begin(), screen.requiredText.end(),
        [&](const auto& text) { return ContainsExpectedText(detections, text); });
#if UMA_TEXT_OCR_TESSERACT // Compensates for Tesseract; Vision does not need it.
    if (!allMatch && id == "career_skills")
        return ContainsExpectedText(detections, "Obtained") || ContainsExpectedText(detections, "Learn")
            || ContainsExpectedText(detections, "Skill") || ContainsExpectedText(detections, "Hint Lvl")
            || ContainsExpectedText(detections, "OFF");
#endif
    return allMatch;
}

CareerScreenObserver::ScreenSample CareerScreenObserver::Recognize(TaskEngine::ITaskExecutionContext& context,
    std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& seed, const std::vector<std::string>& screenIds,
    bool allowResume, bool declinedRetryResultExpected)
{
    ScreenSample sample;
    const bool reuseSeed = seed && SameFrame(context, seed);
    if (!reuseSeed && !context.CaptureScreen())
    {
        sample.frameChanged = true;
        return sample;
    }
    sample.frame = reuseSeed ? std::move(seed) : context.GetCurrentFrame();
    seed.reset();
    sample.capturedAt = std::chrono::steady_clock::now();
    if (!sample.frame || sample.frame->width <= 0 || sample.frame->height <= 0)
    {
        sample.frameChanged = true;
        context.Log("ERROR", "Career observation capture did not expose a stable frame snapshot.");
        return sample;
    }

    CoordinateScope coordinates(context);
    std::optional<CareerClawMachineSettings> clawSettings;
    try
    {
        clawSettings = CareerClawMachineSettings::FromJson(m_resources->GetProfileOptions());
    }
    catch (const std::exception& error)
    {
        context.Log("ERROR", std::string("Claw profile settings are invalid: ") + error.what());
    }

    try
    {
        if (IsEligible(m_skillRecoveryScreen, screenIds, allowResume))
        {
            if (const auto score = MatchSkillOverlay(context, sample.frame))
            {
                sample.screen = &m_skillRecoveryScreen;
                sample.score = *score;
                return sample;
            }
        }
        // Screens are already ordered by recognition priority.
        for (const auto& screen : m_resources->GetScreens())
        {
            if (screen.templates.empty() || !IsEligible(screen, screenIds, allowResume)) continue;
            sample.eventId.reset();
            sample.eventTitle.reset();
            sample.eventActionId.reset();
            const auto score = MatchScreenMarkers(context, sample.frame, screen, clawSettings,
                declinedRetryResultExpected, sample);
            if (!score || !VerifyScreen(context, sample.frame, screen, sample.eventId.has_value())) continue;
            sample.screen = &screen;
            sample.score = *score;
            return sample;
        }
        RequireFrame(context, sample.frame);
    }
    catch (const FrameChanged&)
    {
        sample.frameChanged = true;
    }
    return sample;
}

void CareerScreenObserver::ReadScreenDetails(TaskEngine::ITaskExecutionContext& context,
    const std::shared_ptr<const TaskEngine::TaskFrameSnapshot>& frame, const CareerVisualScreenDefinition& screen,
    bool minimumDetails, CareerDomain::CareerObservation& observation)
{
    const auto id = Text::ToLower(screen.screenId);
    auto regions = screen.ocrRegions;
    if (screen.rows)
    {
        const auto rows = m_resources->FindRows(*screen.rows, context);
        RequireFrame(context, frame);
        for (std::size_t row = 0; row < rows.size(); ++row)
        {
            observation.listRowPositions.push_back(rows[row].y);
            for (auto region : screen.rows->ocrRegions)
            {
                region.semanticId = CareerObservationReader::RowSemanticId(region.semanticId, row + 1);
                const int shift = rows[row].y - screen.rows->anchorY;
                region.roi.y += shift;
                if (region.numericRoi) region.numericRoi->y += shift;
                regions.push_back(std::move(region));
            }
        }
    }
    for (const auto& region : regions)
    {
        const auto& roi = region.roi;
        if (roi.width <= 0 || roi.height <= 0) continue;
        const auto semantic = Text::ToLower(region.semanticId);
        // Scenario regions are always read: a scenario screen's decision depends on them.
        if (minimumDetails && id != "career_main" && semantic != "event.title" && semantic != "race.day_status"
            && !semantic.starts_with("scenario."))
            continue;
        if (semantic.starts_with("scenario.flag."))
        {
            observation.scenarioFlags[semantic.substr(std::string("scenario.flag.").size())] =
                ColorRatio(*frame, roi, region.colorMin, region.colorMax) >= region.minRatio;
            continue;
        }
        if (semantic.starts_with("scenario.text."))
        {
            auto detections = context.RecognizeText("en-US", roi);
            RequireFrame(context, frame);
            observation.scenarioTexts[semantic.substr(std::string("scenario.text.").size())] = JoinTextByRows(detections);
            continue;
        }
        std::string text;
        double confidence = 0.0;
        const bool cacheEligible = id == "career_main"
            && (semantic == "scenario.phase" || semantic == "objective.turns_left"
                || semantic == "objective.title" || semantic == "mood.current");
        if (semantic.starts_with("scenario.value."))
        {
            // A declared scenario number: zero when the region's zeroText
            // appears (e.g. "GR begins after this turn"), otherwise the white
            // digits in numericRoi. Text OCR alone misreads them (12 as "] 2").
            // Without zeroText only the digits matter.
            const auto processed = region.zeroText.empty()
                ? std::optional<ProcessedText>{ProcessedText{}} : ReadWhiteText(context, frame, roi);
            if (!processed) throw FrameChanged{};
            std::optional<int> value;
            double valueConfidence = 0.0;
            if (processed->confidence > 0.0
                && std::any_of(region.zeroText.begin(), region.zeroText.end(), [&](const std::string& zero) {
                       return NormalizeText(processed->text).find(NormalizeText(zero)) != std::string::npos;
                   }))
            {
                value = 0;
                valueConfidence = processed->confidence;
            }
            else if (region.numericRoi)
            {
                const auto digits = ReadWhiteDigits(context, frame, *region.numericRoi, semantic, &region);
                if (!digits) throw FrameChanged{};
                if (digits->value && *digits->value >= 0)
                {
                    value = digits->value;
                    valueConfidence = 0.82;
                }
                else
                    context.Log("DEBUG", "Career " + semantic + " unreadable: text=" + processed->text
                        + "; digits=" + digits->rawText + " " + digits->failureReason);
            }
            if (value)
                observation.scenarioValues[semantic.substr(std::string("scenario.value.").size())] =
                    CareerDomain::ObservedValue<int>::Make(*value, valueConfidence,
                        CareerDomain::ObservationSource::Ocr, processed->text);
            continue;
        }
        if (!cacheEligible || !m_mainTextCache.TryGet(semantic, *frame, roi, text, &confidence))
        {
            auto detections = context.RecognizeText("en-US", roi);
            RequireFrame(context, frame);
            text = JoinText(detections);
            confidence = DetectionConfidence(detections);
            if (cacheEligible && confidence > 0.0 && !text.empty())
                m_mainTextCache.Remember(semantic, *frame, roi, text, confidence);
        }
        if (semantic == "mood.current" && (confidence <= 0.0 || !CareerObservationReader::ParseMood(text)))
        {
            const auto fallback = ReadMoodFallback(context, frame, roi);
            if (!SameFrame(context, frame) || context.IsCancelled()) throw FrameChanged{};
            if (fallback)
            {
                std::tie(text, confidence) = *fallback;
                m_mainTextCache.Remember(semantic, *frame, roi, text, confidence);
                context.Log("DEBUG", "Career mood recovered from processed crop: " + text
                    + "; confidence=" + std::to_string(confidence));
            }
        }
        if (confidence <= 0.0) continue;
        using Source = CareerDomain::ObservationSource;
        if (semantic == "scenario.phase")
        {
            if (auto parsed = CareerObservationReader::ParseTurnPosition(text))
            {
                observation.turnPositionText = parsed->label;
                observation.turnIndexEvidence = CareerDomain::ObservedValue<int>::Make(
                    parsed->turnIndex, confidence, Source::Ocr, text);
            }
        }
        // objective.turns_left is read by ReadCountdownFallback's numeric
        // reader on every platform: text OCR misreads these outlined digits
        // (Tesseract reads a recolored 11 as 1, Vision 11 as 17).
        // Quick mode may arrive directly at the mandatory Race List. Its Race Day
        // card proves the countdown has reached zero; a generic optional Race
        // List must not supply this evidence.
        else if (semantic == "race.day_status" && id == "race_list" && NormalizeText(text) == "raceday")
        {
            observation.turnsToGoal = 0;
            observation.turnsToGoalEvidence = CareerDomain::ObservedValue<int>::Make(0, confidence, Source::Ocr, text);
        }
        else if ((semantic == "objective.title" || semantic == "race.objective") && !text.empty())
        {
            observation.goalText = text;
            observation.goalTextEvidence = CareerDomain::ObservedValue<std::string>::Make(text, confidence, Source::Ocr);
            if (const auto fans = CareerObservationReader::ParseFansToGoal(text))
            {
                observation.fansToGoal = *fans;
                observation.fansToGoalEvidence = CareerDomain::ObservedValue<int>::Make(*fans, confidence, Source::Ocr, text);
            }
        }
        else if (semantic == "event.title" && !text.empty())
        {
            observation.eventTitle = text;
            const auto found = m_eventIdsByNormalizedTitle.find(NormalizeText(text));
            if (found != m_eventIdsByNormalizedTitle.end()) observation.eventId = found->second;
        }
        else if (semantic == "mood.current")
        {
            if (auto mood = CareerObservationReader::ParseMood(text))
            {
                observation.moodText = *mood;
                observation.moodEvidence = CareerDomain::ObservedValue<std::string>::Make(*mood, confidence, Source::Ocr, text);
            }
        }
    }
    if (id != "career_main")
        m_mainTextCache.Clear();

    if (observation.screenKind == CareerDomain::CareerScreenKind::MainTurn && !observation.turnsToGoalEvidence.IsReliable())
    {
        const auto region = std::find_if(screen.ocrRegions.begin(), screen.ocrRegions.end(),
            [](const auto& item) { return Text::ToLower(item.semanticId) == "objective.turns_left"; });
        if (region != screen.ocrRegions.end())
        {
            std::optional<std::pair<int, double>> fallback;
            std::string cached;
            double cachedConfidence = 0.0;
            if (m_mainTextCache.TryGet("objective.turns_left.fallback", *frame, region->roi, cached, &cachedConfidence))
            {
                if (const auto value = CareerObservationReader::ParseObjectiveTurnsLeft(cached))
                    fallback = std::pair<int, double>{*value, cachedConfidence};
            }
            else
                fallback = ReadCountdownFallback(context, frame, *region);
            if (fallback && fallback->second > 0.0)
            {
                observation.turnsToGoal = fallback->first;
                observation.turnsToGoalEvidence = CareerDomain::ObservedValue<int>::Make(
                    fallback->first, fallback->second, CareerDomain::ObservationSource::Ocr,
                    "processed crop of the dedicated objective countdown region");
                m_mainTextCache.Remember("objective.turns_left.fallback", *frame, region->roi,
                    std::to_string(fallback->first), fallback->second);
            }
        }
    }

    if (Text::ToLower(screen.flow) == "event")
    {
        const auto eventText = context.RecognizeText("en-US");
        RequireFrame(context, frame);
        if (const auto signature = EventSignature(eventText); signature != 0)
            observation.eventStateSignature = signature;
        const auto combined = JoinText(eventText);
        if (!observation.eventTitle && !combined.empty())
        {
            observation.eventTitle = combined;
            const auto found = m_eventIdsByNormalizedTitle.find(NormalizeText(combined));
            if (found != m_eventIdsByNormalizedTitle.end()) observation.eventId = found->second;
        }
    }

    if (screen.energyBar && !frame->rgbaPixels.empty())
    {
        const auto& bar = *screen.energyBar;
        const auto measure = CareerObservationReader::MeasureEnergyBar(frame->rgbaPixels.data(), frame->width,
            frame->height, bar.roi, bar.innerInset, kReferenceWidth, kReferenceHeight, bar.fillSaturationMin, bar.fillValueMin,
            bar.columnMatchRatio, frame->rgbaPixels.size());
        if (measure && measure->confidence >= bar.minimumConfidence)
            observation.energyPercent = CareerDomain::ObservedValue<int>::Make(measure->percent, measure->confidence,
                CareerDomain::ObservationSource::ColorProbe, "profile-defined career energy bar");
    }

    if (observation.screenKind == CareerDomain::CareerScreenKind::MainTurn)
    {
        const auto available = ReadInfirmaryAvailability(context, frame, *m_resources);
        RequireFrame(context, frame);
        if (available)
        {
            observation.infirmaryAvailable = available->Value();
            observation.infirmaryEvidence = *available;
        }
    }
    RequireFrame(context, frame);
}

CareerDomain::CareerObservation CareerScreenObserver::ObserveScreensCore(
    TaskEngine::ITaskExecutionContext& context, const std::vector<std::string>& screenIds, bool allowResume,
    std::shared_ptr<const TaskEngine::TaskFrameSnapshot> seed, bool minimumDetails,
    bool declinedRetryResultExpected)
{
    CareerDomain::CareerObservation observation;
    if (!m_resources || !m_resources->IsReady())
    {
        observation.screenId = "resource_error";
        if (!m_diagnosticsLogged)
        {
            context.Log("ERROR", "Career visual package is unavailable.");
            if (m_resources)
                for (const auto& diagnostic : m_resources->GetLoadDiagnostics())
                    context.Log("ERROR", diagnostic);
            m_diagnosticsLogged = true;
        }
        return observation;
    }

    // Continue an unfinished comparison only while its latest frame is still
    // current. Re-recognize it under this call's candidates and flow policy.
    if (!seed && SameFrame(context, m_pendingConfirmationFrame))
        seed = std::move(m_pendingConfirmationFrame);
    m_pendingConfirmationFrame.reset();
    const auto recognize = [&] { return Recognize(context, seed, screenIds, allowResume, declinedRetryResultExpected); };

    // Two independent frames must agree on the page before it is reported.
    auto first = recognize();
    if (first.frameChanged)
    {
        observation.screenId = "capture_failed";
        return observation;
    }
    ScreenSample second;
    // Bound each observation so the caller retains its timeout and retry
    // budget. Across retries, the final sample becomes the next starting frame.
    for (int comparison = 0; comparison < 2; ++comparison)
    {
        context.Sleep(120);
        if (context.IsCancelled())
        {
            observation.screenId = "capture_cancelled";
            return observation;
        }
        second = recognize();
        if (second.frameChanged)
        {
            observation.screenId = "capture_failed";
            return observation;
        }
        if (!second.screen)
        {
            m_pendingConfirmationFrame = second.frame;
            return observation;
        }
        if (first.screen && Text::ToLower(first.screen->screenId) == Text::ToLower(second.screen->screenId)
            && first.eventId == second.eventId)
            break;
        if (comparison == 1)
        {
            m_pendingConfirmationFrame = second.frame;
            context.Log("DEBUG", "Career screen confirmation is still changing: "
                + (first.screen ? first.screen->screenId : "unknown") + " -> " + second.screen->screenId + ".");
            return observation;
        }
        first = std::move(second);
    }

    if (!first.frame || !second.frame || first.frame == second.frame
        || (first.frame->frameId != 0 && first.frame->frameId == second.frame->frameId)
        || first.frame->width != second.frame->width || first.frame->height != second.frame->height
        || first.frame->orientation != second.frame->orientation
        || first.frame->sessionGeneration != second.frame->sessionGeneration
        || first.frame->geometryGeneration != second.frame->geometryGeneration)
    {
        context.Log("WARNING", "Career screen confirmation requires independent frames with unchanged session and geometry.");
        return observation;
    }

    const auto frame = second.frame;
    const auto& screen = *second.screen;
    if (!SameFrame(context, frame))
    {
        observation.screenId = "unknown";
        context.Log("WARNING", "Discarded career observation because its visual evidence spans frames.");
        return observation;
    }

    observation.screenId = screen.screenId;
    observation.score = second.score;
    observation.screenKind = ClassifyScreen(screen);
    observation.stableFrameCount = 2;
    observation.consecutiveFramesIdentical = first.frame->width == frame->width && first.frame->height == frame->height
        && first.frame->grayPixels.size() == static_cast<std::size_t>(frame->width) * frame->height
        && first.frame->grayPixels == frame->grayPixels && first.frame->rgbaPixels == frame->rgbaPixels;
    if (screen.stateSignatureRoi)
    {
        const auto firstSignature = PageSignature(*first.frame, *screen.stateSignatureRoi);
        const auto secondSignature = PageSignature(*frame, *screen.stateSignatureRoi);
        if (firstSignature && firstSignature == secondSignature)
            observation.pageStateEvidence = CareerDomain::CareerPageStateEvidence{
                *secondSignature, frame->width, frame->height, frame->sessionGeneration, frame->geometryGeneration};
    }
    observation.eventId = second.eventId;
    observation.eventTitle = second.eventTitle;
    observation.eventActionId = second.eventActionId;
    const auto id = Text::ToLower(screen.screenId);
    if (id == "goal_objective_complete" || id == "goal_complete")
        observation.objectiveCompleted = CareerDomain::ObservedValue<bool>::Make(true, second.score,
            CareerDomain::ObservationSource::TemplateMatch, "recognized explicit career goal completion screen");

    try
    {
        ReadScreenDetails(context, frame, screen, minimumDetails, observation);
    }
    catch (const FrameChanged&)
    {
        context.Log("WARNING", "Discarded career observation because its frame changed during recognition.");
        return CareerDomain::CareerObservation{};
    }
    if (frame->frameId != 0)
        observation.visualFrameEvidence = CareerDomain::CareerObservation::VisualFrameEvidence{
            frame->frameId, frame->sessionGeneration, frame->geometryGeneration,
            frame->width, frame->height, frame->orientation, second.capturedAt};
    RememberObservation(observation);
    return observation;
}

} // namespace UmaAssistant::Career
