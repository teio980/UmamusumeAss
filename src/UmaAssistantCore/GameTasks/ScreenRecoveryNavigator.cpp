#include "ScreenRecoveryNavigator.hpp"

#include "Common/PathEncoding.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <memory>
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

struct GrayPlane
{
    int width{};
    int height{};
    const std::uint8_t* data{};
};

struct BilinearTap
{
    int i0{};
    int i1{};
    int weight{};
};

std::vector<BilinearTap> MakeBilinearTaps(int source, int target)
{
    std::vector<BilinearTap> taps(static_cast<std::size_t>(target));
    const double ratio = static_cast<double>(source) / static_cast<double>(target);
    for (int i = 0; i < target; ++i)
    {
        const double center = std::clamp((static_cast<double>(i) + 0.5) * ratio - 0.5,
            0.0, static_cast<double>(source - 1));
        const int i0 = static_cast<int>(std::floor(center));
        const int i1 = (std::min)(source - 1, i0 + 1);
        const int weight = static_cast<int>(std::lround((center - static_cast<double>(i0)) * 256.0));
        taps[static_cast<std::size_t>(i)] = {i0, i1, std::clamp(weight, 0, 256)};
    }
    return taps;
}

std::vector<std::uint8_t> ResizeGrayBilinear(const std::uint8_t* source, int srcW, int srcH, int dstW, int dstH)
{
    const auto xTaps = MakeBilinearTaps(srcW, dstW);
    const auto yTaps = MakeBilinearTaps(srcH, dstH);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(dstW) * static_cast<std::size_t>(dstH));
    for (int y = 0; y < dstH; ++y)
    {
        const auto& yt = yTaps[static_cast<std::size_t>(y)];
        const int wy1 = yt.weight;
        const int wy0 = 256 - wy1;
        const auto* row0 = source + static_cast<std::size_t>(yt.i0) * static_cast<std::size_t>(srcW);
        const auto* row1 = source + static_cast<std::size_t>(yt.i1) * static_cast<std::size_t>(srcW);
        auto* dstRow = out.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(dstW);
        for (int x = 0; x < dstW; ++x)
        {
            const auto& xt = xTaps[static_cast<std::size_t>(x)];
            const int wx1 = xt.weight;
            const int wx0 = 256 - wx1;
            const int top = row0[xt.i0] * wx0 + row0[xt.i1] * wx1;
            const int bottom = row1[xt.i0] * wx0 + row1[xt.i1] * wx1;
            dstRow[x] = static_cast<std::uint8_t>((top * wy0 + bottom * wy1 + 32768) >> 16);
        }
    }
    return out;
}

std::vector<std::uint8_t> DownsampleGrayArea(const std::uint8_t* source, int srcW, int srcH, int dstW, int dstH)
{
    std::vector<std::uint8_t> out(static_cast<std::size_t>(dstW) * static_cast<std::size_t>(dstH));
    for (int y = 0; y < dstH; ++y)
    {
        const int y0 = y * srcH / dstH;
        const int y1 = (std::min)(srcH, (std::max)(y0 + 1, (y + 1) * srcH / dstH));
        auto* dstRow = out.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(dstW);
        for (int x = 0; x < dstW; ++x)
        {
            const int x0 = x * srcW / dstW;
            const int x1 = (std::min)(srcW, (std::max)(x0 + 1, (x + 1) * srcW / dstW));
            std::uint32_t sum = 0;
            std::uint32_t pixels = 0;
            for (int sy = y0; sy < y1; ++sy)
            {
                const auto* row = source + static_cast<std::size_t>(sy) * static_cast<std::size_t>(srcW);
                for (int sx = x0; sx < x1; ++sx)
                {
                    sum += row[sx];
                    ++pixels;
                }
            }
            dstRow[x] = static_cast<std::uint8_t>((sum + pixels / 2u) / pixels);
        }
    }
    return out;
}

struct CoarseFrame
{
    int width{};
    int height{};
    std::vector<float> pixels;
    std::vector<std::uint32_t> integralSum;
    std::vector<std::uint64_t> integralSq;
};

CoarseFrame BuildCoarseFrame(const GrayPlane& full)
{
    CoarseFrame coarse;
    coarse.width = kCoarseWidth;
    coarse.height = kCoarseHeight;
    coarse.pixels.resize(static_cast<std::size_t>(kCoarseWidth) * static_cast<std::size_t>(kCoarseHeight));
    const auto stride = static_cast<std::size_t>(kCoarseWidth + 1);
    coarse.integralSum.assign(stride * static_cast<std::size_t>(kCoarseHeight + 1), 0);
    coarse.integralSq.assign(stride * static_cast<std::size_t>(kCoarseHeight + 1), 0);

    for (int y = 0; y < kCoarseHeight; ++y)
    {
        const auto* r0 = full.data + static_cast<std::size_t>(y * kCoarseDivisor) * static_cast<std::size_t>(full.width);
        const auto* r1 = r0 + full.width;
        const auto* r2 = r1 + full.width;
        auto* dst = coarse.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(kCoarseWidth);
        auto* sumRow = coarse.integralSum.data() + static_cast<std::size_t>(y + 1) * stride;
        const auto* prevSumRow = coarse.integralSum.data() + static_cast<std::size_t>(y) * stride;
        auto* sqRow = coarse.integralSq.data() + static_cast<std::size_t>(y + 1) * stride;
        const auto* prevSqRow = coarse.integralSq.data() + static_cast<std::size_t>(y) * stride;
        std::uint32_t rowSum = 0;
        std::uint64_t rowSq = 0;
        for (int x = 0; x < kCoarseWidth; ++x)
        {
            const int sx = x * kCoarseDivisor;
            const std::uint32_t avg = (static_cast<std::uint32_t>(r0[sx]) + r0[sx + 1] + r0[sx + 2]
                + r1[sx] + r1[sx + 1] + r1[sx + 2]
                + r2[sx] + r2[sx + 1] + r2[sx + 2] + 4u) / 9u;
            dst[x] = static_cast<float>(avg);
            rowSum += avg;
            rowSq += static_cast<std::uint64_t>(avg) * avg;
            sumRow[x + 1] = prevSumRow[x + 1] + rowSum;
            sqRow[x + 1] = prevSqRow[x + 1] + rowSq;
        }
    }
    return coarse;
}

// Zero-mean normalized cross-correlation on the gray plane. A flat patch has
// no correlation, so an empty white panel can never satisfy a text template.
double Ncc(const GrayPlane& image, int left, int top, const Vision::GrayImage& templ,
    double templMean, double templNorm)
{
    if (templNorm <= 0.0) return 0.0;
    double sum = 0.0, sumSquares = 0.0, cross = 0.0;
    const auto count = static_cast<double>(templ.width) * templ.height;
    for (int y = 0; y < templ.height; ++y)
    {
        const auto* row = image.data + static_cast<std::size_t>(top + y) * static_cast<std::size_t>(image.width) + left;
        const auto* trow = templ.gray.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(templ.width);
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

std::vector<Peak> CoarsePeaks(const CoarseFrame& image, const std::vector<std::uint8_t>& templGray,
    int tw, int th, std::array<int, 4> roi)
{
    std::vector<Peak> peaks;
    roi = ClampRoi(roi, image.width, image.height);
    const int maxX = roi[0] + roi[2] - tw;
    const int maxY = roi[1] + roi[3] - th;
    if (tw <= 0 || th <= 0 || maxX < roi[0] || maxY < roi[1]) return peaks;

    const auto count = static_cast<std::size_t>(tw) * static_cast<std::size_t>(th);
    double sumT = 0.0;
    for (auto value : templGray) sumT += static_cast<double>(value);
    const double meanT = sumT / static_cast<double>(count);
    double normSq = 0.0;
    std::vector<float> zeroMean(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        const double diff = static_cast<double>(templGray[i]) - meanT;
        normSq += diff * diff;
        zeroMean[i] = static_cast<float>(diff);
    }
    const double templNorm = std::sqrt(normSq);
    if (templNorm <= 0.0) return peaks;

    const double invCount = 1.0 / static_cast<double>(count);
    const double thresholdSq = kCoarseThreshold * kCoarseThreshold * normSq;
    const auto stride = static_cast<std::size_t>(image.width + 1);

    for (int y = roi[1]; y <= maxY; ++y)
    {
        const auto rowTop = static_cast<std::size_t>(y) * stride;
        const auto rowBot = static_cast<std::size_t>(y + th) * stride;
        for (int x = roi[0]; x <= maxX; ++x)
        {
            const auto x0 = static_cast<std::size_t>(x);
            const auto x1 = static_cast<std::size_t>(x + tw);
            const auto sum = static_cast<double>(
                (image.integralSum[rowBot + x1] + image.integralSum[rowTop + x0])
                - (image.integralSum[rowBot + x0] + image.integralSum[rowTop + x1]));
            const auto sumSq = static_cast<double>(
                (image.integralSq[rowBot + x1] + image.integralSq[rowTop + x0])
                - (image.integralSq[rowBot + x0] + image.integralSq[rowTop + x1]));
            const double variance = sumSq - sum * sum * invCount;
            if (variance <= 1e-6) continue;

            float cross = 0.0f;
            for (int ty = 0; ty < th; ++ty)
            {
                const float* row = image.pixels.data()
                    + static_cast<std::size_t>(y + ty) * static_cast<std::size_t>(image.width) + x;
                const float* zrow = zeroMean.data() + static_cast<std::size_t>(ty) * static_cast<std::size_t>(tw);
                for (int tx = 0; tx < tw; ++tx)
                    cross += row[tx] * zrow[tx];
            }
            if (cross <= 0.0f) continue;
            const double crossD = static_cast<double>(cross);
            if (crossD * crossD < thresholdSq * variance) continue;
            const double score = crossD / (std::sqrt(variance) * templNorm);
            if (score < kCoarseThreshold) continue;

            // Keep a few separated peaks: two similar labels on one dialog
            // must both reach the full-resolution check.
            auto near = std::find_if(peaks.begin(), peaks.end(), [&](const Peak& peak) {
                return std::abs(peak.x - x) <= tw && std::abs(peak.y - y) <= th;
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
    }
    return peaks;
}

Peak RefinePeak(const GrayPlane& image, const Vision::GrayImage& templ, int centerX, int centerY)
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

std::array<int, 3> SampleFrameRgb(const TaskEngine::TaskFrameSnapshot& frame, int refX, int refY)
{
    if (frame.width == kReferenceWidth && frame.height == kReferenceHeight)
    {
        const auto actual = (static_cast<std::size_t>(refY) * static_cast<std::size_t>(frame.width)
            + static_cast<std::size_t>(refX)) * 4u;
        return {frame.rgbaPixels[actual], frame.rgbaPixels[actual + 1], frame.rgbaPixels[actual + 2]};
    }
    const double sx = std::clamp((static_cast<double>(refX) + 0.5) * static_cast<double>(frame.width)
        / static_cast<double>(kReferenceWidth) - 0.5, 0.0, static_cast<double>(frame.width - 1));
    const double sy = std::clamp((static_cast<double>(refY) + 0.5) * static_cast<double>(frame.height)
        / static_cast<double>(kReferenceHeight) - 0.5, 0.0, static_cast<double>(frame.height - 1));
    const int x0 = static_cast<int>(std::floor(sx));
    const int y0 = static_cast<int>(std::floor(sy));
    const int x1 = (std::min)(frame.width - 1, x0 + 1);
    const int y1 = (std::min)(frame.height - 1, y0 + 1);
    const double wx1 = sx - static_cast<double>(x0);
    const double wy1 = sy - static_cast<double>(y0);
    const double wx0 = 1.0 - wx1;
    const double wy0 = 1.0 - wy1;
    const auto w00 = wx0 * wy0;
    const auto w10 = wx1 * wy0;
    const auto w01 = wx0 * wy1;
    const auto w11 = wx1 * wy1;
    const auto stride = static_cast<std::size_t>(frame.width);
    const auto o00 = (static_cast<std::size_t>(y0) * stride + static_cast<std::size_t>(x0)) * 4u;
    const auto o10 = (static_cast<std::size_t>(y0) * stride + static_cast<std::size_t>(x1)) * 4u;
    const auto o01 = (static_cast<std::size_t>(y1) * stride + static_cast<std::size_t>(x0)) * 4u;
    const auto o11 = (static_cast<std::size_t>(y1) * stride + static_cast<std::size_t>(x1)) * 4u;
    std::array<int, 3> rgb{};
    for (std::size_t c = 0; c < 3; ++c)
    {
        const double value = frame.rgbaPixels[o00 + c] * w00 + frame.rgbaPixels[o10 + c] * w10
            + frame.rgbaPixels[o01 + c] * w01 + frame.rgbaPixels[o11 + c] * w11;
        rgb[c] = static_cast<int>(std::lround(value));
    }
    return rgb;
}

// Escape labels are brown lettering. Gray correlation alone could accept a
// differently colored control with the same shape, so the colored strokes of
// the template must also be present at the matched location.
double BrownStrokeSimilarity(const TaskEngine::TaskFrameSnapshot& frame, const Vision::GrayImage& templ,
    int left, int top)
{
    const auto framePixels = static_cast<std::size_t>(frame.width) * static_cast<std::size_t>(frame.height);
    if (frame.rgbaPixels.size() != framePixels * 4u
        || templ.rgba.size() != static_cast<std::size_t>(templ.width) * static_cast<std::size_t>(templ.height) * 4u)
        return 1.0;
    double error = 0.0;
    int pixels = 0;
    for (int y = 0; y < templ.height; ++y)
        for (int x = 0; x < templ.width; ++x)
        {
            const auto offset = (static_cast<std::size_t>(y) * static_cast<std::size_t>(templ.width)
                + static_cast<std::size_t>(x)) * 4u;
            const int r = templ.rgba[offset], g = templ.rgba[offset + 1], b = templ.rgba[offset + 2];
            if (r <= g || g <= b || r - b < 40) continue;
            const auto actual = SampleFrameRgb(frame, left + x, top + y);
            error += std::abs(actual[0] - r) + std::abs(actual[1] - g) + std::abs(actual[2] - b);
            ++pixels;
        }
    return pixels == 0 ? 0.0 : 1.0 - error / (pixels * 765.0);
}

bool ValidateFrame(const TaskEngine::TaskFrameSnapshot* frame)
{
    if (!frame || frame->width <= 0 || frame->height <= 0) return false;
    const auto count = static_cast<std::size_t>(frame->width) * static_cast<std::size_t>(frame->height);
    return frame->grayPixels.size() == count && frame->rgbaPixels.size() == count * 4u;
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
    if (!resources || !ValidateFrame(frame)) return std::nullopt;
    std::vector<std::uint8_t> resizedGray;
    GrayPlane image{kReferenceWidth, kReferenceHeight, frame->grayPixels.data()};
    if (frame->width != kReferenceWidth || frame->height != kReferenceHeight)
    {
        resizedGray = ResizeGrayBilinear(frame->grayPixels.data(), frame->width, frame->height,
            kReferenceWidth, kReferenceHeight);
        image.data = resizedGray.data();
    }
    std::optional<CoarseFrame> coarse;
    // Rules reference the existing crops of each control instead of copies.
    const auto templateRoot = resourceRoot / "hachimi";
    for (const auto& rule : config.rules)
    {
        if (blockedRules.count(rule.id) != 0 || IsSceneListed(rule.deniedScenes, scene)) continue;
        const auto prepared = resources->load_template(
            Paths::ToUtf8(templateRoot / Paths::FromUtf8(rule.templatePath)), Resources::TemplatePreparation::original);
        if (!prepared) continue;
        const auto& templ = prepared->image;
        if (templ.width <= 0 || templ.height <= 0
            || templ.gray.size() != static_cast<std::size_t>(templ.width) * static_cast<std::size_t>(templ.height))
            continue;
        if (!coarse) coarse = BuildCoarseFrame(image);
        const int coarseTw = (std::max)(1, (templ.width + kCoarseDivisor / 2) / kCoarseDivisor);
        const int coarseTh = (std::max)(1, (templ.height + kCoarseDivisor / 2) / kCoarseDivisor);
        const auto coarseTemplate = DownsampleGrayArea(templ.gray.data(), templ.width, templ.height,
            coarseTw, coarseTh);
        for (const auto& roi : rule.rois)
        {
            const std::array<int, 4> coarseRoi{roi[0] / kCoarseDivisor, roi[1] / kCoarseDivisor,
                (roi[2] + kCoarseDivisor - 1) / kCoarseDivisor, (roi[3] + kCoarseDivisor - 1) / kCoarseDivisor};
            for (const auto& peak : CoarsePeaks(*coarse, coarseTemplate, coarseTw, coarseTh, coarseRoi))
            {
                const auto refined = RefinePeak(image, templ,
                    peak.x * kCoarseDivisor, peak.y * kCoarseDivisor);
                if (refined.score < rule.threshold) continue;
                const auto bounded = ClampRoi(roi, kReferenceWidth, kReferenceHeight);
                if (refined.x < bounded[0] - kRefineRadius || refined.y < bounded[1] - kRefineRadius
                    || refined.x + templ.width > bounded[0] + bounded[2] + kRefineRadius
                    || refined.y + templ.height > bounded[1] + bounded[3] + kRefineRadius)
                    continue;
                if (BrownStrokeSimilarity(*frame, templ, refined.x, refined.y) < rule.colorThreshold) continue;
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
        auto escape = DetectScreenEscape(frame.get(), resources, resourceRoot, config, request.scene, blocked);
        if (escape && request.requireStableScreen)
        {
            // Backgrounds may animate indefinitely (3D characters on Home or a
            // login bonus). Only the control itself must hold still: the same
            // rule at the same place on a second frame, so a fading or sliding
            // button is never tapped mid-transition.
            context.Sleep(config.stableCheckMilliseconds);
            if (context.IsCancelled()) return finish(ScreenRecoveryOutcome::Failed);
            if (!context.CaptureScreen()) continue;
            if (request.isExpected && request.isExpected())
                return finish(ScreenRecoveryOutcome::ReachedExpected);
            frame = context.GetCurrentFrame();
            auto const confirmed = DetectScreenEscape(frame.get(), resources, resourceRoot, config, request.scene, blocked);
            if (!confirmed || confirmed->ruleId != escape->ruleId
                || std::abs(confirmed->match.x - escape->match.x) > 4
                || std::abs(confirmed->match.y - escape->match.y) > 4)
            {
                context.Log("DEBUG", "Screen recovery is waiting for the escape control to settle.");
                continue;
            }
            escape = confirmed;
        }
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
