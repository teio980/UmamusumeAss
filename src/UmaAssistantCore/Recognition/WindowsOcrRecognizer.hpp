#pragma once

#include "TemplateMatcher.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

// The engine behind WindowsOcrRecognizer: Apple Vision on macOS, Tesseract
// elsewhere. Code that compensates for one engine must test this, not the
// platform: CareerTestsTesseract runs the Tesseract path on macOS.
#if !defined(UMA_TEXT_OCR_TESSERACT)
#if defined(__APPLE__)
#define UMA_TEXT_OCR_TESSERACT 0
#else
#define UMA_TEXT_OCR_TESSERACT 1
#endif
#endif

namespace UmaAssistant::Recognition {

struct TextRect
{
    int x{};
    int y{};
    int width{};
    int height{};
};

struct TextDetection
{
    std::string text;
    TextRect bounds;
    double confidence{1.0};
};

struct TextRecognitionResult
{
    std::vector<TextDetection> detections;
    std::string language;
    int width{};
    int height{};
};

class WindowsOcrRecognizer
{
public:
    WindowsOcrRecognizer();
    ~WindowsOcrRecognizer();
    WindowsOcrRecognizer(WindowsOcrRecognizer&&) noexcept;
    WindowsOcrRecognizer& operator=(WindowsOcrRecognizer&&) noexcept;
    WindowsOcrRecognizer(WindowsOcrRecognizer const&) = delete;
    WindowsOcrRecognizer& operator=(WindowsOcrRecognizer const&) = delete;

    [[nodiscard]] TextRecognitionResult recognize(
        Vision::GrayImage const& image,
        std::string_view requested_language = {});

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
