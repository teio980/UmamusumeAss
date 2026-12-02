#include "WindowsOcrRecognizer.hpp"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <Vision/Vision.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <type_traits>

namespace UmaAssistant::Recognition {
namespace {

// Retry settings for short crops whose glyphs are too small or touch the edge.
constexpr int small_crop_height = 200;
constexpr int small_crop_scale = 3;
constexpr int small_crop_padding = 24;

template <typename T>
struct CfRelease
{
    void operator()(T value) const noexcept { if (value) CFRelease(value); }
};
template <typename T>
using CfPtr = std::unique_ptr<std::remove_pointer_t<T>, CfRelease<T>>;

NSArray<VNRecognizedTextObservation*>* run_request(CGImageRef image)
{
    VNRecognizeTextRequest* request = [[VNRecognizeTextRequest alloc] init];
    request.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
    request.usesLanguageCorrection = NO;
    request.recognitionLanguages = @[@"en-US"];
    VNImageRequestHandler* handler = [[VNImageRequestHandler alloc] initWithCGImage:image options:@{}];
    NSError* error = nil;
    if (![handler performRequests:@[request] error:&error])
    {
        char const* reason = error.localizedDescription.UTF8String;
        throw std::runtime_error(std::string("Mac Vision OCR failed: ") + (reason ? reason : "unknown error"));
    }
    return request.results;
}

CfPtr<CGContextRef> make_context(void* pixels, std::size_t width, std::size_t height, CGColorSpaceRef space)
{
    auto const info = static_cast<CGBitmapInfo>(static_cast<std::uint32_t>(kCGImageAlphaNoneSkipLast)
        | static_cast<std::uint32_t>(kCGBitmapByteOrder32Big));
    CfPtr<CGContextRef> context(CGBitmapContextCreate(pixels, width, height, 8,
        pixels ? width * 4 : 0, space, info));
    if (!context) throw std::runtime_error("Could not create the Mac OCR bitmap.");
    return context;
}

std::vector<TextDetection> recognize_pixels(std::vector<std::uint8_t>& pixels, int width, int height,
    int scale = 1, int padding = 0)
{
    CfPtr<CGColorSpaceRef> space(CGColorSpaceCreateDeviceRGB());
    auto const source = make_context(pixels.data(), static_cast<std::size_t>(width),
        static_cast<std::size_t>(height), space.get());
    CfPtr<CGImageRef> image(CGBitmapContextCreateImage(source.get()));
    int const canvas_width = width * scale + padding * 2;
    int const canvas_height = height * scale + padding * 2;
    if (image && scale != 1)
    {
        auto const canvas = make_context(nullptr, static_cast<std::size_t>(canvas_width),
            static_cast<std::size_t>(canvas_height), space.get());
        CGContextSetRGBFillColor(canvas.get(), pixels[0] / 255.0, pixels[1] / 255.0, pixels[2] / 255.0, 1.0);
        CGContextFillRect(canvas.get(), CGRectMake(0, 0, canvas_width, canvas_height));
        CGContextSetInterpolationQuality(canvas.get(), kCGInterpolationHigh);
        CGContextDrawImage(canvas.get(), CGRectMake(padding, padding, width * scale, height * scale), image.get());
        image.reset(CGBitmapContextCreateImage(canvas.get()));
    }
    if (!image) throw std::runtime_error("Could not create the Mac OCR image.");

    std::vector<TextDetection> detections;
    for (VNRecognizedTextObservation* observation in run_request(image.get()))
    {
        VNRecognizedText* candidate = [observation topCandidates:1].firstObject;
        char const* text = candidate.string.UTF8String;
        if (!text || !*text) continue;
        // Vision boxes are normalized with a bottom-left origin.
        CGRect const box = observation.boundingBox;
        double const left = (box.origin.x * canvas_width - padding) / scale;
        double const top = ((1.0 - box.origin.y - box.size.height) * canvas_height - padding) / scale;
        double const right = left + box.size.width * canvas_width / scale;
        double const bottom = top + box.size.height * canvas_height / scale;
        TextDetection detection;
        detection.text = text;
        detection.bounds.x = std::clamp(static_cast<int>(std::floor(left)), 0, width - 1);
        detection.bounds.y = std::clamp(static_cast<int>(std::floor(top)), 0, height - 1);
        detection.bounds.width = std::clamp(static_cast<int>(std::ceil(right)), detection.bounds.x + 1, width)
            - detection.bounds.x;
        detection.bounds.height = std::clamp(static_cast<int>(std::ceil(bottom)), detection.bounds.y + 1, height)
            - detection.bounds.y;
        detection.confidence = std::clamp(static_cast<double>(candidate.confidence), 0.0, 1.0);
        detections.push_back(std::move(detection));
    }
    std::stable_sort(detections.begin(), detections.end(), [](auto const& left, auto const& right) {
        return left.bounds.y == right.bounds.y ? left.bounds.x < right.bounds.x : left.bounds.y < right.bounds.y;
    });
    return detections;
}

std::vector<TextDetection> recognize_image(Vision::GrayImage const& image)
{
    auto const count = static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height);
    std::vector<std::uint8_t> pixels(count * 4, 255);
    bool uniform = true;
    for (std::size_t index = 0; index < count; ++index)
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            auto const value = image.rgba.empty() ? image.gray[index] : image.rgba[index * 4 + channel];
            pixels[index * 4 + channel] = value;
            uniform = uniform && value == pixels[channel];
        }
    if (uniform) return {};
    @autoreleasepool
    {
        auto detections = recognize_pixels(pixels, image.width, image.height);
        if (detections.empty() && image.height < small_crop_height)
            detections = recognize_pixels(pixels, image.width, image.height,
                small_crop_scale, small_crop_padding);
        return detections;
    }
}

// The first Vision request by a new executable can take over a minute while the
// system prepares its model. Load it in the background; later launches are fast.
void prewarm() noexcept
{
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            @autoreleasepool
            {
                try
                {
                    // Contrast makes the request reach the recognition stage.
                    constexpr int width = 240;
                    constexpr int height = 240;
                    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width * height * 4), 255);
                    for (int y = 90; y < 150; ++y)
                        for (int x = 60; x < 180; ++x)
                            if (x % 40 < 12)
                                std::fill_n(pixels.begin() + (y * width + x) * 4, 3, std::uint8_t{0});
                    (void)recognize_pixels(pixels, width, height);
                }
                catch (...) {} // The first real request reports any failure.
            }
        });
    });
}

} // namespace

struct WindowsOcrRecognizer::Impl {};

WindowsOcrRecognizer::WindowsOcrRecognizer() : impl_(std::make_unique<Impl>()) { prewarm(); }
WindowsOcrRecognizer::~WindowsOcrRecognizer() = default;
WindowsOcrRecognizer::WindowsOcrRecognizer(WindowsOcrRecognizer&&) noexcept = default;
WindowsOcrRecognizer& WindowsOcrRecognizer::operator=(WindowsOcrRecognizer&&) noexcept = default;

TextRecognitionResult WindowsOcrRecognizer::recognize(
    Vision::GrayImage const& image, std::string_view)
{
    TextRecognitionResult result{};
    result.width = image.width;
    result.height = image.height;
    result.language = "eng";
    if (image.width <= 0 || image.height <= 0) return result;
    auto const count = static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height);
    if (!image.rgba.empty() && image.rgba.size() != count * 4)
        throw std::invalid_argument("Malformed RGBA plane buffer size");
    if (!image.gray.empty() && image.gray.size() != count)
        throw std::invalid_argument("Malformed gray plane buffer size");
    if (image.rgba.empty() && image.gray.empty()) return result;
    result.detections = recognize_image(image);
    return result;
}

}
