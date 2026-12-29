#include <catch2/catch_test_macros.hpp>

#include "UmaAssistantCore/Career/CareerObservationReader.hpp"
#include "UmaAssistantCore/Career/CareerActionExecutor.hpp"
#include "UmaAssistantCore/Career/CareerEventCatalog.hpp"
#include "UmaAssistantCore/Career/CareerVisualResources.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Climax/ClimaxPolicy.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Climax/ClimaxScenarioModule.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/GrandConcert/GrandConcertLessonPolicy.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/GrandConcert/GrandConcertScenarioModule.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/GrandMasters/GrandMastersScenarioModule.hpp"
#include "UmaAssistantCore/Common/PathEncoding.hpp"
#include "UmaAssistantCore/Resources/WicImageDecoder.hpp"
#include "UmaAssistantCore/Resources/ImageTransforms.hpp"
#include "UmaAssistantCore/Recognition/WindowsOcrRecognizer.hpp"
#include "UmaAssistantCore/Recognition/NumericOcrBatch.hpp"
#include "UmaAssistantCore/TaskEngine/ITaskExecutionContext.hpp"
#include "UmaAssistantCore/Vision/TemplateMatcher.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{

using Json = nlohmann::json;
using UmaAssistant::Career::CareerRuntimeConfig;
using UmaAssistant::Career::CareerScreenObserver;
using UmaAssistant::Career::CareerVisualResources;
using UmaAssistant::Career::CareerTransitionPolicy;
using UmaAssistant::TaskEngine::ITaskExecutionContext;
using UmaAssistant::TaskEngine::TaskFrameSnapshot;
using UmaAssistant::TaskEngine::TaskMatchResult;
using UmaAssistant::TaskEngine::TaskOcrDetection;
using UmaAssistant::TaskEngine::TaskRoi;
using UmaAssistant::Vision::GrayImage;

class RemoveTestFiles
{
public:
    explicit RemoveTestFiles(std::filesystem::path path) : m_path(std::move(path)) {}
    ~RemoveTestFiles()
    {
        std::error_code error;
        std::filesystem::remove_all(m_path, error);
    }

    RemoveTestFiles(const RemoveTestFiles&) = delete;
    RemoveTestFiles& operator=(const RemoveTestFiles&) = delete;

private:
    std::filesystem::path m_path;
};

Json ReadJson(const std::filesystem::path& path)
{
    std::ifstream input(path);
    if (!input)
        throw std::runtime_error("Could not read packaged career profile: " + path.string());
    return Json::parse(input);
}

Json FindProfileScreen(const Json& profile, const std::string& id)
{
    for (const auto& screen : profile.at("screens"))
    {
        if (screen.value("screenId", std::string{}) == id)
            return screen;
    }
    throw std::runtime_error("Packaged screen is missing: " + id);
}

void MakeTemplatePathsAbsolute(Json& screen, const std::filesystem::path& profilePath)
{
    auto& recognition = screen["recognition"];
    const auto absolutize = [&](Json& value) {
        if (!value.is_string())
            return;
        const auto path = profilePath.parent_path() / UmaAssistant::Paths::FromUtf8(value.get<std::string>());
        value = UmaAssistant::Paths::ToUtf8(std::filesystem::absolute(path).lexically_normal());
    };
    if (recognition.contains("template"))
        absolutize(recognition["template"]);
    if (recognition.contains("templates") && recognition["templates"].is_array())
    {
        for (auto& path : recognition["templates"])
            absolutize(path);
    }
    if (recognition.contains("requiredTemplate"))
        absolutize(recognition["requiredTemplate"]);
    if (recognition.contains("requiredTemplates") && recognition["requiredTemplates"].is_array())
    {
        for (auto& path : recognition["requiredTemplates"])
            absolutize(path);
    }
}

std::filesystem::path WriteSmallReplayManifest(const std::filesystem::path& resourceRoot)
{
    const auto careerRoot = resourceRoot / "hachimi" / "career";
    const auto sourceEntry = careerRoot / "entry" / "profile.json";
    const auto sourceTurn = careerRoot / "turn" / "profile.json";
    const auto id = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto testDirectory = careerRoot / "testdata" / ("runtime_replay_" + id);
    std::filesystem::create_directories(testDirectory);

    auto home = FindProfileScreen(ReadJson(sourceEntry), "home");
    auto careerMain = FindProfileScreen(ReadJson(sourceTurn), "career_main");
    MakeTemplatePathsAbsolute(home, sourceEntry);
    MakeTemplatePathsAbsolute(careerMain, sourceTurn);

    const auto profilePath = testDirectory / "profile.json";
    Json profile{
        {"scenarioId", "ura"},
        {"screens", Json::array({home, careerMain})}
    };
    {
        std::ofstream output(profilePath);
        output << profile.dump(2);
    }

    const auto manifestPath = testDirectory / "manifest.json";
    Json manifest{
        {"schemaVersion", 2},
        {"scenarioId", "ura"},
        {"dataVersion", "runtime-replay-test"},
        {"screens", Json::array({"profile.json"})},
        {"execution", Json::array({"../../entry/execution.json", "../../turn/execution.json"})},
        {"resourceCatalog", "../../catalog.json"}
    };
    {
        std::ofstream output(manifestPath);
        output << manifest.dump(2);
    }

    // Keep the cleanup object alive through the test; static destruction removes
    // the temporary manifest/profile after all observations have completed.
    static std::vector<std::unique_ptr<RemoveTestFiles>> cleanups;
    cleanups.push_back(std::make_unique<RemoveTestFiles>(testDirectory));
    return manifestPath;
}

class ScreenshotReplayContext final : public ITaskExecutionContext
{
public:
    explicit ScreenshotReplayContext(std::vector<std::filesystem::path> screenshots)
        : m_screenshots(std::move(screenshots))
    {
    }

    bool CaptureScreen() override
    {
        if (m_screenshots.empty())
            return false;
        const auto index = (std::min)(m_captureCount, m_screenshots.size() - 1);
        try
        {
        m_image = frameOverride ? *frameOverride : UmaAssistant::Resources::WicImageDecoder::decode_file(m_screenshots[index]);
        }
        catch (...)
        {
            return false;
        }
        ++m_captureCount;
        auto frame = std::make_shared<TaskFrameSnapshot>();
        frame->width = m_image.width;
        frame->height = m_image.height;
        frame->frameId = static_cast<std::uint64_t>(m_captureCount);
        frame->grayPixels = m_image.gray;
        frame->rgbaPixels = m_image.rgba;
        frame->geometryGeneration = geometryGeneration;
        m_frame = std::move(frame);
        return true;
    }

    TaskMatchResult MatchTemplate(
        const std::string& path,
        double threshold,
        const std::optional<TaskRoi>& roi = std::nullopt,
        const std::string& algorithm = "MatchTemplate") override
    {
        return MatchTemplateAdvanced(path, threshold, roi, algorithm, 900, 1600, {});
    }

    TaskMatchResult MatchTemplateAdvanced(
        const std::string& templatePath,
        double threshold,
        const std::optional<TaskRoi>& roi,
        const std::string& algorithm,
        int referenceWidth,
        int referenceHeight,
        const std::vector<double>& scaleCandidates) override
    {
        ++matchCalls;
        matchedPaths.push_back(templatePath);
        if (std::filesystem::path(templatePath).filename() == "career_main_action_training.png" && roi)
        {
            mainAnchorSearches.push_back(*roi);
            if (rejectNarrowMainAnchor && roi->width < 500) return {};
        }
        if (std::filesystem::path(templatePath).filename().string().starts_with("infirmary_"))
        {
            infirmaryRois.push_back(roi);
            infirmaryAlgorithms.push_back(algorithm);
        }
        TaskMatchResult result;
        if (!m_frame || referenceWidth <= 0 || referenceHeight <= 0)
            return result;

        const auto templ = LoadTemplateImage(templatePath);
        if (!templ)
            return result;

        UmaAssistant::Vision::Roi matchRoi = std::nullopt;
        if (roi)
            matchRoi = std::array<std::int32_t, 4>{roi->x, roi->y, roi->width, roi->height};

        UmaAssistant::Vision::MatchResult match;
        if (algorithm == "MatchTemplateColor" || algorithm == "MatchTemplateColorText")
        {
            match = UmaAssistant::Vision::find_color(
                m_image, *templ, matchRoi, threshold, referenceWidth, referenceHeight,
                algorithm == "MatchTemplateColorText", scaleCandidates);
        }
        else if (algorithm == "Button")
        {
            match = UmaAssistant::Vision::find_button(
                m_image, *templ, matchRoi, threshold, referenceWidth, referenceHeight);
        }
        else if (!scaleCandidates.empty())
        {
            UmaAssistant::Vision::ScaledOptions options;
            options.scales = scaleCandidates;
            match = UmaAssistant::Vision::find_scaled(
                m_image, *templ, matchRoi, threshold, referenceWidth, referenceHeight, options);
        }
        else
        {
            match = UmaAssistant::Vision::find(
                m_image, *templ, matchRoi, threshold, referenceWidth, referenceHeight);
        }
        result.found = match.found;
        result.score = match.score;
        result.x = match.x;
        result.y = match.y;
        result.width = match.width;
        result.height = match.height;
        result.referenceWidth = referenceWidth;
        result.referenceHeight = referenceHeight;
        result.frameId = m_frame->frameId;
        if (forceGoalHeader && std::filesystem::path(templatePath).filename() == "goal_complete_header.png")
        {
            result.found = true;
            result.score = 0.99;
        }
        return result;
    }

    std::shared_ptr<const TaskFrameSnapshot> GetCurrentFrame() const override { return m_frame; }
    std::shared_ptr<const GrayImage> LoadTemplateImage(const std::string& path) override
    {
        const auto found = m_templates.find(path);
        if (found != m_templates.end())
            return found->second;
        try
        {
            auto decoded = std::make_shared<const GrayImage>(
                UmaAssistant::Resources::WicImageDecoder::decode_file_utf8(path));
            m_templates.emplace(path, decoded);
            return decoded;
        }
        catch (...)
        {
            return {};
        }
    }
    bool CheckImageChange(const TaskMatchResult&) override { return false; }
    std::vector<TaskOcrDetection> RecognizeText(
        const std::string& language, const std::optional<TaskRoi>& roi = std::nullopt) override
    {
        ++ocrCalls;
        if (!nativeOcr) return ocrDetections;
        UmaAssistant::Recognition::WindowsOcrRecognizer reader;
        auto const cropped = roi ? UmaAssistant::Resources::crop_image(m_image,
            roi->x, roi->y, roi->width, roi->height) : m_image;
        auto const recognized = reader.recognize(cropped, language);
        std::vector<TaskOcrDetection> result;
        for (auto const& detection : recognized.detections)
            result.push_back({detection.text, detection.bounds.x + (roi ? roi->x : 0), detection.bounds.y + (roi ? roi->y : 0),
                detection.bounds.width, detection.bounds.height, detection.confidence});
        return result;
    }
    std::vector<TaskOcrDetection> RecognizeImageText(const GrayImage& image, const std::string& language) override
    {
        if (!nativeOcr) return ocrDetections;
        UmaAssistant::Recognition::WindowsOcrRecognizer reader;
        std::vector<TaskOcrDetection> result;
        for (auto const& detection : reader.recognize(image, language).detections)
        {
            processedOcrText += detection.text + "\n";
            result.push_back({detection.text, detection.bounds.x, detection.bounds.y,
                detection.bounds.width, detection.bounds.height, detection.confidence});
        }
        return result;
    }
    UmaAssistant::Recognition::NumericOcrBatchResult RecognizeNumericImages(
        const std::vector<UmaAssistant::Recognition::NumericOcrBatchField>& fields) override
    {
        if (!nativeOcr) return {};
        UmaAssistant::Recognition::NumericOcrBatch reader;
        auto const result = reader.read(fields);
        for (auto const& [key, reading] : result) numericOcrText += key + ": " + reading.rawText + "\n";
        return result;
    }
    bool ProbeHsv(int, int, int, double, double, double, double, double, double, double) override { return false; }
    bool Tap(int x, int y) override
    {
        ++tapAttempts;
        if (acceptTaps) taps.emplace_back(x, y);
        return acceptTaps;
    }
    bool Swipe(int, int, int, int, int) override { return false; }
    bool InputText(const std::string&) override { return false; }
    bool SendKey(const std::string&) override { return false; }
    void Sleep(int milliseconds) override { requestedWaitMs += milliseconds; }
    bool IsCancelled() const override { return false; }
    void Log(const std::string&, const std::string& message) override { diagnostics += message + "\n"; }
    void EmitEvent(const UmaAssistant::TaskEngine::TaskExecutionEvent&) override {}

    [[nodiscard]] std::size_t CaptureCount() const noexcept { return m_captureCount; }

    std::vector<TaskOcrDetection> ocrDetections;
    bool nativeOcr{false};
    bool forceGoalHeader{false};
    std::size_t matchCalls{0};
    std::size_t ocrCalls{0};
    int requestedWaitMs{0};
    int tapAttempts{0};
    bool acceptTaps{false}; // record taps instead of failing them
    std::vector<std::pair<int, int>> taps;
    std::vector<std::string> matchedPaths;
    std::vector<TaskRoi> mainAnchorSearches;
    bool rejectNarrowMainAnchor{false};
    std::uint64_t geometryGeneration{0};
    std::optional<GrayImage> frameOverride;
    std::vector<std::optional<TaskRoi>> infirmaryRois;
    std::vector<std::string> infirmaryAlgorithms;
    std::string processedOcrText;
    std::string numericOcrText;
    std::string diagnostics;

private:
    std::vector<std::filesystem::path> m_screenshots;
    std::size_t m_captureCount{0};
    GrayImage m_image;
    std::shared_ptr<const TaskFrameSnapshot> m_frame;
    std::unordered_map<std::string, std::shared_ptr<const GrayImage>> m_templates;
};

} // namespace

TEST_CASE("URA scenario return reaches the actual Finale Main without searching or tapping Skip", "[CareerRuntime][ScenarioAutoAdvance]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    auto const main = root / "testdata/hachimi/ura/captures/turn/career_main_oguri_finale_qualifier_20261014.png";
    auto const event = root / "testdata/hachimi/ura/captures/runtime_frames/ura_finale_after_goal_next.png";
    for (bool alreadyAtMain : {false, true})
    {
        CAPTURE(alreadyAtMain);
        ScreenshotReplayContext context(alreadyAtMain ? std::vector<std::filesystem::path>{main}
            : std::vector<std::filesystem::path>{event, main});
        UmaAssistant::Career::CareerActionExecutor executor(config, resources);
        UmaAssistant::CareerDomain::CareerObservation source;
        source.screenId = "scenario_event";
        source.screenKind = UmaAssistant::CareerDomain::CareerScreenKind::EventChoice;
        auto const intent = UmaAssistant::CareerDomain::ActionIntent::MakeAdvance("Observe the automatic scenario return.");
        REQUIRE(executor.Execute(intent, source, context) == UmaAssistant::Career::ActionExecutionStatus::Success);
        REQUIRE(executor.ConfirmCompletion(intent, source, context));
        auto const handoff = executor.TakeConfirmedObservation();
        REQUIRE(handoff);
        CHECK(handoff->screenId == "career_main");
        CHECK(handoff->stableFrameCount == 2);
        CHECK(context.tapAttempts == 0);
        CHECK(context.requestedWaitMs < 1000);
    }
}

TEST_CASE("EventHandle can finish a support event before training returns to Career Main",
    "[CareerRuntime][CareerEventHandle]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    auto const event = root / "testdata/hachimi/ura/captures/event/support_event_result_ura_3.png";
    auto const main = root / "testdata/hachimi/ura/captures/runtime_frames/training_main_turn2_ura.png";
    ScreenshotReplayContext context({event, event, event, main, main});
    UmaAssistant::Career::CareerActionExecutor executor(config, resources);
    UmaAssistant::CareerDomain::CareerObservation source;
    source.screenId = "training_selection";
    source.screenKind = UmaAssistant::CareerDomain::CareerScreenKind::TrainingSelect;

    REQUIRE(executor.ConfirmCompletion(
        UmaAssistant::CareerDomain::ActionIntent::MakeTraining("power"), source, context));
    auto const handoff = executor.TakeConfirmedObservation();
    REQUIRE(handoff);
    CHECK(handoff->screenId == "career_main");
    CHECK(handoff->stableFrameCount == 2);
    CHECK(context.CaptureCount() >= 5);
    CHECK(context.tapAttempts == 0);
}

TEST_CASE("Event dialogue panels cannot satisfy the Career Main action marker",
    "[CareerRuntime][Replay][CareerMainGuard]")
{
    const auto root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    for (const auto& fixture : std::vector<std::filesystem::path>{
        "testdata/hachimi/ura/captures/playthrough/classic/classic_cycle_after_milech_update.png",
        "testdata/hachimi/ura/captures/playthrough/debut/turn3_after_event.png",
        "testdata/hachimi/ura/captures/runtime_frames/support_event_choice_ura.png"})
    {
        CAPTURE(fixture);
        ScreenshotReplayContext context({root / fixture});
        CareerScreenObserver observer(resources);
        // Isolate the Main guard even when the Effects marker would normally
        // recognize this event first. Both independent frames must reject it.
        const auto main = observer.ObserveScreens(context, {"career_main"});
        CHECK(main.screenId == "unknown");
        CHECK_FALSE(main.visualFrameEvidence);
        CHECK(context.CaptureCount() >= 2);
        CHECK(context.tapAttempts == 0);
    }
}

TEST_CASE("Consecutive event choices stay events until the actual Career Main appears",
    "[CareerRuntime][Replay][CareerMainGuard]")
{
    const auto root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    const auto first = root / "testdata/hachimi/ura/captures/playthrough/debut/turn3_after_event.png";
    const auto second = root / "testdata/hachimi/ura/captures/runtime_frames/support_event_choice_ura.png";
    const auto main = root / "testdata/hachimi/ura/captures/turn/career_main_normal_bluestacks_mac_20261023.png";
    ScreenshotReplayContext context({first, first, second, second, main, main});
    CareerScreenObserver observer(resources);
    auto transition = CareerTransitionPolicy::AfterAction({}, "training_selection", "training.speed");
    for (const auto* expected : {"event_choice", "event_choice", "career_main"})
    {
        const auto observation = observer.ObserveTransition(context, transition);
        REQUIRE(observation.screenId == expected);
        CHECK(observation.stableFrameCount == 2);
        transition = CareerTransitionPolicy::AfterAction(transition, observation.screenId, "event.choice_first");
    }
    CHECK(context.CaptureCount() == 6);
    CHECK(context.tapAttempts == 0);
}

TEST_CASE("Career fixed screenshots report recognition work and elapsed time", "[CareerPerformance]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    for (auto const& fixture : std::vector<std::pair<std::string, std::string>>{
        {"turn/career_main_oguri_predebut_mumu_20261013.png", "career_main"},
        {"turn/rest_confirmation_ura.png", "rest_confirmation"},
        {"settlement/rewards_support_mumu_20261013.png", "rewards"}})
    {
        ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures" / fixture.first});
        CareerScreenObserver observer(resources);
        std::vector<double> elapsed;
        for (int iteration = 0; iteration < 22; ++iteration)
        {
            auto const started = std::chrono::steady_clock::now();
            auto const transition = CareerTransitionPolicy::FromObservation(fixture.second);
            auto const observation = observer.ObserveTransition(context, transition);
            REQUIRE(observation.screenId == fixture.second);
            if (iteration >= 2)
                elapsed.push_back(std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - started).count());
        }
        std::sort(elapsed.begin(), elapsed.end());
        std::cout << "CAREER_BENCH " << fixture.second << " captures=" << context.CaptureCount()
            << " matches=" << context.matchCalls << " ocr=" << context.ocrCalls
            << " waitMs=" << context.requestedWaitMs << " medianMs=" << elapsed[10]
            << " p95Ms=" << elapsed[18] << '\n';
    }
}

TEST_CASE("Independent Training tab recognizes both selected label variants", "[CareerTransition][Replay]")
{
    const auto root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    CareerVisualResources resources(config);
    REQUIRE(resources.IsReady());
    auto const& execution = resources.GetExecutionDefinition();
    const std::vector<std::pair<std::string, bool>> fixtures{
        {"testdata/hachimi/ura/captures/entry/independent_final_confirmation_bluestacks_20261202.png", true},
        {"tests/UmamusumeWpfGui.Tests/Fixtures/Independent/skills-final-confirmation-reset.png", true},
        {"testdata/hachimi/ura/captures/entry/career_final_confirmation_mumu_20261012.png", false},
    };
    for (auto const& [path, selected] : fixtures)
        for (auto const* name : {"independent_mode_selected_probe", "independent_mode_select_confirm"})
        {
            INFO(path << " / " << name);
            ScreenshotReplayContext context({root / path});
            REQUIRE(context.CaptureScreen());
            auto const* task = execution.TryGetTask(name);
            REQUIRE(task != nullptr);
            CHECK(UmaAssistant::TaskEngine::RecognitionPipeline::EvaluateTask(
                execution, name, *task, context).matched == selected);
        }
}

TEST_CASE("Stable entry uses one two-frame observation and training reuses a valid graph frame", "[CareerTransition][Replay]")
{
    const auto root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    SECTION("stable entry does not repeat its two-frame proof")
    {
        ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures/entry/career_final_confirmation_mumu_20261012.png"});
        CareerScreenObserver observer(resources);
        const auto observation = observer.ObserveStableScreens(context, {"career_final_confirmation"});
        CHECK(observation.screenId == "career_final_confirmation");
        CHECK(observation.stableFrameCount == 2);
        CHECK(context.CaptureCount() == 2);
        CHECK(context.requestedWaitMs == 120);
    }
    SECTION("training destination consumes the graph frame once without training OCR")
    {
        ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures/runtime_frames/training_selection_ura.png"});
        REQUIRE(context.CaptureScreen());
        auto seed = context.GetCurrentFrame();
        CareerScreenObserver observer(resources);
        auto transition = CareerTransitionPolicy::AfterAction({}, "career_main", "action.training", "training.selection.confirmed");
        auto observation = observer.ObserveTransition(context, transition, seed);
        CHECK(observation.screenId == "training_selection");
        CHECK(observation.stableFrameCount == 2);
        CHECK(context.CaptureCount() == 2);
        CHECK(context.ocrCalls == 0);
        for (auto const& path : context.matchedPaths)
        {
            CHECK(path.find("settlement") == std::string::npos);
            CHECK(path.find("skill/templates") == std::string::npos);
            CHECK(path.find("race/templates") == std::string::npos);
        }
        const auto captures = context.CaptureCount();
        observation = observer.ObserveTransition(context, transition, seed); // seed no longer current
        CHECK(observation.screenId == "training_selection");
        CHECK(context.CaptureCount() == captures + 2);
    }
}

TEST_CASE("Captured turn dialogs provide independent frame proof and an authored OK button",
    "[CareerTransition][Replay][TurnConfirmationSpeed]")
{
    const auto root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    struct Fixture { std::string capture; std::string screen; std::string task; };
    for (const auto& fixture : std::vector<Fixture>{
        {"testdata/hachimi/ura/captures/turn/rest_confirmation_ura.png", "rest_confirmation", "rest_confirmation_rest_confirm"},
        {"testdata/hachimi/ura/captures/turn/summer_rest_dialog.png", "summer_rest_confirmation", "rest_confirmation_rest_confirm"},
        {"testdata/hachimi/ura/captures/turn/infirmary_confirm.png", "infirmary_confirmation", "infirmary_confirmation_ok"},
        {"testdata/hachimi/ura/captures/turn/recreation_confirmation.png", "recreation_confirmation", "recreation_confirmation_ok"}})
    {
        DYNAMIC_SECTION(fixture.screen)
        {
            ScreenshotReplayContext context({root / fixture.capture});
            CareerScreenObserver observer(resources);
            const auto observation = observer.ObserveScreens(context, {fixture.screen});
            REQUIRE(observation.screenId == fixture.screen);
            CHECK(observation.stableFrameCount == 2);
            REQUIRE(observation.visualFrameEvidence);
            CHECK(context.CaptureCount() == 2);
            const auto button = resources->MatchExecutionTask(fixture.task, context,
                observation.visualFrameEvidence->frameId);
            CHECK(button.found);
            CHECK(button.frameId == observation.visualFrameEvidence->frameId);
            CHECK(context.tapAttempts == 0);
        }
    }
}

TEST_CASE("Main anchor hints rematch each frame and retain authored fallback and geometry boundaries", "[CareerTransition][Replay]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures/turn/career_main_oguri_predebut_mumu_20261013.png"});
    CareerScreenObserver observer(resources);
    const auto transition = CareerTransitionPolicy::FromObservation("career_main");
    REQUIRE(observer.ObserveTransition(context, transition).screenId == "career_main");
    REQUIRE(context.mainAnchorSearches.size() == 2);
    CHECK(context.mainAnchorSearches.front().width == 500);
    CHECK(context.mainAnchorSearches.back().width < 500);
    CHECK(context.CaptureCount() == 2);
    context.mainAnchorSearches.clear();
    context.rejectNarrowMainAnchor = true;
    REQUIRE(observer.ObserveTransition(context, transition).screenId == "career_main");
    REQUIRE(context.mainAnchorSearches.size() == 4);
    CHECK(context.mainAnchorSearches[0].width < 500);
    CHECK(context.mainAnchorSearches[1].width == 500);
    CHECK(context.mainAnchorSearches[2].width < 500);
    CHECK(context.mainAnchorSearches[3].width == 500);
    context.mainAnchorSearches.clear();
    context.rejectNarrowMainAnchor = false;
    ++context.geometryGeneration;
    REQUIRE(observer.ObserveTransition(context, transition).screenId == "career_main");
    REQUIRE(context.mainAnchorSearches.size() == 2);
    CHECK(context.mainAnchorSearches.front().width == 500);
    observer.ResetForEntry();
    context.mainAnchorSearches.clear();
    REQUIRE(observer.ObserveTransition(context, transition).screenId == "career_main");
    REQUIRE(context.mainAnchorSearches.size() == 2);
    CHECK(context.mainAnchorSearches.front().width == 500);
}

TEST_CASE("Infirmary perception uses main colored button regions and score gap", "[CareerTransition][Replay]")
{
    const auto root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    for (auto const& [file, expected] : std::vector<std::pair<std::string, bool>>{
        {"infirmary_current.png", true}, {"infirmary_unavailable_reference.png", false}, {"infirmary_unavailable_shifted.png", false}})
    {
        CAPTURE(file);
        ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures/turn" / file});
        CareerScreenObserver observer(resources);
        const auto observed = observer.ObserveTransition(context, CareerTransitionPolicy::FromObservation("career_main"));
        REQUIRE(observed.screenId == "career_main");
        REQUIRE(observed.infirmaryEvidence.IsReliable());
        CHECK(observed.infirmaryAvailable == expected);
        REQUIRE_FALSE(context.infirmaryRois.empty());
        for (const auto& roi : context.infirmaryRois)
        {
            REQUIRE(roi);
            CHECK(roi->width == 170);
            CHECK(roi->height == 62);
            CHECK((roi->x == 130 || roi->x == 250));
        }
        for (const auto& algorithm : context.infirmaryAlgorithms) CHECK(algorithm == "MatchTemplateColor");
    }
    SECTION("The lit button is also recognized in the summer shifted position")
    {
        ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures/turn/infirmary_unavailable_shifted.png"});
        auto image = UmaAssistant::Resources::WicImageDecoder::decode_file(
            root / "testdata/hachimi/ura/captures/turn/infirmary_unavailable_shifted.png");
        const auto* active = resources->FindAsset("career.infirmary.available");
        REQUIRE(active);
        const auto marker = context.LoadTemplateImage(active->path);
        REQUIRE(marker);
        REQUIRE(image.width >= 260 + marker->width);
        REQUIRE(image.height >= 1420 + marker->height);
        REQUIRE(marker->rgba.size() == marker->gray.size() * 4);
        // Match the existing main regression: put the active colored glyphs
        // at the authored shifted button without changing other page content.
        for (int y = 0; y < marker->height; ++y)
            for (int x = 0; x < marker->width; ++x)
            {
                const auto source = static_cast<std::size_t>(y * marker->width + x);
                const auto destination = static_cast<std::size_t>((1420 + y) * image.width + 260 + x);
                image.gray[destination] = marker->gray[source];
                std::copy_n(marker->rgba.begin() + static_cast<std::ptrdiff_t>(source * 4), 4,
                    image.rgba.begin() + static_cast<std::ptrdiff_t>(destination * 4));
            }
        context.frameOverride = std::move(image);
        CareerScreenObserver observer(resources);
        const auto observed = observer.ObserveTransition(context, CareerTransitionPolicy::FromObservation("career_main"));
        REQUIRE(observed.screenId == "career_main");
        CHECK(observed.infirmaryAvailable);
    }
}

TEST_CASE("Career observer replays a packaged Home screenshot on one captured frame", "[CareerRuntime][Replay]")
{
    const auto sourceRoot = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    const auto resourceRoot = sourceRoot / "resource";
    const auto replayRoot = sourceRoot / "testdata/hachimi/ura/captures/runtime_frames";
    const auto manifestPath = WriteSmallReplayManifest(resourceRoot);

    CareerRuntimeConfig config;
    config.resourceDirectory = resourceRoot;
    config.manifestPath = UmaAssistant::Paths::ToUtf8(manifestPath);
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    CHECK(resources->GetScenarioId() == "ura");
    CHECK(resources->GetResourceVersion() == "runtime-replay-test");
    CHECK(resources->FindScreen("home") != nullptr);
    CHECK(resources->FindScreen("career_main") != nullptr);

    ScreenshotReplayContext context({
        replayRoot / "ura_returned_home.png",
        replayRoot / "ura_returned_home.png"});
    CareerScreenObserver observer(resources);
    const auto observation = observer.Observe(context);

    CHECK(context.CaptureCount() == std::size_t{2});
    CHECK(observation.screenId == "home");
    CHECK(observation.score >= 0.86);
    CHECK(observation.screenKind == UmaAssistant::CareerDomain::CareerScreenKind::Unknown);
    const auto frame = context.GetCurrentFrame();
    REQUIRE(frame != nullptr);
    CHECK(frame->frameId == 2);
    CHECK(frame->rgbaPixels.size() == static_cast<std::size_t>(frame->width) * frame->height * 4);
}

TEST_CASE("Career entry recognizes Scenario Select despite its selected Home tab", "[CareerRuntime][Replay][Entry]")
{
    const auto resourceRoot = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR) / "resource";
    CareerRuntimeConfig config;
    config.resourceDirectory = resourceRoot;
    config.manifestPath = UmaAssistant::Paths::ToUtf8(resourceRoot / "hachimi/ura/manifest.json");
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());

    ScreenshotReplayContext context({
        resourceRoot.parent_path() / "testdata/hachimi/ura/captures/runtime_frames/scenario_select_ura.png"});
    context.ocrDetections = {
        {"Scenario Select", 25, 205, 235, 35, 0.99},
        {"the URA Finale!", 590, 1120, 240, 35, 0.99}};
    REQUIRE(context.CaptureScreen());
    const auto* home = resources->FindScreen("home");
    REQUIRE(home != nullptr);
    REQUIRE_FALSE(home->templates.empty());
    const auto& tab = home->templates.front();
    // This shared navigation marker is present on both Home and Scenario Select.
    REQUIRE(context.MatchTemplate(tab.path, tab.threshold, tab.roi).found);

    CareerScreenObserver observer(resources);
    UmaAssistant::CareerDomain::CareerObservation unselectedHome;
    unselectedHome.screenId = "home_unselected";
    observer.RememberObservation(unselectedHome);
    const auto observation = observer.Observe(context);
    CHECK(observation.screenId == "scenario_select");
}

TEST_CASE("Every scenario remains Scenario Select and shares the transparent right arrow",
    "[CareerRuntime][Replay][Entry][ScenarioSelection]")
{
    const auto root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    const auto* arrow = resources->FindExecutionTask("scenario_select_scenario_next_card");
    REQUIRE(arrow != nullptr);
    REQUIRE(arrow->templatePath);
    const auto marker = UmaAssistant::Resources::WicImageDecoder::decode_file_utf8(*arrow->templatePath);
    REQUIRE_FALSE(marker.rgba.empty());
    CHECK(marker.rgba[3] == 0);

    auto const scenarios = {"ura", "aoharu", "climax", "grand_concert", "grand_masters"};
    for (auto const* scenario : scenarios)
    {
        CAPTURE(scenario);
        ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures/scenario_select_20261022"
            / (std::string(scenario) + ".png")});
        REQUIRE(context.CaptureScreen());
        const auto* selection = resources->FindScreen("scenario_select");
        REQUIRE(selection);
        const auto& header = selection->templates.at(1);
        const auto headerMatch = context.MatchTemplateAdvanced(header.path, header.threshold, header.roi,
            header.algorithm, 900, 1600, {});
        CAPTURE(headerMatch.score);
        CHECK(headerMatch.found);
        CareerScreenObserver observer(resources);
        const auto observation = observer.ObserveStableScreens(context, {"career_continue", "scenario_select"});
        REQUIRE(observation.screenId == "scenario_select");
        const auto frame = context.GetCurrentFrame();
        REQUIRE(frame);
        for (auto const* card : scenarios)
        {
            CAPTURE(card);
            const auto match = resources->MatchAsset(
                std::string("career.entry.scenario.") + card + "_card", context, frame->frameId);
            CAPTURE(match.score);
            CHECK(match.found == (std::string(scenario) == card));
        }
        // Next sits on each scenario's own background; only the button interior is matched.
        const auto next = resources->MatchExecutionTask("scenario_select_scenario_next", context, frame->frameId);
        CAPTURE(next.score);
        CHECK(next.found);
        const auto right = resources->MatchExecutionTask("scenario_select_scenario_next_card", context, frame->frameId);
        CAPTURE(right.score);
        REQUIRE(right.found);
        CHECK(right.CenterX() >= 840);
        CHECK(right.CenterX() <= 895);
        CHECK(right.CenterY() >= 690);
        CHECK(right.CenterY() <= 780);
    }
}

TEST_CASE("Career support formation distinguishes disabled and enabled Start buttons",
    "[CareerRuntime][Replay][Entry]")
{
    const auto sourceRoot = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = sourceRoot / "resource";
    config.manifestPath = UmaAssistant::Paths::ToUtf8(config.resourceDirectory / "hachimi/ura/manifest.json");
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    for (auto const& fixture : std::vector<std::pair<std::string, std::string>>{
        {"entry/support_select_ura.png", "support_select"},
        {"entry/support_autofill_prompt_ura.png", "support_autofill_confirmation"},
        {"entry/support_autofilled_ura.png", "support_ready"}})
    {
        CAPTURE(fixture.first);
        ScreenshotReplayContext context({sourceRoot / "testdata/hachimi/ura/captures" / fixture.first});
        context.ocrDetections = {
            {"Support Formation", 20, 40, 400, 60, 0.99},
            {"Auto-Fill", 400, 1100, 250, 60, 0.99},
            {"Start Career!", 350, 1300, 250, 60, 0.99}};
        CareerScreenObserver observer(resources);
        CHECK(observer.Observe(context).screenId == fixture.second);
    }
}

TEST_CASE("Career entry recognizes live MuMu Support Formation with an empty borrowed slot",
    "[CareerRuntime][Replay][Entry][LiveSupport]")
{
    auto const sourceRoot = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = sourceRoot / "resource";
    config.manifestPath = UmaAssistant::Paths::ToUtf8(config.resourceDirectory / "hachimi/ura/manifest.json");
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    ScreenshotReplayContext context({sourceRoot / "testdata/hachimi/ura/captures/entry/support_select_mumu_guest_empty_20261012.png"});
    context.nativeOcr = true;
    REQUIRE(context.CaptureScreen());
    std::string recognizedText;
    for (auto const& detection : context.RecognizeText("en-US")) recognizedText += detection.text + "\n";
    CAPTURE(recognizedText);
    for (auto const* id : {"support_select", "support_ready", "support_autofill_confirmation"})
    {
        auto const* screen = resources->FindScreen(id);
        REQUIRE(screen != nullptr);
        auto const& marker = screen->templates.front();
        auto const match = context.MatchTemplate(marker.path, marker.threshold, marker.roi, marker.algorithm);
        UNSCOPED_INFO(std::string(id) + " score=" + std::to_string(match.score));
    }
    CareerScreenObserver observer(resources);
    CHECK(observer.ObserveScreens(context, {"support_select", "support_ready", "support_autofill_confirmation"}).screenId == "support_select");
    CHECK(observer.Observe(context).screenId == "support_select");
    auto const* autoFill = resources->FindAction("support_select", "support.auto_fill");
    REQUIRE(autoFill != nullptr);
    CHECK(UmaAssistant::TaskEngine::RecognitionPipeline::EvaluateSameFrameMonitors(
        resources->GetExecutionDefinition(), {autoFill->taskName}, context).has_value());
}

TEST_CASE("Epithet recognition uses its cropped title without OCR and rejects Runner markers",
    "[CareerRuntime][Replay][CareerEpithetTemplate]")
{
    const auto root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    for (const auto* file : {"settlement/career_epithet_after_rating_record_updated.png",
        "settlement/career_epithet_bluestacks_mac_20261023.png"})
    {
        for (bool resume : {false, true})
        {
            CAPTURE(file, resume);
            ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures" / file});
            context.ocrDetections = {{"rpitnet", 401, 70, 95, 25, 0.0}};
            CareerScreenObserver observer(resources);
            UmaAssistant::CareerDomain::CareerObservation previous;
            previous.screenId = "career_result_close";
            observer.RememberObservation(previous);
            const auto transition = CareerTransitionPolicy::AfterAction({}, "career_result_close", "career.close");
            const auto observed = resume
                ? observer.ObserveScreens(context, {"career_epithet", "race_runner"}, true)
                : observer.ObserveTransition(context, transition);
            REQUIRE(observed.screenId == "career_epithet");
            CHECK(context.ocrCalls == 0);
            const auto* runner = resources->FindScreen("race_runner");
            REQUIRE(runner);
            for (const auto& marker : runner->templates)
            {
                const auto match = context.MatchTemplateAdvanced(marker.path, marker.threshold,
                    marker.roi, marker.algorithm, 900, 1600, {});
                INFO("Runner false-positive score " << match.score);
                CHECK_FALSE(match.found);
            }
            CHECK(context.tapAttempts == 0);
        }
    }
}

TEST_CASE("Native Career perception identifies real entry turn event race and settlement frames",
    "[CareerRuntime][Replay][NativePerceptionParity]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = UmaAssistant::Paths::ToUtf8(config.resourceDirectory / "hachimi/ura/manifest.json");
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    for (auto const& fixture : std::vector<std::pair<std::string, std::string>>{
        {"testdata/hachimi/ura/captures/entry/support_ready_mumu_20261012.png", "support_ready"},
        {"testdata/hachimi/ura/captures/entry/support_after_selection_mumu_20261012.png", "support_ready"},
        {"testdata/hachimi/ura/captures/entry/career_final_confirmation_mumu_20261012.png", "career_final_confirmation"},
        {"testdata/hachimi/ura/captures/entry/career_start_ura.png", "support_select"},
        {"testdata/hachimi/ura/captures/entry/legacy_select_ura.png", "legacy_select"},
        {"testdata/hachimi/ura/captures/runtime_frames/training_selection_ura.png", "training_selection"},
        {"testdata/hachimi/ura/captures/turn/rest_confirmation_ura.png", "rest_confirmation"},
        {"testdata/hachimi/ura/captures/event/acupuncturist_no_worries_choice.png", "event_choice"},
        {"testdata/hachimi/ura/captures/runtime_frames/support_event_choice_ura.png", "event_choice"},
        {"testdata/hachimi/ura/captures/skill/career_skill_race_day_490_sample.png", "race_day"},
        {"testdata/hachimi/ura/captures/settlement/career_complete_close.png", "career_complete_close"},
        {"testdata/hachimi/ura/captures/settlement/career_epithet_after_rating_record_updated.png", "career_epithet"},
        {"testdata/hachimi/ura/captures/settlement/rating_record_updated.png", "career_rating_record_updated"},
        {"testdata/hachimi/ura/captures/settlement/new_scenario_record_mumu_20261214.png", "career_scenario_record"},
        {"testdata/hachimi/ura/captures/settlement/event_research_gauge_mumu_20261224.png", "event_research_gauge"},
        {"testdata/hachimi/ura/captures/settlement/event_research_gauge_frame2_mumu_20261224.png", "event_research_gauge"},
        {"testdata/hachimi/ura/captures/skill/career_skill_learn_sample.png", "career_skills"},
        {"testdata/hachimi/ura/captures/skill/career_skill_confirmation_sample.png", "career_skills"},
        {"testdata/hachimi/ura/captures/skill/career_skill_learned_sample.png", "career_skills"},
        {"testdata/hachimi/ura/captures/skill/career_skill_exit_confirmation_sample.png", "career_skills"},
        {"testdata/hachimi/ura/captures/skill/career_skill_obtained_sample.png", "career_skills"}})
    {
        CAPTURE(fixture.first);
        ScreenshotReplayContext context({root / fixture.first});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        auto const* expected = resources->FindScreen(fixture.second);
        REQUIRE(expected != nullptr);
        REQUIRE(context.CaptureScreen());
        auto const& primary = expected->templates.front();
        auto const raw = context.MatchTemplate(primary.path, primary.threshold, primary.roi,
            primary.requiresAlphaMatching ? "MatchTemplateColor" : primary.algorithm);
        CAPTURE(raw.score);
        std::string text;
        for (auto const& detection : context.RecognizeText("en-US")) text += detection.text + "\n";
        CAPTURE(text);
        auto const observation = expected->flow == "entry"
            ? observer.ObserveScreens(context, {}, true) : observer.ObserveCareer(context);
        CHECK(observation.screenId == fixture.second);
    }
}

TEST_CASE("MuMu Oguri pre-debut main remains a turn screen during startup resume and goal probing",
    "[CareerRuntime][Replay][CareerStartupMainRegression]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = UmaAssistant::Paths::ToUtf8(config.resourceDirectory / "hachimi/ura/manifest.json");
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures/turn/career_main_oguri_predebut_mumu_20261013.png"});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    bool allowResume = false;
    SECTION("Fresh startup") {}
    SECTION("Resumed Career") { allowResume = true; }
    SECTION("A goal header correlation still requires its actual Next button")
    {
        allowResume = true;
        context.forceGoalHeader = true;
    }
    SECTION("An action armed goal completion")
    {
        UmaAssistant::CareerDomain::CareerObservation source;
        source.screenId = "career_main";
        observer.RememberObservation(source);
        observer.SetObservationPolicy({.goalProbeArmed = true});
    }
    REQUIRE(context.CaptureScreen());
    for (auto const* id : {"career_main", "goal_objective_complete"})
    {
        auto const* screen = resources->FindScreen(id);
        REQUIRE(screen != nullptr);
        auto const& marker = screen->templates.front();
        auto const match = context.MatchTemplate(marker.path, marker.threshold, marker.roi, marker.algorithm);
        INFO(id << " primary score=" << match.score);
        if (std::string(id) == "career_main")
        {
            for (auto const& required : screen->requiredTemplates)
            {
                auto const proof = context.MatchTemplate(required.path, required.threshold, required.roi, required.algorithm);
                INFO("Training score=" << proof.score);
                CHECK(proof.found);
            }
        }
    }
    auto const observation = observer.ObserveScreens(context, {}, allowResume);
    CHECK(observation.screenId == "career_main");
    auto const* mainScreen = resources->FindScreen("career_main");
    REQUIRE(mainScreen != nullptr);
    auto const countdownRegion = std::find_if(mainScreen->ocrRegions.begin(), mainScreen->ocrRegions.end(),
        [](auto const& region) { return region.semanticId == "objective.turns_left"; });
    REQUIRE(countdownRegion != mainScreen->ocrRegions.end());
    REQUIRE(countdownRegion->numericRoi.has_value());
    std::string countdownText;
    for (auto const& text : context.RecognizeText("en-US", TaskRoi{10, 90, 175, 140}))
        countdownText += text.text + "\n";
    INFO("Countdown OCR: " << countdownText);
    INFO("Processed OCR: " << context.processedOcrText);
    INFO("Numeric OCR: " << context.numericOcrText);
    INFO("Diagnostics: " << context.diagnostics);
    CHECK(observation.turnsToGoal == 11);
}

TEST_CASE("Career main reads outlined mood badges including the live BlueStacks macOS frame",
    "[CareerRuntime][Replay][Mood]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    for (const auto& [fixture, mood] : std::vector<std::pair<std::string, std::string>>{
        {"turn/career_main_normal_bluestacks_mac_20261023.png", "normal"},
        {"turn/career_main_oguri_predebut_mumu_20261013.png", "normal"},
        {"training/training_main_before_debut_race_ura.png", "good"},
        {"turn/career_main_oguri_finale_training_available.png", "great"}})
    {
        CAPTURE(fixture);
        ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures" / fixture});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);

        const auto observation = observer.ObserveScreens(context, {"career_main"});

        INFO("Processed OCR: " << context.processedOcrText);
        INFO("Diagnostics: " << context.diagnostics);
        REQUIRE(observation.screenId == "career_main");
        REQUIRE(observation.moodEvidence.IsReliable());
        CHECK(observation.moodEvidence.Value() == mood);
        CHECK(observation.moodText == mood);
        CHECK(context.tapAttempts == 0);
    }
}

TEST_CASE("Recovered mood is discarded when the badge becomes unreadable",
    "[CareerRuntime][Replay][Mood]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    auto const capture = root / "testdata/hachimi/ura/captures/turn/career_main_normal_bluestacks_mac_20261023.png";
    ScreenshotReplayContext context({capture});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    const auto initial = observer.ObserveScreens(context, {"career_main"});
    REQUIRE(initial.moodText == "normal");

    auto const* main = resources->FindScreen("career_main");
    REQUIRE(main != nullptr);
    const auto region = std::find_if(main->ocrRegions.begin(), main->ocrRegions.end(),
        [](const auto& item) { return item.semanticId == "mood.current"; });
    REQUIRE(region != main->ocrRegions.end());
    auto image = UmaAssistant::Resources::WicImageDecoder::decode_file(capture);
    for (int y = region->roi.y; y < region->roi.y + region->roi.height; ++y)
        for (int x = region->roi.x; x < region->roi.x + region->roi.width; ++x)
        {
            const auto pixel = static_cast<std::size_t>(y) * image.width + x;
            image.gray[pixel] = 0;
            image.rgba[pixel * 4] = image.rgba[pixel * 4 + 1] = image.rgba[pixel * 4 + 2] = 0;
            image.rgba[pixel * 4 + 3] = 255;
        }
    context.frameOverride = std::move(image);

    const auto unreadable = observer.ObserveScreens(context, {"career_main"});

    REQUIRE(unreadable.screenId == "career_main");
    CHECK_FALSE(unreadable.moodEvidence.HasValue());
    CHECK_FALSE(unreadable.moodText.has_value());
    CHECK(context.tapAttempts == 0);
}

TEST_CASE("Finale training main remains a decision page after a goal update",
    "[CareerRuntime][Replay][CareerRaceEntryRegression]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = UmaAssistant::Paths::ToUtf8(config.resourceDirectory / "hachimi/ura/manifest.json");
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures/turn/career_main_oguri_finale_training_available.png"});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    const auto transition = CareerTransitionPolicy::AfterAction({}, "goal_update", "goal.update_next");

    const auto observation = observer.ObserveTransition(context, transition);

    CHECK(observation.screenId == "career_main");
    CHECK(observation.screenKind == UmaAssistant::CareerDomain::CareerScreenKind::MainTurn);
    CHECK(observation.turnsToGoal == 1);
}

TEST_CASE("An actual single objective complete banner still advances through its authored Next",
    "[CareerRuntime][Replay][CareerStartupMainRegression]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = UmaAssistant::Paths::ToUtf8(config.resourceDirectory / "hachimi/ura/manifest.json");
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures/playthrough/ura/ura_finale_entry_boundary.png"});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    auto const observation = observer.ObserveScreens(context, {"goal_objective_complete"}, true);
    CHECK(observation.screenId == "goal_objective_complete");
    auto const* action = resources->FindAction("goal_objective_complete", "goal.next");
    REQUIRE(action != nullptr);
    auto const* task = resources->FindExecutionTask(action->taskName);
    REQUIRE(task != nullptr);
    REQUIRE(task->templatePath.has_value());
    REQUIRE(task->roi.has_value());
    auto const& bounds = *task->roi;
    auto const next = context.MatchTemplate(*task->templatePath, task->templateThreshold,
        TaskRoi{bounds[0], bounds[1], bounds[2], bounds[3]}, task->algorithm);
    CHECK(next.found);
}

TEST_CASE("Actual Race Lists distinguish the mandatory Race Day boundary from an optional race",
    "[CareerRuntime][Replay][CareerTrainingRaceHandoff]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = UmaAssistant::Paths::ToUtf8(config.resourceDirectory / "hachimi/ura/manifest.json");
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    for (auto const& [file, mandatory] : std::vector<std::pair<std::string, bool>>{
        {"race/race_list_debut_after_training_mumu_20261013.png", true},
        {"playthrough/year2/year2_insufficient_fans_race_list.png", false}})
    {
        CAPTURE(file);
        ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures" / file});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        auto const observed = observer.ObserveScreens(context, {"race_list"}, true);
        REQUIRE(observed.screenId == "race_list");
        CHECK(observed.turnsToGoalEvidence.IsReliable() == mandatory);
        if (mandatory) CHECK(observed.turnsToGoalEvidence.Value() == 0);
    }
}

TEST_CASE("Settlement catalog recognizes every captured optional popup in its actual phase", "[CareerRuntime][Replay][CareerSettlementAudit]")
{
    const auto root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = UmaAssistant::Paths::ToUtf8(config.resourceDirectory / "hachimi/ura/manifest.json");
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    struct Stage { const char* file; const char* previous; const char* expected; bool nextVerified{true}; };
    for (const auto& stage : std::vector<Stage>{
        {"settlement/complete_career_entry.png", "race_runner_result", "complete_career_entry"},
        {"settlement/career_rank_bplus_8533_mumu_20261013.png", "complete_career", "career_rank"},
        {"settlement/complete_career_bluestacks_mac_20261203.png", "complete_career_entry", "complete_career"},
        {"settlement/skill_evolution_unselected_bluestacks_mac_20261203.png", "complete_career", "skill_evolution"},
        {"settlement/skill_evolution_selected_bluestacks_mac_20261203.png", "complete_career", "skill_evolution"},
        {"settlement/skill_evolution_confirmation_bluestacks_mac_20261203.png", "skill_evolution", "skill_evolution_confirmation"},
        {"settlement/skill_evolved_bluestacks_mac_20261203.png", "skill_evolution_confirmation", "skill_evolved"},
        {"settlement/skill_evolved_tap_faded_bluestacks_mac_20261203.png", "skill_evolution_confirmation", "skill_evolved"},
        {"settlement/career_rank_a_10376_bluestacks_mac_20261203.png", "skill_evolved", "career_rank"},
        {"playthrough/ura/ura_sparks_keep_confirmed.png", "sparks_confirmation", "career_result_close"},
        {"settlement/rating_record_updated.png", "career_result_close", "career_rating_record_updated"},
        {"settlement/new_scenario_record_mumu_20261214.png", "career_result_close", "career_scenario_record"},
        {"settlement/career_epithet_after_rating_record_updated.png", "career_rating_record_updated", "career_epithet"},
        {"settlement/career_epithet_bluestacks_mac_20261023.png", "career_result_close", "career_epithet"},
        {"settlement/rewards_support_mumu_20261013.png", "rewards", "rewards"},
        // This older capture has a Next score of 0.709, below the authored
        // 0.78 gate. It must wait for a verified button rather than click it.
        {"playthrough/ura/ura_rewards_next.png", "rewards", "rewards", false},
        {"settlement/rewards_collected.png", "rewards", "rewards_collected"},
        {"settlement/rewards_collected_ticket_mumu_20261013.png", "rewards", "rewards_collected"},
        {"settlement/rewards_collected_full_height_bluestacks_mac_20261023.png", "rewards", "rewards_collected"},
        {"settlement/all_rewards_earned_mumu_20261017.png", "rewards", "all_rewards_earned"},
        {"settlement/rewards_ura_mumu_20261013.png", "rewards_collected", "rewards"},
        {"event/event_reward_mumu_20261013.png", "rewards", "event_reward"},
        {"settlement/event_research_gauge_mumu_20261224.png", "rewards", "event_research_gauge"},
        {"settlement/event_research_gauge_frame2_mumu_20261224.png", "rewards", "event_research_gauge"},
        {"settlement/rewards_event_mumu_20261013.png", "event_reward", "rewards"},
        {"settlement/follow_trainer_limit_mumu_20261013.png", "rewards", "follow_trainer_limit"},
        {"settlement/follow_trainer_full_bluestacks_mac_20261203.png", "rewards", "follow_trainer_full"},
        {"settlement/career_complete_mumu_20261013.png", "follow_trainer_limit", "career_complete"},
        {"settlement/settlement_home_mumu_20261013.png", "career_complete", "home"},
        {"settlement/career_complete_close.png", "rewards_collected", "career_complete_close"},
        {"settlement/event_home_mumu_20261016.png", "career_complete_close", "event_home"},
        {"settlement/event_home_cancelled_mumu_20261016.png", "event_home", "home"},
        {"settlement/career_story_unlocked.png", "career_complete_close", "career_story_unlocked"},
        {"settlement/career_story_unlocked_compact.png", "career_complete_close", "career_story_unlocked_compact"},
        {"settlement/career_story_unlocked_to_home.png", "career_complete_close", "career_story_unlocked_to_home"}})
    {
        CAPTURE(stage.file, stage.previous, stage.expected);
        ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures" / stage.file});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        UmaAssistant::CareerDomain::CareerObservation previous;
        previous.screenId = stage.previous;
        observer.RememberObservation(previous);
        REQUIRE(context.CaptureScreen());
        const auto* markers = resources->FindScreen(stage.expected);
        REQUIRE(markers != nullptr);
        for (const auto& marker : markers->templates)
        {
            const auto score = context.MatchTemplate(marker.path, marker.threshold, marker.roi,
                marker.requiresAlphaMatching ? "MatchTemplateColor" : marker.algorithm);
            UNSCOPED_INFO("primary=" << score.score << " threshold=" << marker.threshold);
        }
        for (const auto& marker : markers->requiredTemplates)
        {
            const auto score = context.MatchTemplate(marker.path, marker.threshold, marker.roi,
                marker.requiresAlphaMatching ? "MatchTemplateColor" : marker.algorithm);
            UNSCOPED_INFO("required=" << score.score << " threshold=" << marker.threshold);
        }
        const auto observed = observer.ObserveCareer(context);
        CHECK(observed.screenId == (stage.nextVerified ? stage.expected : "unknown"));
        const auto* definition = resources->FindScreen(stage.expected);
        REQUIRE(definition != nullptr);
        if (observed.screenId == "home") continue; // Coordinator completes here instead of starting another Career.
        // The Complete Career page also opens Skills for the last skill purchases.
        REQUIRE(definition->actions.size() == (stage.expected == std::string("complete_career_entry") ? 2u : 1u));
        for (const auto& [semantic, action] : definition->actions)
        {
            CAPTURE(semantic);
            CHECK(action.valid);
            CHECK(resources->FindExecutionTask(action.taskName) != nullptr);
        }
    }
}

TEST_CASE("Former full-screen pages are recognized by bounded local crops",
    "[CareerRuntime][Replay][CareerLocalCrops]")
{
    auto const captures = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR) / "testdata/hachimi/ura/captures/runtime_frames";
    CareerRuntimeConfig config;
    config.resourceDirectory = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR) / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    auto const pages = std::vector<std::pair<std::string, std::string>>{
        {"intro_tazuna_ura.png", "career_intro_event"},
        {"ura_finale_after_goal_next.png", "scenario_event"},
        {"ura_final_reward.png", "reward"},
        {"ura_rewards_support_loaded.png", "reward_support"},
        {"ura_final_runner_ready2.png", "race_playback"},
        {"ura_prelim_playback_ready.png", "race_playback_settings"},
        {"ura_final_race_live.png", "race_live"},
        {"ura_final_finish.png", "race_result"},
        {"ura_finale_entry.png", "goal_complete"},
        {"ura_post_finish_loaded.png", "career_rank"},
        {"ura_career_rank_next.png", "sparks"},
        {"ura_sparks_confirmed.png", "sparks_confirmation"},
        {"training_turn2_result_ura.png", "training_result"}};
    for (auto const& [file, id] : pages)
        for (auto const& [otherFile, otherId] : pages)
        {
            CAPTURE(otherFile, id);
            auto const* screen = resources->FindScreen(id);
            REQUIRE(screen != nullptr);
            REQUIRE(screen->templates.size() == 1);
            REQUIRE(screen->templates.front().roi);
            CHECK(screen->templates.front().roi->width < 400);
            ScreenshotReplayContext context({captures / otherFile});
            CareerScreenObserver observer(resources);
            CHECK((observer.ObserveScreens(context, {id}).screenId == id) == (id == otherId));
        }
}

TEST_CASE("Login bonus Skip is not mistaken for the Career opening", "[CareerRuntime][Replay][ScreenRecovery]")
{
    // Both pages share the Skip icon. The speaker name is matched by its glyphs,
    // because Tesseract (Windows) cannot read it over the character art.
    auto const captures = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR) / "testdata/hachimi/ura/captures";
    CareerRuntimeConfig config;
    config.resourceDirectory = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR) / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    for (auto const* file : {"recovery/login_bonus_skip_bluestacks_mac_20261204.png",
             "recovery/login_bonus_oguri_skip_bluestacks_mac_20261204.png"})
    {
        CAPTURE(file);
        ScreenshotReplayContext context({captures / file});
        CareerScreenObserver observer(resources);
        CHECK(observer.ObserveScreens(context, {"career_intro_event"}).screenId != "career_intro_event");
    }
    ScreenshotReplayContext intro({captures / "runtime_frames/intro_tazuna_ura.png"});
    CareerScreenObserver observer(resources);
    CHECK(observer.ObserveScreens(intro, {"career_intro_event"}).screenId == "career_intro_event");
}

TEST_CASE("Race result crops verify both the race title and first place on real frames",
    "[CareerRuntime][Replay][CareerLocalCrops]")
{
    auto const captures = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR) / "testdata/hachimi/ura/captures";
    CareerRuntimeConfig config;
    config.resourceDirectory = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR) / "resource";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    UmaAssistant::Career::CareerActionExecutor executor(config, resources);
    for (auto const& [file, title] : std::vector<std::pair<std::string, std::string>>{
        {"runtime_frames/debut_race_result_wait.png", "debut"},
        {"runtime_frames/ura_tenno_result.png", "tenno_sho_autumn"},
        {"runtime_frames/ura_prelim_finish.png", "ura_qualifier"},
        {"runtime_frames/ura_semifinal_result.png", "ura_semifinal"},
        {"runtime_frames/ura_final_finish.png", "ura_final"},
        {"race/race_view_results_cosmos_sho_3rd_mumu_20261012.png", ""},
        {"race/race_retry_declined_ura_final_3rd_mumu_20261016.png", ""}})
        for (auto const* candidate : {"debut", "nhk_mile_cup", "mile_championship", "kawasaki_kinen",
            "february_stakes", "tenno_sho_autumn", "arima_kinen", "ura_qualifier", "ura_semifinal", "ura_final"})
        {
            CAPTURE(file, candidate);
            ScreenshotReplayContext context({captures / file});
            auto const result = executor.MatchRaceResult({candidate,
                std::string("career.runtime_frame:race_result_title_") + candidate, 1, 0.95}, context);
            CHECK(result.has_value() == (title == candidate));
        }
}

TEST_CASE("Grand Masters main reads its moved turn counter, goal and command row",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_masters/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const capture = root / "testdata/hachimi/grand_masters/captures/turn/career_main_predebut_20261213.png";

    SECTION("observation")
    {
        ScreenshotReplayContext context({capture});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        auto const observation = observer.ObserveScreens(context, {}, true);
        INFO("Numeric OCR: " << context.numericOcrText);
        INFO("Diagnostics: " << context.diagnostics);
        CHECK(observation.screenId == "career_main");
        CHECK(observation.turnsToGoal == 11);
        REQUIRE(observation.goalText.has_value());
        CHECK(observation.goalText->find("Junior Make Debut") != std::string::npos);
        REQUIRE(observation.turnPositionText.has_value());
        CHECK(observation.turnPositionText->find("Pre-Debut") != std::string::npos);
        REQUIRE(observation.infirmaryEvidence.IsReliable());
        CHECK_FALSE(observation.infirmaryAvailable);
    }

    SECTION("the turn card and goal frame color is not fixed")
    {
        // Repaint the red shell (turn card, digits, goal frame) in other hues;
        // reading and matching must not depend on it.
        auto const source = UmaAssistant::Resources::WicImageDecoder::decode_file(capture);
        for (auto const& [name, channels] : std::vector<std::pair<std::string, std::array<int, 3>>>{
                 {"blue", {2, 1, 0}}, {"green", {1, 0, 2}}, {"yellow", {0, 0, 2}}})
        {
            CAPTURE(name);
            auto image = source;
            int repainted = 0;
            const auto repaint = [&](int x0, int y0, int x1, int y1) {
                for (int y = y0; y < y1; ++y)
                    for (int x = x0; x < x1; ++x)
                    {
                        const auto index = static_cast<std::size_t>(y * image.width + x);
                        auto* pixel = &image.rgba[index * 4];
                        const int r = pixel[0], g = pixel[1], b = pixel[2];
                        if (r < 150 || r - g < 60 || r - b < 60) continue;
                        const std::array<int, 3> original{r, g, b};
                        for (int c = 0; c < 3; ++c) pixel[c] = static_cast<std::uint8_t>(original[channels[c]]);
                        image.gray[index] = static_cast<std::uint8_t>((pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000);
                        ++repainted;
                    }
            };
            repaint(0, 45, 650, 240);   // turn card, "?" box, goal label and frame
            repaint(650, 85, 900, 170); // goal frame around Details, above the mood badge
            REQUIRE(repainted > 5000);

            ScreenshotReplayContext context({capture});
            context.frameOverride = image;
            context.nativeOcr = true;
            CareerScreenObserver observer(resources);
            auto const observation = observer.ObserveScreens(context, {}, true);
            INFO("Numeric OCR: " << context.numericOcrText);
            CHECK(observation.screenId == "career_main");
            CHECK(observation.turnsToGoal == 11);
            REQUIRE(observation.goalText.has_value());
            CHECK(observation.goalText->find("Junior Make Debut") != std::string::npos);

            ScreenshotReplayContext matchContext({capture});
            matchContext.frameOverride = image;
            REQUIRE(matchContext.CaptureScreen());
            CHECK(resources->MatchExecutionTask("career_main_goal_details", matchContext).found);
        }
    }

    SECTION("command row and goal details match at their Grand Masters positions")
    {
        for (auto const* task : {"career_main_goal_details", "career_main_action_training", "career_main_action_rest",
                 "career_main_action_recreation", "career_main_action_races"})
        {
            CAPTURE(task);
            ScreenshotReplayContext context({capture});
            REQUIRE(context.CaptureScreen());
            auto const match = resources->MatchExecutionTask(task, context);
            INFO("score=" << match.score << " at " << match.x << "," << match.y);
            CHECK(match.found);
        }
    }

    SECTION("the GM Underway header reads Grandmasters instead of Career")
    {
        // After SWBC the header and turn card change; Career Main is still Career Main.
        auto const underway = root / "testdata/hachimi/grand_masters/captures/turn/career_main_gm_underway_20261214.png";
        ScreenshotReplayContext context({underway});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        auto const observation = observer.ObserveScreens(context, {}, true);
        INFO("Numeric OCR: " << context.numericOcrText);
        CHECK(observation.screenId == "career_main");
        CHECK(observation.turnsToGoal == 5);
        REQUIRE(observation.goalText.has_value());
        CHECK(observation.goalText->find("Grandmasters") != std::string::npos);

        ScreenshotReplayContext transitionContext({underway});
        CareerScreenObserver transitionObserver(resources);
        CHECK(transitionObserver.ObserveTransition(transitionContext,
            CareerTransitionPolicy::WithTurnDestinations(CareerTransitionPolicy::FromObservation("training_result"))).screenId
            == "career_main");

        for (auto const* task : {"career_main_action_training", "career_main_action_rest", "career_main_action_recreation"})
        {
            CAPTURE(task);
            ScreenshotReplayContext matchContext({underway});
            REQUIRE(matchContext.CaptureScreen());
            CHECK(resources->MatchExecutionTask(task, matchContext).found);
        }
    }
}

TEST_CASE("Grand Concert main reads the shared four-button layout",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    // Same layout as Grand Masters with a purple shell; both use layouts/four_button_main.
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_concert/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const capture = root / "testdata/hachimi/grand_concert/captures/turn/career_main_20261214.png";

    ScreenshotReplayContext context({capture});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    auto const observation = observer.ObserveScreens(context, {}, true);
    INFO("Numeric OCR: " << context.numericOcrText);
    INFO("Diagnostics: " << context.diagnostics);
    CHECK(observation.screenId == "career_main");
    CHECK(observation.turnsToGoal == 11);
    REQUIRE(observation.goalText.has_value());
    CHECK(observation.goalText->find("Junior Make Debut") != std::string::npos);
    REQUIRE(observation.turnPositionText.has_value());
    CHECK(observation.turnPositionText->find("Pre-Debut") != std::string::npos);
    REQUIRE(observation.infirmaryEvidence.IsReliable());
    CHECK_FALSE(observation.infirmaryAvailable);

    for (auto const* task : {"career_main_goal_details", "career_main_action_training", "career_main_action_rest",
             "career_main_action_recreation", "career_main_action_races"})
    {
        CAPTURE(task);
        ScreenshotReplayContext matchContext({capture});
        REQUIRE(matchContext.CaptureScreen());
        auto const match = resources->MatchExecutionTask(task, matchContext);
        INFO("score=" << match.score << " at " << match.x << "," << match.y);
        CHECK(match.found);
    }
}

TEST_CASE("Trackblazer main reads URA top bar with shared four-button command row",
    "[CareerRuntime][Replay][ScenarioPatch][Climax]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/climax/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const capture = root / "testdata/hachimi/climax/captures/turn/career_main_20261224.png";

    ScreenshotReplayContext context({capture});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    auto const observation = observer.ObserveScreens(context, {}, true);
    INFO("Numeric OCR: " << context.numericOcrText);
    INFO("Diagnostics: " << context.diagnostics);
    CHECK(observation.screenId == "career_main");
    CHECK(observation.turnsToGoal == 11);
    REQUIRE(observation.goalText.has_value());
    CHECK(observation.goalText->find("Junior Make Debut") != std::string::npos);
    REQUIRE(observation.turnPositionText.has_value());
    CHECK(observation.turnPositionText->find("Pre-Debut") != std::string::npos);
    REQUIRE(observation.moodText.has_value());
    CHECK(*observation.moodText == "normal");
    REQUIRE(observation.infirmaryEvidence.IsReliable());
    CHECK_FALSE(observation.infirmaryAvailable);

    for (auto const* task : {"career_main_goal_details", "career_main_action_training", "career_main_action_rest",
             "career_main_action_recreation", "career_main_action_races"})
    {
        CAPTURE(task);
        ScreenshotReplayContext matchContext({capture});
        REQUIRE(matchContext.CaptureScreen());
        auto const match = resources->MatchExecutionTask(task, matchContext);
        INFO("score=" << match.score << " at " << match.x << "," << match.y);
        CHECK(match.found);
    }
}

TEST_CASE("Unity Cup main reads the moved top bar, the team race countdown and the URA command row",
    "[CareerRuntime][Replay][ScenarioPatch][Aoharu]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/aoharu/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const capture = root / "testdata/hachimi/aoharu/captures/turn/career_main_20261229.png";

    ScreenshotReplayContext context({capture});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    auto const observation = observer.ObserveScreens(context, {}, true);
    INFO("Numeric OCR: " << context.numericOcrText);
    INFO("Diagnostics: " << context.diagnostics);
    CHECK(observation.screenId == "career_main");
    CHECK(observation.turnsToGoal == 3);
    REQUIRE(observation.goalText.has_value());
    CHECK(observation.goalText->find("Junior Make Debut") != std::string::npos);
    REQUIRE(observation.turnPositionText.has_value());
    CHECK(observation.turnPositionText->find("Pre-Debut") != std::string::npos);
    REQUIRE(observation.moodText.has_value());
    CHECK(*observation.moodText == "great");
    REQUIRE(observation.infirmaryEvidence.IsReliable());
    CHECK_FALSE(observation.infirmaryAvailable);
    auto const teamRace = observation.scenarioValues.find("turns_to_team_race");
    REQUIRE(teamRace != observation.scenarioValues.end());
    REQUIRE(teamRace->second.IsReliable());
    CHECK(teamRace->second.Value() == 15);

    for (auto const* task : {"career_main_goal_details", "career_main_action_training", "career_main_action_rest",
             "career_main_action_recreation", "career_main_action_races"})
    {
        CAPTURE(task);
        ScreenshotReplayContext matchContext({capture});
        REQUIRE(matchContext.CaptureScreen());
        auto const match = resources->MatchExecutionTask(task, matchContext);
        INFO("score=" << match.score << " at " << match.x << "," << match.y);
        CHECK(match.found);
    }

    // The badge word is read without its arrow or the sky around the badge.
    for (auto const& [source, mood] : std::vector<std::pair<std::string, std::string>>{
             {"aoharu/captures/event/scenario_event_tutorial_choice_20261229.png", "good"},
             {"climax/captures/turn/career_main_20261224.png", "normal"}})
    {
        CAPTURE(source);
        auto image = UmaAssistant::Resources::WicImageDecoder::decode_file(capture);
        auto const badge = UmaAssistant::Resources::WicImageDecoder::decode_file(root / "testdata/hachimi" / source);
        for (int y = 175; y < 231; ++y)
            for (int x = 660; x < 813; ++x)
            {
                auto const index = static_cast<std::size_t>(y * image.width + x);
                image.gray[index] = badge.gray[index];
                std::copy_n(badge.rgba.begin() + static_cast<std::ptrdiff_t>(index * 4), 4,
                    image.rgba.begin() + static_cast<std::ptrdiff_t>(index * 4));
            }
        ScreenshotReplayContext moodContext({capture});
        moodContext.frameOverride = std::move(image);
        moodContext.nativeOcr = true;
        CareerScreenObserver moodObserver(resources);
        CHECK(moodObserver.ObserveScreens(moodContext, {"career_main"}).moodText == mood);
    }

    // "Unity Cup Begins at End of Turn" is zero turns away.
    {
        auto image = UmaAssistant::Resources::WicImageDecoder::decode_file(capture);
        auto const lateDec = UmaAssistant::Resources::WicImageDecoder::decode_file(
            root / "testdata/hachimi/aoharu/captures/event/scenario_event_round_one_victory_20261229.png");
        for (int y = 160; y < 234; ++y)
            for (int x = 15; x < 192; ++x)
            {
                auto const index = static_cast<std::size_t>(y * image.width + x);
                image.gray[index] = lateDec.gray[index];
                std::copy_n(lateDec.rgba.begin() + static_cast<std::ptrdiff_t>(index * 4), 4,
                    image.rgba.begin() + static_cast<std::ptrdiff_t>(index * 4));
            }
        ScreenshotReplayContext zeroContext({capture});
        zeroContext.frameOverride = std::move(image);
        zeroContext.nativeOcr = true;
        CareerScreenObserver zeroObserver(resources);
        auto const zero = zeroObserver.ObserveScreens(zeroContext, {"career_main"}, true);
        INFO("Diagnostics: " << zeroContext.diagnostics);
        auto const turns = zero.scenarioValues.find("turns_to_team_race");
        REQUIRE(turns != zero.scenarioValues.end());
        CHECK(turns->second.Value() == 0);
    }
}

TEST_CASE("Trackblazer TS Climax main reads shifted mood badge and single-digit countdown",
    "[CareerRuntime][Replay][ScenarioPatch][Climax][Mood]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/climax/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    struct ExpectedMain
    {
        const char* fixture;
        const char* mood;
        int turns;
    };
    for (auto const& expected : {
        ExpectedMain{"testdata/hachimi/climax/captures/turn/career_main_20261224.png", "normal", 11},
        ExpectedMain{"testdata/hachimi/climax/captures/turn/career_main_shop_unlocked_20261226.png", "great", 12},
        ExpectedMain{"testdata/hachimi/climax/captures/turn/career_main_result_pts_20261226.png", "great", 6},
        ExpectedMain{"testdata/hachimi/climax/captures/turn/ts_climax_main.png", "great", 1}})
    {
        CAPTURE(expected.fixture);
        ScreenshotReplayContext context({root / expected.fixture});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        auto const observation = observer.ObserveScreens(context, {"career_main"});
        INFO("Processed OCR: " << context.processedOcrText);
        INFO("Numeric OCR: " << context.numericOcrText);
        INFO("Diagnostics: " << context.diagnostics);
        REQUIRE(observation.screenId == "career_main");
        REQUIRE(observation.moodEvidence.IsReliable());
        CHECK(observation.moodEvidence.Value() == expected.mood);
        CHECK(observation.moodText == expected.mood);
        REQUIRE(observation.turnsToGoalEvidence.IsReliable());
        CHECK(observation.turnsToGoal == expected.turns);
    }
}

TEST_CASE("Grand Masters main scenario events are recognized by title and answer the authored option",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_masters/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());

    // A Main Scenario Event has choices but no Event Effects button.
    ScreenshotReplayContext context({root / "testdata/hachimi/grand_masters/captures/event/scenario_event_tutorial_choice_20261213.png"});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    auto const observation = observer.ObserveTransition(context, CareerTransitionPolicy::FromObservation("rest_confirmation"));
    INFO("Diagnostics: " << context.diagnostics);
    CHECK(observation.screenId == "event_choice");
    CHECK(observation.eventId == std::optional<std::string>{"gm_tutorial"});
    CHECK(observation.eventActionId == std::optional<std::string>{"event.choice_second"});

    ScreenshotReplayContext matchContext({root / "testdata/hachimi/grand_masters/captures/event/scenario_event_tutorial_choice_20261213.png"});
    REQUIRE(matchContext.CaptureScreen());
    auto const second = resources->MatchExecutionTask("event_choice_event_choice_second", matchContext);
    CHECK(second.found);
    CHECK(second.y > 1080);
    CHECK(second.y < 1150);
}

TEST_CASE("Grand Concert tutorial is recognized by title and skips the explanation",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_concert/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const capture = root / "testdata/hachimi/grand_concert/captures/event/scenario_event_tutorial_choice_20261214.png";

    // Same shape as Grand Masters: choices, no Event Effects button, scenario logo top left.
    ScreenshotReplayContext context({capture});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    auto const observation = observer.ObserveTransition(context, CareerTransitionPolicy::FromObservation("rest_confirmation"));
    INFO("Diagnostics: " << context.diagnostics);
    CHECK(observation.screenId == "event_choice");
    CHECK(observation.eventId == std::optional<std::string>{"gc_tutorial"});
    CHECK(observation.eventActionId == std::optional<std::string>{"event.choice_second"});

    ScreenshotReplayContext matchContext({capture});
    REQUIRE(matchContext.CaptureScreen());
    auto const second = resources->MatchExecutionTask("event_choice_event_choice_second", matchContext);
    CHECK(second.found);
    CHECK(second.y > 1080);
    CHECK(second.y < 1150);
}

TEST_CASE("Trackblazer tutorial is recognized by title and skips the explanation",
    "[CareerRuntime][Replay][ScenarioPatch][Climax]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/climax/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const capture = root / "testdata/hachimi/climax/captures/event/scenario_event_tutorial_choice_20261225.png";

    // Same shape as Grand Masters and Grand Concert: choices, no Event Effects button, scenario logo top left.
    ScreenshotReplayContext context({capture});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    auto const observation = observer.ObserveTransition(context, CareerTransitionPolicy::FromObservation("rest_confirmation"));
    INFO("Diagnostics: " << context.diagnostics);
    CHECK(observation.screenId == "event_choice");
    CHECK(observation.eventId == std::optional<std::string>{"climax_tutorial"});
    CHECK(observation.eventActionId == std::optional<std::string>{"event.choice_second"});

    ScreenshotReplayContext matchContext({capture});
    REQUIRE(matchContext.CaptureScreen());
    auto const second = resources->MatchExecutionTask("event_choice_event_choice_second", matchContext);
    CHECK(second.found);
    CHECK(second.y > 1080);
    CHECK(second.y < 1150);

    // Also verify the Trackblazer Main Scenario Event logo matches inside scenario_event's ROI.
    auto const* scenarioEvent = resources->FindScreen("scenario_event");
    REQUIRE(scenarioEvent != nullptr);
    REQUIRE_FALSE(scenarioEvent->templates.empty());
    auto const& logo = scenarioEvent->templates.front();
    auto const logoMatch = matchContext.MatchTemplateAdvanced(
        logo.path, logo.threshold, logo.roi, logo.algorithm, 900, 1600, {});
    INFO("logo score=" << logoMatch.score);
    CHECK(logoMatch.found);
}

TEST_CASE("Unity Cup tutorial is recognized by title and skips the explanation",
    "[CareerRuntime][Replay][ScenarioPatch][Aoharu]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/aoharu/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const capture = root / "testdata/hachimi/aoharu/captures/event/scenario_event_tutorial_choice_20261229.png";

    // Same shape as the other scenarios: choices, no Event Effects button, scenario logo top left.
    ScreenshotReplayContext context({capture});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    auto const observation = observer.ObserveTransition(context, CareerTransitionPolicy::FromObservation("rest_confirmation"));
    INFO("Diagnostics: " << context.diagnostics);
    CHECK(observation.screenId == "event_choice");
    CHECK(observation.eventId == std::optional<std::string>{"aoharu_tutorial"});
    CHECK(observation.eventActionId == std::optional<std::string>{"event.choice_second"});

    ScreenshotReplayContext matchContext({capture});
    REQUIRE(matchContext.CaptureScreen());
    auto const second = resources->MatchExecutionTask("event_choice_event_choice_second", matchContext);
    CHECK(second.found);
    CHECK(second.y > 1080);
    CHECK(second.y < 1150);

    // Also verify the Unity Cup Main Scenario Event logo matches inside scenario_event's ROI.
    auto const* scenarioEvent = resources->FindScreen("scenario_event");
    REQUIRE(scenarioEvent != nullptr);
    REQUIRE_FALSE(scenarioEvent->templates.empty());
    auto const& logo = scenarioEvent->templates.front();
    auto const logoMatch = matchContext.MatchTemplateAdvanced(
        logo.path, logo.threshold, logo.roi, logo.algorithm, 900, 1600, {});
    INFO("logo score=" << logoMatch.score);
    CHECK(logoMatch.found);
}

TEST_CASE("Unity Cup team race runs from its Race Day to the schedule",
    "[CareerRuntime][Replay][ScenarioPatch][Aoharu]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/aoharu/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const captures = root / "testdata/hachimi/aoharu/captures";
    auto const dir = captures / "team_race";
    auto const flag = [](const auto& observation, const std::string& name) {
        auto const found = observation.scenarioFlags.find(name);
        REQUIRE(found != observation.scenarioFlags.end());
        return found->second;
    };

    struct Step
    {
        const char* capture;
        const char* screen;
        std::vector<const char*> tasks;
    };
    // A resumed run compares every career screen and still finds the right one.
    for (auto const& step : std::vector<Step>{
             {"auto_fill_20261229.png", "aoharu_auto_fill", {"aoharu_auto_fill_close"}},
             {"race_day_20261229.png", "aoharu_team_race_day", {"aoharu_team_race_open"}},
             {"opponent_select_1_20261229.png", "aoharu_opponent_select", {"aoharu_team_race_select"}},
             {"opponent_select_2_20261229.png", "aoharu_opponent_select", {"aoharu_team_race_select"}},
             {"opponent_select_3_20261229.png", "aoharu_opponent_select", {"aoharu_team_race_select"}},
             {"confirm_1_20261229.png", "aoharu_team_race_confirm", {"aoharu_team_race_start", "aoharu_team_race_cancel"}},
             {"confirm_2_20261229.png", "aoharu_team_race_confirm", {"aoharu_team_race_start", "aoharu_team_race_cancel"}},
             {"confirm_3_20261229.png", "aoharu_team_race_confirm", {"aoharu_team_race_start", "aoharu_team_race_cancel"}},
             {"lineup_20261229.png", "aoharu_team_race_lineup", {"aoharu_team_race_results"}},
             {"finished_4_wins_20261229.png", "aoharu_team_race_finished", {"aoharu_team_race_finished_next"}},
             {"result_win_20261229.png", "aoharu_team_race_result", {"aoharu_team_race_result_next"}},
             {"schedule_20261229.png", "aoharu_team_race_schedule", {"aoharu_team_race_schedule_next"}}})
    {
        CAPTURE(step.capture);
        ScreenshotReplayContext context({dir / step.capture});
        CareerScreenObserver observer(resources);
        CHECK(observer.ObserveCareer(context).screenId == step.screen);
        for (auto const* task : step.tasks)
        {
            CAPTURE(task);
            ScreenshotReplayContext matchContext({dir / step.capture});
            REQUIRE(matchContext.CaptureScreen());
            auto const button = resources->MatchExecutionTask(task, matchContext);
            INFO("score=" << button.score << " at " << button.x << "," << button.y);
            CHECK(button.found);
        }
    }

    // Each action continues to the page that followed it on the device.
    auto const continuesTo = [&](const char* sourceScreen, const char* action, const std::filesystem::path& capture,
                                 const char* expected) {
        CAPTURE(sourceScreen, action);
        UmaAssistant::CareerDomain::CareerObservation source;
        source.screenId = sourceScreen;
        ScreenshotReplayContext context({capture, capture});
        UmaAssistant::Career::CareerActionExecutor executor(config, resources);
        auto const intent = UmaAssistant::CareerDomain::ActionIntent::MakeScenarioAction(action, "Unity Cup.");
        REQUIRE(executor.ConfirmCompletion(intent, source, context));
        auto const handoff = executor.TakeConfirmedObservation();
        REQUIRE(handoff);
        CHECK(handoff->screenId == expected);
    };
    continuesTo("scenario_event", "event.advance", dir / "race_day_20261229.png", "aoharu_team_race_day");
    // The first team race of a career opens behind the Auto-Fill notice.
    continuesTo("scenario_event", "event.advance", dir / "auto_fill_20261229.png", "aoharu_auto_fill");
    continuesTo("aoharu_auto_fill", "auto_fill.close", dir / "race_day_20261229.png", "aoharu_team_race_day");
    // Close is the only action, so the popup needs no scenario decision.
    {
        auto const* notice = resources->FindScreen("aoharu_auto_fill");
        REQUIRE(notice != nullptr);
        REQUIRE(notice->actions.size() == 1);
        CHECK(notice->actions.contains("auto_fill.close"));
    }
    // Career Complete has the same popup layout; neither may read as the other.
    for (auto const& [capture, screen] : std::vector<std::pair<const char*, const char*>>{
             {"career_complete_close.png", "career_complete_close"},
             {"career_complete_mumu_20261013.png", "career_complete"}})
    {
        CAPTURE(capture);
        ScreenshotReplayContext context({root / "testdata/hachimi/ura/captures/settlement" / capture});
        CareerScreenObserver observer(resources);
        CHECK(observer.ObserveCareer(context).screenId == screen);
    }
    continuesTo("aoharu_team_race_day", "team_race.open", dir / "opponent_select_1_20261229.png", "aoharu_opponent_select");
    continuesTo("aoharu_opponent_select", "team_race.opponent_2", dir / "opponent_select_2_20261229.png", "aoharu_opponent_select");
    continuesTo("aoharu_opponent_select", "team_race.select", dir / "confirm_1_20261229.png", "aoharu_team_race_confirm");
    continuesTo("aoharu_team_race_confirm", "team_race.cancel", dir / "opponent_select_1_20261229.png", "aoharu_opponent_select");
    continuesTo("aoharu_team_race_confirm", "team_race.start", dir / "lineup_20261229.png", "aoharu_team_race_lineup");
    continuesTo("aoharu_team_race_lineup", "team_race.results", dir / "finished_4_wins_20261229.png", "aoharu_team_race_finished");
    continuesTo("aoharu_team_race_finished", "team_race.next", dir / "result_win_20261229.png", "aoharu_team_race_result");
    continuesTo("aoharu_team_race_result", "team_race.next",
        captures / "event" / "scenario_event_round_one_victory_20261229.png", "scenario_event");
    continuesTo("scenario_event", "event.advance", dir / "schedule_20261229.png", "aoharu_team_race_schedule");

    // The playback between the line-up and the results is waited out.
    {
        ScreenshotReplayContext context({dir / "playback_20261229.png"});
        CareerScreenObserver observer(resources);
        CHECK(observer.ObserveCareer(context).screenId == "unknown");
    }

    auto const observe = [&](const std::string& capture, const char* screen) {
        ScreenshotReplayContext context({dir / capture});
        CareerScreenObserver observer(resources);
        auto observation = observer.ObserveScreens(context, {screen}, true);
        REQUIRE(observation.screenId == screen);
        return observation;
    };
    for (int selected = 1; selected <= 3; ++selected)
    {
        auto const observation = observe("opponent_select_" + std::to_string(selected) + "_20261229.png", "aoharu_opponent_select");
        for (int slot = 1; slot <= 3; ++slot)
        {
            CAPTURE(selected, slot);
            CHECK(flag(observation, "opponent_" + std::to_string(slot) + "_selected") == (slot == selected));
        }
    }
    // D: double circle, O: circle, X: cross.
    std::array<std::string, 3> const marks{"XDXXX", "OODDX", "DDDDD"};
    for (std::size_t team = 0; team < marks.size(); ++team)
    {
        auto const observation = observe("confirm_" + std::to_string(team + 1) + "_20261229.png", "aoharu_team_race_confirm");
        std::string read;
        for (auto const* discipline : {"sprint", "mile", "medium", "long", "dirt"})
        {
            const bool ring = flag(observation, std::string("mark_") + discipline + "_ring");
            const bool inner = flag(observation, std::string("mark_") + discipline + "_inner");
            read += !ring ? 'X' : inner ? 'D' : 'O';
        }
        CHECK(read == marks[team]);
    }
    auto const finished = observe("finished_4_wins_20261229.png", "aoharu_team_race_finished");
    for (int race = 1; race <= 5; ++race)
    {
        CAPTURE(race);
        CHECK(flag(finished, "race_" + std::to_string(race) + "_won") == (race != 3));
    }
}

TEST_CASE("Trackblazer Shop and Training Items screens are recognized and read",
    "[CareerRuntime][Replay][ScenarioPatch][Climax][Shop]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/climax/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const dir = root / "testdata/hachimi/climax/captures/shop";
    namespace Climax = UmaAssistant::CareerDomain::Climax;
    auto const observe = [&](const std::filesystem::path& capture) {
        ScreenshotReplayContext context({capture});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        auto observation = observer.ObserveScreens(context, {}, true);
        for (auto const& [key, value] : observation.scenarioTexts) UNSCOPED_INFO(key << "=" << value);
        for (auto const& [key, value] : observation.scenarioFlags) UNSCOPED_INFO(key << "=" << value);
        for (auto const& [key, value] : observation.scenarioValues)
            UNSCOPED_INFO(key << "=" << (value.HasValue() ? std::to_string(value.Value()) : "?"));
        UNSCOPED_INFO(context.diagnostics);
        return observation;
    };
    auto const matches = [&](const std::filesystem::path& capture, std::initializer_list<const char*> tasks) {
        for (auto const* task : tasks)
        {
            ScreenshotReplayContext context({capture});
            REQUIRE(context.CaptureScreen());
            auto const match = resources->MatchExecutionTask(task, context);
            INFO(capture << " " << task << " score=" << match.score << " at " << match.x << "," << match.y);
            CHECK(match.found);
        }
    };
    struct Row { std::string title; int price; bool checked = false; bool affordable = true; bool soldOut = false; };
    auto const checkShop = [&](const char* file, int coins, const std::vector<Row>& rows) {
        CAPTURE(file);
        auto observation = observe(dir / file);
        REQUIRE(observation.screenId == "climax_special_shop");
        auto const shop = Climax::ReadSpecialShop(observation);
        CHECK(shop.coins == std::optional<int>{coins});
        REQUIRE(shop.items.size() == rows.size());
        CHECK(observation.listRowPositions.size() == rows.size());
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            CAPTURE(i, rows[i].title);
            CHECK(shop.items[i].title == rows[i].title);
            CHECK(shop.items[i].soldOut == rows[i].soldOut);
            if (rows[i].soldOut) continue;
            CHECK(shop.items[i].price == std::optional<int>{rows[i].price});
            CHECK(shop.items[i].affordable == std::optional<bool>{rows[i].affordable});
            CHECK(observation.scenarioFlags["shop_item_" + std::to_string(i + 1) + "_checked"] == rows[i].checked);
        }
        matches(dir / file, {"climax_shop_back"});
    };

    SECTION("unlock notice")
    {
        auto const capture = dir / "shop_unlocked_20261226.png";
        CHECK(observe(capture).screenId == "climax_shop_notice");
        matches(capture, {"climax_shop_notice_open", "climax_shop_notice_cancel"});
    }
    SECTION("shop list at any scroll position")
    {
        checkShop("shop_list_top_20261226.png", 100,
            {{"Grilled Carrots", 40}, {"Yummy Cat Food", 10}, {"Stamina Manual", 15}});
        checkShop("shop_list_middle_20261226.png", 100,
            {{"Vita 20", 35}, {"Master Cleat Hammer", 40}, {"Motivating Megaphone", 55}});
        checkShop("shop_list_bottom_20261226.png", 100,
            {{"Vita 20", 35}, {"Master Cleat Hammer", 40}, {"Motivating Megaphone", 55}});
        checkShop("shop_list_selected_20261226.png", 5,
            {{"Grilled Carrots", 40, true}, {"Yummy Cat Food", 10, false, false}, {"Stamina Manual", 15, false, false}});
        checkShop("shop_list_purchased_20261226.png", 5,
            {{"Master Cleat Hammer", 40, false, false}, {"Grilled Carrots", 40, false, false, true}});
        matches(dir / "shop_list_selected_20261226.png", {"climax_shop_confirm"});
    }
    SECTION("purchase confirmation")
    {
        auto const capture = dir / "confirm_exchange_20261226.png";
        auto const observation = observe(capture);
        REQUIRE(observation.screenId == "climax_shop_confirmation");
        auto const items = Climax::ReadSpecialShop(observation).items;
        REQUIRE(items.size() == 2);
        CHECK(items[0].title == "Grilled Carrots");
        CHECK(items[1].title == "Motivating Megaphone");
        matches(capture, {"climax_shop_buy", "climax_shop_cancel"});
    }
    SECTION("exchange complete and the bag share their rows")
    {
        for (auto const* file : {"exchange_complete_20261226.png", "exchange_complete_selected_20261226.png"})
        {
            CAPTURE(file);
            auto const observation = observe(dir / file);
            REQUIRE(observation.screenId == "climax_exchange_complete");
            auto const bag = Climax::ReadItemBag(observation);
            REQUIRE(bag.items.size() == 2);
            CHECK(bag.items[0].title == "Grilled Carrots");
            CHECK(bag.items[0].quantity == 1);
            CHECK(bag.items[0].selected == (std::string(file).find("selected") != std::string::npos));
            CHECK(bag.items[1].title == "Motivating Megaphone");
            CHECK_FALSE(bag.items[1].selected);
            matches(dir / file, {"climax_items_close"});
        }
        matches(dir / "exchange_complete_selected_20261226.png", {"climax_items_confirm_use"});

        auto const observation = observe(dir / "training_items_20261226.png");
        REQUIRE(observation.screenId == "climax_items");
        auto const bag = Climax::ReadItemBag(observation);
        REQUIRE(bag.items.size() == 1);
        CHECK(bag.items[0].title == "Motivating Megaphone");
        CHECK_FALSE(bag.items[0].selected);
        matches(dir / "training_items_20261226.png", {"climax_items_close"});
    }
    SECTION("use confirmation and its animation")
    {
        auto const capture = dir / "confirm_use_20261226.png";
        CHECK(observe(capture).screenId == "climax_item_confirmation");
        matches(capture, {"climax_item_use", "climax_item_cancel"});
        CHECK(observe(dir / "item_use_animation_20261226.png").screenId == "unknown");
    }
    SECTION("Result Pts use the remaining count or the target minus earned points")
    {
        auto main = observe(root / "testdata/hachimi/climax/captures/turn/career_main_result_pts_20261226.png");
        REQUIRE(main.screenId == "career_main");
        CAPTURE(main.goalText, main.scenarioTexts);
        CHECK(main.turnsToGoal == 6);
        for (bool useProgress : {true, false})
        {
            if (!useProgress) main.scenarioTexts.erase("grade_points_left");
            UmaAssistant::CareerDomain::ClimaxScenarioModule module;
            UmaAssistant::CareerDomain::CareerState state;
            module.OnRunStart(state);
            module.OnObserve(state, main);
            CHECK(module.GradePointsRemaining() == 10);
            CHECK(state.observedGoalKind == "grade_points");
        }
    }
    SECTION("Result Pts left region starts clear of the star icon")
    {
        // The star's tip inside the region reads as a leading 1 on macOS 15 (50 pts as 150 pts).
        auto const& screens = resources->GetScreens();
        auto const main = std::find_if(screens.begin(), screens.end(),
            [](auto const& screen) { return screen.screenId == "career_main"; });
        REQUIRE(main != screens.end());
        auto const region = std::find_if(main->ocrRegions.begin(), main->ocrRegions.end(),
            [](auto const& item) { return item.semanticId == "scenario.text.grade_points_left"; });
        REQUIRE(region != main->ocrRegions.end());
        for (auto const* file : {"career_main_result_pts_20261226.png", "career_main_shop_unlocked_20261226.png"})
        {
            CAPTURE(file);
            ScreenshotReplayContext context({root / "testdata/hachimi/climax/captures/turn" / file});
            REQUIRE(context.CaptureScreen());
            auto const frame = context.GetCurrentFrame();
            REQUIRE(frame->width == 900);
            int inked = 0;
            for (int y = region->roi.y; y < region->roi.y + region->roi.height; ++y)
            {
                auto const* pixel = frame->rgbaPixels.data()
                    + (static_cast<std::size_t>(y) * frame->width + region->roi.x) * 4;
                if (*std::min_element(pixel, pixel + 3) < 235) ++inked;
            }
            CHECK(inked == 0);
        }
    }
    SECTION("Career Main shows the Shop, its coins and the held items")
    {
        auto const capture = root / "testdata/hachimi/climax/captures/turn/career_main_shop_unlocked_20261226.png";
        auto observation = observe(capture);
        REQUIRE(observation.screenId == "career_main");
        CHECK(observation.scenarioFlags["shop_available"]);
        CHECK(observation.scenarioFlags["items_badge"]);
        CHECK(observation.scenarioValues["shop_coins"].Value() == 5);
        CHECK(observation.turnsToGoal == 12);
        auto const progress = Climax::ParseGradePointsProgress(observation.scenarioTexts["grade_points_left"]);
        REQUIRE(progress.has_value());
        CHECK(progress->RemainingPoints() == 50);
        matches(capture, {"climax_main_shop", "climax_main_items"});

        // An active megaphone's icon does not disturb the page; the empty bag shows no badge.
        auto empty = observe(root / "testdata/hachimi/climax/captures/turn/career_main_megaphone_active_20261226.png");
        REQUIRE(empty.screenId == "career_main");
        CHECK(empty.scenarioFlags["shop_available"]);
        CHECK_FALSE(empty.scenarioFlags["items_badge"]);

        auto locked = observe(root / "testdata/hachimi/climax/captures/turn/career_main_20261224.png");
        CHECK_FALSE(locked.scenarioFlags["shop_available"]);
        CHECK_FALSE(locked.scenarioFlags["items_badge"]);
    }
    SECTION("a row action taps the row where the list stopped")
    {
        auto const capture = dir / "shop_list_bottom_20261226.png";
        auto const observation = observe(capture);
        ScreenshotReplayContext context({capture});
        context.acceptTaps = true;
        UmaAssistant::Career::CareerActionExecutor executor(resources);
        CHECK(executor.Execute(UmaAssistant::CareerDomain::ActionIntent::MakeScenarioAction("shop.item_3", "test"),
                  observation, context) == UmaAssistant::Career::ActionExecutionStatus::Success);
        REQUIRE_FALSE(context.taps.empty());
        CHECK(std::abs(context.taps.back().first - 765) <= 4);
        CHECK(std::abs(context.taps.back().second - 1088) <= 8);
    }
}

TEST_CASE("Grand Concert concert runs from its Concert day to the schedule popup",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_concert/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const dir = root / "testdata/hachimi/grand_concert/captures/concert";
    auto const day = dir / "concert_day_1st_20261215.png";
    auto const dayDialogue = dir / "concert_day_1st_dialogue_20261215.png";
    auto const confirmation = dir / "concert_confirmation_20261215.png";
    auto const playback = dir / "concert_playback_20261215.png";
    auto const result = dir / "concert_result_success_20261215.png";
    auto const endsEvent = dir / "scenario_event_first_concert_ends_20261215.png";
    auto const schedule = dir / "concert_schedule_20261215.png";
    auto const supportersEvent = dir / "scenario_event_new_supporters_20261215.png";
    auto const nextEvent = dir / "after_concert_new_years_choice_20261215.png";
    auto const turn = CareerTransitionPolicy::WithTurnDestinations(CareerTransitionPolicy::FromObservation("training_result"));

    auto const observe = [&](const std::filesystem::path& capture) {
        ScreenshotReplayContext context({capture});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        return observer.ObserveTransition(context, turn);
    };
    auto const matches = [&](const std::filesystem::path& capture, const char* task) {
        ScreenshotReplayContext context({capture});
        REQUIRE(context.CaptureScreen());
        auto const match = resources->MatchExecutionTask(task, context);
        INFO(task << " score=" << match.score << " at " << match.x << "," << match.y);
        return match.found;
    };
    auto const continuesTo = [&](const UmaAssistant::CareerDomain::CareerObservation& source,
                                 const std::filesystem::path& capture, const char* expected) {
        ScreenshotReplayContext context({capture, capture});
        context.nativeOcr = true;
        UmaAssistant::Career::CareerActionExecutor executor(config, resources);
        auto const intent = UmaAssistant::CareerDomain::ActionIntent::MakeAdvance("Advance the concert.");
        REQUIRE(executor.ConfirmCompletion(intent, source, context));
        auto const handoff = executor.TakeConfirmedObservation();
        REQUIRE(handoff);
        CHECK(handoff->screenId == expected);
    };

    // The Concert day appears where Career Main was expected after the Late Dec turn,
    // with or without a dialogue bubble. Lessons are not bought here.
    // The final Grand Concert day relabels and animates the concert button; its stage icon is unchanged.
    auto const grandDay = dir / "grand_concert_day_20261215.png";
    for (auto const& capture : {day, dayDialogue, grandDay})
    {
        CAPTURE(capture);
        auto const observation = observe(capture);
        REQUIRE(observation.screenId == "grand_concert_concert_day");
        CHECK(matches(capture, "grand_concert_concert_open"));
    }
    continuesTo(observe(day), confirmation, "grand_concert_concert_confirmation");

    auto const confirmObservation = observe(confirmation);
    REQUIRE(confirmObservation.screenId == "grand_concert_concert_confirmation");
    CHECK(matches(confirmation, "grand_concert_concert_start"));
    CHECK_FALSE(confirmObservation.scenarioFlags.at("skip_cutscene_unchecked"));
    // The Grand Concert adds a "Skip the Grand Concert cutscene" checkbox (unticked here)
    // and moves the prompt down; Start stays put.
    auto const grandConfirmation = dir / "grand_concert_confirmation_20261215.png";
    auto const grandConfirm = observe(grandConfirmation);
    REQUIRE(grandConfirm.screenId == "grand_concert_concert_confirmation");
    CHECK(grandConfirm.scenarioFlags.at("skip_cutscene_unchecked"));
    CHECK(matches(grandConfirmation, "grand_concert_concert_start"));
    {
        UmaAssistant::CareerDomain::GrandConcertScenarioModule module;
        UmaAssistant::CareerDomain::CareerState state;
        CHECK(module.GetScreenIntent(state, grandConfirm)->customActionName == "concert.skip_cutscene_start");
        CHECK(module.GetScreenIntent(state, confirmObservation)->customActionName == "concert.start");
    }
    {
        // Tick the box, then Start, as one action.
        ScreenshotReplayContext context({grandConfirmation, grandConfirmation, grandConfirmation});
        context.acceptTaps = true;
        UmaAssistant::Career::CareerActionExecutor executor(config, resources);
        CHECK(executor.ExecuteAction("grand_concert_concert_confirmation", "concert.skip_cutscene_start", context)
            == UmaAssistant::Career::ActionExecutionStatus::Success);
        INFO(context.diagnostics);
        REQUIRE(context.taps.size() == 2);
        CHECK(context.taps[0].first > 190);
        CHECK(context.taps[0].first < 245);
        CHECK(context.taps[0].second > 960);
        CHECK(context.taps[0].second < 1015);
        CHECK(context.taps[1].first > 520); // Start
        CHECK(context.taps[1].second > 1095);
    }
    continuesTo(confirmObservation, playback, "grand_concert_concert_playback");

    auto const playbackObservation = observe(playback);
    REQUIRE(playbackObservation.screenId == "grand_concert_concert_playback");
    CHECK(matches(playback, "grand_concert_concert_skip"));
    continuesTo(playbackObservation, result, "grand_concert_concert_result");

    auto const resultObservation = observe(result);
    REQUIRE(resultObservation.screenId == "grand_concert_concert_result");
    CHECK(matches(result, "grand_concert_concert_next"));

    // The rating title changes (SUCCESS, GREAT SUCCESS); the frame and Next do not.
    auto const greatSuccess = dir / "concert_result_great_success_20261215.png";
    CHECK(observe(greatSuccess).screenId == "grand_concert_concert_result");
    CHECK(matches(greatSuccess, "grand_concert_concert_next"));
    // The music notes float, so a later SUCCESS frame has them elsewhere; the microphone stays put.
    auto const notesMoved = dir / "concert_result_success_notes_moved_20261215.png";
    CHECK(observe(notesMoved).screenId == "grand_concert_concert_result");
    continuesTo(playbackObservation, notesMoved, "grand_concert_concert_result");
    // A missed playback frame must not strand the Start tap.
    continuesTo(confirmObservation, greatSuccess, "grand_concert_concert_result");
    // GOAL COMPLETE! uses the same green frame and Next; it must stay the base screen.
    auto const goalComplete = root / "testdata/hachimi/ura/captures/playthrough/ura/ura_finale_entry_boundary.png";
    {
        ScreenshotReplayContext context({goalComplete});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        auto const ids = std::vector<std::string>{"grand_concert_concert_result", "goal_objective_complete"};
        CHECK(observer.ObserveScreens(context, ids, true).screenId == "goal_objective_complete");
    }
    continuesTo(resultObservation, endsEvent, "scenario_event");

    // Both post-concert Main Scenario Events have no choices and advance by themselves.
    CHECK(observe(endsEvent).screenId == "scenario_event");
    CHECK(observe(supportersEvent).screenId == "scenario_event");

    auto const scheduleObservation = observe(schedule);
    REQUIRE(scheduleObservation.screenId == "grand_concert_concert_schedule");
    CHECK(matches(schedule, "grand_concert_concert_next"));
    continuesTo(scheduleObservation, supportersEvent, "scenario_event");

    // The normal event after the concert is still the base event with Effects.
    CHECK(observe(nextEvent).screenId == "event_choice");

    // Next turn, a "Concert bonuses updated!" popup covers Career Main; Close dismisses it.
    auto const bonuses = dir / "bonuses_updated_20261215.png";
    auto const main = root / "testdata/hachimi/grand_concert/captures/turn/career_main_lessons_unlocked_20261215.png";
    auto const bonusesObservation = observe(bonuses);
    REQUIRE(bonusesObservation.screenId == "grand_concert_bonuses_updated");
    CHECK(matches(bonuses, "grand_concert_bonuses_updated_close"));
    continuesTo(bonusesObservation, main, "career_main");
}

TEST_CASE("Grand Concert skills page taken over from a Concert day returns there",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    // Live run: takeover on the skills page opened from the 4th Concert day; Back
    // returned to the Concert day, which the Race Day-only recovery rejected.
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_concert/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    auto const day = root / "testdata/hachimi/grand_concert/captures/concert/concert_day_4th_scheduled_20261215.png";
    UmaAssistant::CareerDomain::CareerObservation source;
    source.screenId = "career_skills";
    ScreenshotReplayContext context({day, day});
    context.nativeOcr = true;
    UmaAssistant::Career::CareerActionExecutor executor(config, resources);
    auto const intent = UmaAssistant::CareerDomain::ActionIntent::MakeAdvance("Recover the skills page.");
    REQUIRE(executor.ConfirmCompletion(intent, source, context));
    auto const handoff = executor.TakeConfirmedObservation();
    REQUIRE(handoff);
    CHECK(handoff->screenId == "grand_concert_concert_day");
}

TEST_CASE("Grand Concert main still reads after Lessons replace the scenario button",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_concert/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const capture = root / "testdata/hachimi/grand_concert/captures/turn/career_main_lessons_unlocked_20261215.png";

    ScreenshotReplayContext context({capture});
    context.nativeOcr = true;
    CareerScreenObserver observer(resources);
    auto const observation = observer.ObserveScreens(context, {"career_main"}, true);
    INFO("Diagnostics: " << context.diagnostics);
    CHECK(observation.screenId == "career_main");
    CHECK(observation.turnsToGoal == 8);
    REQUIRE(observation.goalText.has_value());
    CHECK(observation.goalText->find("NHK Mile") != std::string::npos);

    for (auto const* task : {"career_main_goal_details", "career_main_action_training", "career_main_action_rest",
             "career_main_action_recreation", "career_main_action_races"})
    {
        CAPTURE(task);
        ScreenshotReplayContext matchContext({capture});
        REQUIRE(matchContext.CaptureScreen());
        auto const match = resources->MatchExecutionTask(task, matchContext);
        INFO("score=" << match.score << " at " << match.x << "," << match.y);
        CHECK(match.found);
    }
}

TEST_CASE("Grand Concert Lessons screens are recognized and the shop is read",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_concert/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const dir = root / "testdata/hachimi/grand_concert/captures/lesson";
    auto const turn = CareerTransitionPolicy::WithTurnDestinations(CareerTransitionPolicy::FromObservation("training_result"));
    auto const observe = [&](const std::filesystem::path& capture,
                             const UmaAssistant::Career::CareerTransitionContext& transition) {
        ScreenshotReplayContext context({capture});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        return observer.ObserveTransition(context, transition);
    };
    auto const matches = [&](const std::filesystem::path& capture, const std::string& task) {
        ScreenshotReplayContext context({capture});
        REQUIRE(context.CaptureScreen());
        auto const match = resources->MatchExecutionTask(task, context);
        INFO(task << " score=" << match.score << " at " << match.x << "," << match.y);
        return match.found;
    };
    auto const dump = [](const UmaAssistant::CareerDomain::CareerObservation& observation) {
        std::string text;
        for (auto const& [key, value] : observation.scenarioTexts) text += key + "=" + value + "; ";
        for (auto const& [key, value] : observation.scenarioFlags) text += key + "=" + (value ? "1" : "0") + "; ";
        for (auto const& [key, value] : observation.scenarioValues)
            text += key + "=" + (value.HasValue() ? std::to_string(value.Value()) : "?") + "; ";
        return text;
    };

    SECTION("Career Main shows the Lessons button, with or without a scheduled song")
    {
        for (auto const& capture : {dir / "career_main_song_scheduled_20261215.png",
                 root / "testdata/hachimi/grand_concert/captures/turn/career_main_lessons_unlocked_20261215.png"})
        {
            CAPTURE(capture);
            auto const observation = observe(capture, turn);
            INFO(dump(observation));
            REQUIRE(observation.screenId == "career_main");
            CHECK(observation.scenarioFlags.at("lessons_button"));
            CHECK(observation.scenarioFlags.at("lessons_badge"));
            CHECK(matches(capture, "grand_concert_main_lessons"));
        }
        // "17 more" over Passion while the scheduled song is short.
        CHECK(observe(dir / "career_main_song_scheduled_20261215.png", turn).scenarioFlags.at("points_short"));
        CHECK_FALSE(observe(root / "testdata/hachimi/grand_concert/captures/turn/career_main_lessons_unlocked_20261215.png", turn)
                        .scenarioFlags.at("points_short"));
        // Before turn 5 the button is a "?".
        auto early = observe(root / "testdata/hachimi/grand_concert/captures/turn/career_main_20261214.png", turn);
        REQUIRE(early.screenId == "career_main");
        CHECK_FALSE(early.scenarioFlags["lessons_button"]);
        CHECK_FALSE(early.scenarioFlags["lessons_badge"]);
        // The Concert day's Lessons button shows the same badge, also behind a dialogue bubble.
        for (auto const* file : {"concert_day_1st_20261215.png", "concert_day_1st_dialogue_20261215.png"})
        {
            auto day = observe(root / "testdata/hachimi/grand_concert/captures/concert" / file, turn);
            REQUIRE(day.screenId == "grand_concert_concert_day");
            CHECK(day.scenarioFlags["lessons_badge"]);
        }
    }

    SECTION("the technique shop")
    {
        auto const capture = dir / "lessons_techniques_20261215.png";
        auto const observation = observe(capture, turn);
        INFO(dump(observation));
        REQUIRE(observation.screenId == "grand_concert_lessons");
        auto const shop = UmaAssistant::CareerDomain::GrandConcert::ReadLessonShop(observation);
        REQUIRE(shop.points.has_value());
        CHECK(*shop.points == UmaAssistant::CareerDomain::GrandConcert::PerformancePoints{142, 10, 23, 37, 25});
        REQUIRE(shop.cards.size() == 3);
        CHECK(shop.cards[0].title.find("Group Lesson Basics") != std::string::npos);
        CHECK_FALSE(shop.cards[0].song);
        CHECK(shop.cards[1].effect.find("Speed") != std::string::npos);
        CHECK(shop.cards[2].effect.find("Energy") != std::string::npos);
        for (auto const& card : shop.cards)
        {
            CAPTURE(card.title);
            CHECK(card.learnable == std::optional<bool>{true});
        }
        UmaAssistant::CareerDomain::GrandConcert::LessonContext context;
        context.energy = 80;
        CHECK(UmaAssistant::CareerDomain::GrandConcert::DecideLesson(shop, context).slot == std::optional<int>{2});
        for (auto const* task : {"grand_concert_lessons_back"})
            CHECK(matches(capture, task));
    }

    SECTION("the song shop with a scheduled song")
    {
        auto const observation = observe(dir / "lessons_songs_scheduled_20261215.png", turn);
        INFO(dump(observation));
        REQUIRE(observation.screenId == "grand_concert_lessons");
        auto const shop = UmaAssistant::CareerDomain::GrandConcert::ReadLessonShop(observation);
        REQUIRE(shop.points.has_value());
        CHECK(*shop.points == UmaAssistant::CareerDomain::GrandConcert::PerformancePoints{142, 4, 33, 47, 35});
        REQUIRE(shop.cards.size() == 3);
        for (auto const& card : shop.cards)
        {
            CAPTURE(card.title);
            CHECK(card.song);
        }
        // Only the first song is affordable.
        CHECK(shop.cards[0].learnable == std::optional<bool>{true});
        CHECK(shop.cards[1].learnable == std::optional<bool>{false});
        CHECK(shop.cards[2].learnable == std::optional<bool>{false});
        CHECK(UmaAssistant::CareerDomain::GrandConcert::ClassifySong(shop.cards[2].title)
            == UmaAssistant::CareerDomain::GrandConcert::SongTier::High);
        // Passion is short for the High song, already scheduled: save points, learn nothing.
        CHECK(shop.cards[2].scheduled);
        CHECK_FALSE(UmaAssistant::CareerDomain::GrandConcert::DecideLesson(shop, {}).slot.has_value());

        // Before it was scheduled: schedule it.
        auto const unscheduled = observe(dir / "lessons_songs_unscheduled_20261215.png", turn);
        REQUIRE(unscheduled.screenId == "grand_concert_lessons");
        auto const fresh = UmaAssistant::CareerDomain::GrandConcert::ReadLessonShop(unscheduled);
        REQUIRE(fresh.cards.size() == 3);
        CHECK_FALSE(fresh.cards[2].scheduled);
        auto const decision = UmaAssistant::CareerDomain::GrandConcert::DecideLesson(fresh, {});
        CHECK(decision.slot == std::optional<int>{3});
        CHECK(decision.schedule);
    }

    SECTION("each lesson action has a transition to its next screen")
    {
        auto const continuesTo = [&](const char* sourceScreen, const std::filesystem::path& capture,
                                     const char* action, const char* expected) {
            CAPTURE(sourceScreen, action);
            UmaAssistant::CareerDomain::CareerObservation source;
            source.screenId = sourceScreen;
            ScreenshotReplayContext context({capture, capture});
            context.nativeOcr = true;
            UmaAssistant::Career::CareerActionExecutor executor(config, resources);
            auto const intent = UmaAssistant::CareerDomain::ActionIntent::MakeScenarioAction(action, "test");
            REQUIRE(executor.ConfirmCompletion(intent, source, context));
            auto const handoff = executor.TakeConfirmedObservation();
            REQUIRE(handoff);
            CHECK(handoff->screenId == expected);
        };
        auto const shop = dir / "lessons_techniques_20261215.png";
        auto const main = dir / "career_main_song_scheduled_20261215.png";
        continuesTo("career_main", shop, "action.lessons", "grand_concert_lessons");
        continuesTo("grand_concert_concert_day", shop, "concert.lessons", "grand_concert_lessons");
        continuesTo("grand_concert_lessons", main, "lessons.back", "career_main");
        continuesTo("grand_concert_lessons", dir / "lesson_song_confirmation_20261215.png", "lessons.card_1",
            "grand_concert_lesson_confirmation");
        continuesTo("grand_concert_lessons", dir / "lesson_schedule_20261215.png", "lessons.card_2",
            "grand_concert_lesson_schedule");
        continuesTo("grand_concert_lesson_confirmation", shop, "lesson.learn", "grand_concert_lessons");
        // Learning another song over a scheduled one asks first.
        auto const dropScheduled = dir / "lesson_drop_scheduled_warning_20261215.png";
        continuesTo("grand_concert_lesson_confirmation", dropScheduled, "lesson.learn",
            "grand_concert_lesson_drop_scheduled");
        CHECK(matches(dropScheduled, "grand_concert_lesson_drop_scheduled_ok"));
        CHECK(matches(dropScheduled, "grand_concert_lesson_drop_scheduled_cancel"));
        CHECK_FALSE(matches(dir / "lesson_song_confirmation_20261215.png", "grand_concert_lesson_drop_scheduled_ok"));
        continuesTo("grand_concert_lesson_drop_scheduled", shop, "lesson_drop_scheduled.ok", "grand_concert_lessons");
        continuesTo("grand_concert_lesson_schedule", shop, "lesson.cancel", "grand_concert_lessons");
        continuesTo("grand_concert_lesson_schedule", dir / "lesson_scheduling_complete_20261215.png", "lesson.schedule",
            "grand_concert_lesson_notice");
        continuesTo("grand_concert_lesson_notice", dir / "lessons_songs_scheduled_20261215.png", "lesson_notice.close",
            "grand_concert_lessons");
        // After any turn action, a scheduled song that became affordable is announced over Career Main.
        auto const notification = dir / "schedule_notification_20261215.png";
        CHECK(observe(notification, turn).screenId == "grand_concert_schedule_notification");
        CHECK(matches(notification, "grand_concert_schedule_notification_to_lessons"));
        continuesTo("grand_concert_schedule_notification", shop, "schedule_notification.to_lessons", "grand_concert_lessons");
        continuesTo("grand_concert_lessons", root / "testdata/hachimi/grand_concert/captures/concert/concert_day_1st_20261215.png",
            "lessons.back", "grand_concert_concert_day");
    }

    SECTION("the dialogs a card opens")
    {
        auto const shop = CareerTransitionPolicy::WithTurnDestinations(CareerTransitionPolicy::FromObservation("training_result"));
        auto withShop = shop;
        withShop.candidates.push_back("grand_concert_lessons");
        auto const confirm = observe(dir / "lesson_song_confirmation_20261215.png", withShop);
        INFO(dump(confirm));
        REQUIRE(confirm.screenId == "grand_concert_lesson_confirmation");
        CHECK(confirm.scenarioTexts.at("lesson_title").find("Hey, Guess What") != std::string::npos);
        CHECK(matches(dir / "lesson_song_confirmation_20261215.png", "grand_concert_lesson_learn"));
        CHECK(matches(dir / "lesson_song_confirmation_20261215.png", "grand_concert_lesson_cancel"));

        for (auto const& [file, removing] : {std::pair{"lesson_schedule_20261215.png", false},
                 std::pair{"lesson_cancel_scheduling_20261215.png", true}})
        {
            CAPTURE(file);
            auto const capture = dir / file;
            auto observation = observe(capture, withShop);
            REQUIRE(observation.screenId == "grand_concert_lesson_schedule");
            CHECK(matches(capture, "grand_concert_lesson_cancel"));
            CHECK((observation.scenarioTexts["lesson_prompt"].find("emove") != std::string::npos) == removing);
            CHECK(matches(capture, "grand_concert_lesson_schedule") == !removing);
        }
        for (auto const* file : {"lesson_scheduling_complete_20261215.png", "lesson_schedule_canceled_20261215.png"})
        {
            CAPTURE(file);
            auto withSchedule = withShop;
            withSchedule.candidates.push_back("grand_concert_lesson_schedule");
            CHECK(observe(dir / file, withSchedule).screenId == "grand_concert_lesson_notice");
            CHECK(matches(dir / file, "grand_concert_lesson_notice_close"));
        }
    }
}

TEST_CASE("Grand Concert Skills Learned dialog matches the shared skill catalog",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_concert/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    auto const capture = root / "testdata/hachimi/grand_concert/captures/skill/skills_learned_20261215.png";
    for (auto const* asset : {"career.skill.learned.title", "career.skill.learned.close"})
    {
        CAPTURE(asset);
        auto const* definition = resources->FindAsset(asset);
        REQUIRE(definition != nullptr);
        auto const* region = resources->FindRegion(asset);
        REQUIRE(region != nullptr);
        auto const roiJson = region->at("roi");
        TaskRoi roi{roiJson[0].get<int>(), roiJson[1].get<int>(), roiJson[2].get<int>(), roiJson[3].get<int>()};
        ScreenshotReplayContext context({capture});
        REQUIRE(context.CaptureScreen());
        auto const match = context.MatchTemplateAdvanced(definition->path, definition->threshold, roi,
            "MatchTemplateColor", 900, 1600, {});
        INFO("score=" << match.score);
        CHECK(match.found);
    }
}

TEST_CASE("Grand Masters Wisdom Acquired popup interrupts the turn and confirms",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_masters/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const capture = root / "testdata/hachimi/grand_masters/captures/turn/wisdom_acquired_20261213.png";

    // It appears where Career Main was expected, e.g. after a training result.
    ScreenshotReplayContext context({capture});
    CareerScreenObserver observer(resources);
    auto const observation = observer.ObserveTransition(context,
        CareerTransitionPolicy::WithTurnDestinations(CareerTransitionPolicy::FromObservation("training_result")));
    CHECK(observation.screenId == "grand_masters_wisdom_acquired");
    CHECK(observation.screenKind == UmaAssistant::CareerDomain::CareerScreenKind::ConfirmationDialog);

    ScreenshotReplayContext matchContext({capture});
    REQUIRE(matchContext.CaptureScreen());
    CHECK(resources->MatchExecutionTask("grand_masters_wisdom_confirm", matchContext).found);

    // Career Main is still Career Main with the popup among the candidates.
    auto const main = root / "testdata/hachimi/grand_masters/captures/turn/career_main_predebut_20261213.png";
    ScreenshotReplayContext mainContext({main});
    CareerScreenObserver mainObserver(resources);
    CHECK(mainObserver.ObserveTransition(mainContext,
        CareerTransitionPolicy::WithTurnDestinations(CareerTransitionPolicy::FromObservation("training_result"))).screenId
        == "career_main");

    // After Confirm the popup has no URA contract; it continues to the turn.
    ScreenshotReplayContext confirmContext({main, main});
    UmaAssistant::Career::CareerActionExecutor executor(config, resources);
    auto const intent = UmaAssistant::CareerDomain::ActionIntent::MakeAdvance("Absorb the acquired Wisdom.");
    REQUIRE(executor.ConfirmCompletion(intent, observation, confirmContext));
    auto const handoff = executor.TakeConfirmedObservation();
    REQUIRE(handoff);
    CHECK(handoff->screenId == "career_main");
}

TEST_CASE("Grand Masters Insight Tree absorbs Wisdom and closes back to Career Main",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_masters/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const captures = root / "testdata/hachimi/grand_masters/captures/turn";
    auto const turn = CareerTransitionPolicy::WithTurnDestinations(CareerTransitionPolicy::FromObservation("training_result"));

    // Each state of the chain is its own interrupt screen with one action.
    struct Step { const char* capture; const char* screen; const char* task; };
    for (auto const& step : std::vector<Step>{
             {"wisdom_acquired_20261213.png", "grand_masters_wisdom_acquired", "grand_masters_wisdom_confirm"},
             {"insight_tree_learnable_20261213.png", "grand_masters_insight_tree_learnable", "grand_masters_tree_absorb"},
             {"insight_tree_absorb_confirmation_20261213.png", "grand_masters_absorb_confirmation", "grand_masters_absorb_confirm"},
             {"insight_tree_connecting_20261213.png", "grand_masters_connecting", nullptr},
             {"insight_tree_active_20261213.png", "grand_masters_insight_tree", "grand_masters_tree_close"},
             {"career_main_after_absorb_20261213.png", "career_main", nullptr}})
    {
        CAPTURE(step.capture);
        ScreenshotReplayContext context({captures / step.capture});
        CareerScreenObserver observer(resources);
        CHECK(observer.ObserveTransition(context, turn).screenId == step.screen);
        if (!step.task) continue;
        ScreenshotReplayContext matchContext({captures / step.capture});
        REQUIRE(matchContext.CaptureScreen());
        auto const button = resources->MatchExecutionTask(step.task, matchContext);
        INFO("score=" << button.score);
        CHECK(button.found);
    }

    // The disabled Absorb on the absorbed tree is never tapped.
    ScreenshotReplayContext active({captures / "insight_tree_active_20261213.png"});
    REQUIRE(active.CaptureScreen());
    CHECK_FALSE(resources->MatchExecutionTask("grand_masters_tree_absorb", active).found);
}

TEST_CASE("Grand Masters reads Insight Levels, the wisdom's goddess and a lost year-end race",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_masters/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const observe = [&](const char* capture, const char* screen) {
        ScreenshotReplayContext context({root / capture});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        auto observation = observer.ObserveScreens(context, {screen}, true);
        CHECK(observation.screenId == screen);
        return observation;
    };

    using UmaAssistant::CareerDomain::GrandMasters::Goddess;
    UmaAssistant::CareerDomain::GrandMastersScenarioModule module;
    module.Initialize({});
    UmaAssistant::CareerDomain::CareerState state;
    module.OnRunStart(state, true);

    auto const learnable = observe("testdata/hachimi/grand_masters/captures/turn/insight_tree_learnable_20261213.png",
        "grand_masters_insight_tree_learnable");
    module.OnObserve(state, learnable);
    CHECK(module.PendingWisdom() == Goddess::Godolphin);
    CHECK(module.Levels().Of(Goddess::Darley) == 0);
    CHECK(module.Levels().Of(Goddess::Godolphin) == 0);
    CHECK(module.Levels().Of(Goddess::Byerley) == 0);

    // Read without counting the absorption, so only the plate can raise it.
    auto const absorbed = observe("testdata/hachimi/grand_masters/captures/turn/insight_tree_active_20261213.png",
        "grand_masters_insight_tree");
    module.OnObserve(state, absorbed);
    CHECK(module.Levels().Of(Goddess::Godolphin) == 1);
    CHECK(module.Levels().Of(Goddess::Darley) == 0);

    // A lost race enables Try Again; after a win it is grey.
    CHECK_FALSE(observe("testdata/hachimi/grand_masters/captures/race/growth_race_result_1st_20261213.png",
        "grand_masters_year_end_race_result")
        .scenarioFlags.at("year_end_race_lost"));
    CHECK(observe("testdata/hachimi/grand_masters/captures/race/wbc_result_2nd_20261213.png",
        "grand_masters_year_end_race_result")
        .scenarioFlags.at("year_end_race_lost"));
}

TEST_CASE("Four-button scenarios find the moved Race Day banner, Race and Skills buttons",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    std::pair<char const*, char const*> const scenarios[] = {
        {"hachimi/grand_masters/manifest.json", "testdata/hachimi/grand_masters/captures/race/race_day_debut_20261213.png"},
        {"hachimi/grand_concert/manifest.json", "testdata/hachimi/grand_concert/captures/race/race_day_debut_20261215.png"},
        {"hachimi/climax/manifest.json", "testdata/hachimi/climax/captures/race/race_day_debut_20261225.png"},
    };
    for (auto const& [manifest, file] : scenarios)
    {
        CAPTURE(manifest);
        CareerRuntimeConfig config;
        config.resourceDirectory = root / "resource";
        config.manifestPath = manifest;
        auto resources = std::make_shared<CareerVisualResources>(config);
        CAPTURE(resources->GetLoadDiagnostics());
        REQUIRE(resources->IsReady());
        auto const capture = root / file;

        // Three buttons (Skills / Race! / Tree or Lessons) move the URA two-button layout left.
        ScreenshotReplayContext context({capture});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        auto const observation = observer.ObserveTransition(context,
            CareerTransitionPolicy::WithTurnDestinations(CareerTransitionPolicy::FromObservation("training_result")));
        CHECK(observation.screenId == "race_day");

        // The goal title starts left of the URA region; the full read keeps its first word.
        ScreenshotReplayContext detailContext({capture});
        detailContext.nativeOcr = true;
        CareerScreenObserver detailObserver(resources);
        auto const details = detailObserver.ObserveScreens(detailContext, {"race_day"}, true);
        CHECK(details.screenId == "race_day");
        REQUIRE(details.goalText.has_value());
        CHECK(details.goalText->find("Run in Junior Make Debut") != std::string::npos);

        for (auto const* task : {"race_day_race_open_list", "race_day_skills_open"})
        {
            CAPTURE(task);
            ScreenshotReplayContext matchContext({capture});
            REQUIRE(matchContext.CaptureScreen());
            auto const match = resources->MatchExecutionTask(task, matchContext);
            INFO("score=" << match.score << " at " << match.x);
            CHECK(match.found);
        }
    }
}

TEST_CASE("Grand Masters reads the turns left until its year-end race",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_masters/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const read = [&](const std::filesystem::path& capture, const char* screen,
                          std::optional<GrayImage> frame = std::nullopt) {
        ScreenshotReplayContext context({capture});
        context.nativeOcr = true;
        context.frameOverride = std::move(frame);
        CareerScreenObserver observer(resources);
        auto const observation = observer.ObserveScreens(context, {screen}, true);
        CHECK(observation.screenId == screen);
        auto const found = observation.scenarioValues.find("turns_to_year_end_race");
        return found == observation.scenarioValues.end() || !found->second.IsReliable()
            ? std::optional<int>{} : std::optional<int>{found->second.Value()};
    };

    SECTION("a number below the turn card")
    {
        CHECK(read(root / "testdata/hachimi/grand_masters/captures/turn/career_main_after_absorb_20261213.png", "career_main") == 13);
        CHECK(read(root / "testdata/hachimi/grand_masters/captures/race/race_day_debut_20261213.png", "race_day") == 12);
    }
    SECTION("the unrevealed '?' before the countdown starts is not a value")
    {
        CHECK_FALSE(read(root / "testdata/hachimi/grand_masters/captures/turn/career_main_predebut_20261213.png", "career_main").has_value());
    }
    SECTION("'GR begins after this turn' is zero")
    {
        // The Late Dec countdown box, captured on the post-race event page,
        // pasted onto a Career Main frame at the same position.
        auto main = UmaAssistant::Resources::WicImageDecoder::decode_file(root / "testdata/hachimi/grand_masters/captures/turn/career_main_after_absorb_20261213.png");
        auto const lateDec = UmaAssistant::Resources::WicImageDecoder::decode_file(
            root / "testdata/hachimi/grand_masters/captures/event/scenario_event_after_growth_race_20261213.png");
        for (int y = 162; y < 232; ++y)
            for (int x = 15; x < 192; ++x)
            {
                auto const index = static_cast<std::size_t>(y * main.width + x);
                main.gray[index] = lateDec.gray[index];
                std::copy_n(lateDec.rgba.begin() + static_cast<std::ptrdiff_t>(index * 4), 4,
                    main.rgba.begin() + static_cast<std::ptrdiff_t>(index * 4));
            }
        CHECK(read(root / "testdata/hachimi/grand_masters/captures/turn/career_main_after_absorb_20261213.png", "career_main", std::move(main)) == 0);
    }
}

TEST_CASE("Grand Masters year-end race runs from its Race Day to the schedule popup",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_masters/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const day = root / "testdata/hachimi/grand_masters/captures/race/growth_race_day_20261213.png";
    auto const details = root / "testdata/hachimi/grand_masters/captures/race/growth_race_details_20261213.png";
    auto const runner = root / "testdata/hachimi/grand_masters/captures/race/growth_race_runner_20261213.png";
    auto const result = root / "testdata/hachimi/grand_masters/captures/race/growth_race_result_1st_20261213.png";
    auto const reward = root / "testdata/hachimi/grand_masters/captures/race/growth_race_reward_20261213.png";
    auto const event = root / "testdata/hachimi/grand_masters/captures/event/scenario_event_after_growth_race_20261213.png";
    auto const schedule = root / "testdata/hachimi/grand_masters/captures/race/year_end_schedule_after_growth_race_20261213.png";
    auto const nextEvent = root / "testdata/hachimi/grand_masters/captures/event/new_years_resolutions_choice_20261213.png";
    auto const turn = CareerTransitionPolicy::WithTurnDestinations(CareerTransitionPolicy::FromObservation("training_result"));
    auto const raceExecution = CareerTransitionPolicy::AfterAction(
        CareerTransitionPolicy::FromObservation("race_runner"), "race_runner", "entry.view_results");

    auto const observe = [&](const std::filesystem::path& capture, const UmaAssistant::Career::CareerTransitionContext& transition) {
        ScreenshotReplayContext context({capture});
        CareerScreenObserver observer(resources);
        return observer.ObserveTransition(context, transition);
    };
    auto const matches = [&](const std::filesystem::path& capture, const char* task) {
        ScreenshotReplayContext context({capture});
        REQUIRE(context.CaptureScreen());
        return resources->MatchExecutionTask(task, context).found;
    };
    // After its action an interrupt screen continues to its declared next screen.
    auto const continuesTo = [&](const UmaAssistant::CareerDomain::CareerObservation& source,
                                 const std::filesystem::path& capture, const char* expected) {
        ScreenshotReplayContext context({capture, capture});
        UmaAssistant::Career::CareerActionExecutor executor(config, resources);
        auto const intent = UmaAssistant::CareerDomain::ActionIntent::MakeAdvance("Advance the year-end race.");
        REQUIRE(executor.ConfirmCompletion(intent, source, context));
        auto const handoff = executor.TakeConfirmedObservation();
        REQUIRE(handoff);
        CHECK(handoff->screenId == expected);
    };

    // The year-end Race Day appears where Career Main was expected after the Late Dec turn.
    auto const dayObservation = observe(day, turn);
    REQUIRE(dayObservation.screenId == "grand_masters_year_end_race_day");
    CHECK(matches(day, "grand_masters_year_end_race_open"));
    continuesTo(dayObservation, details, "grand_masters_year_end_race_details");

    auto const detailsObservation = observe(details, turn);
    REQUIRE(detailsObservation.screenId == "grand_masters_year_end_race_details");
    CHECK(matches(details, "grand_masters_year_end_race_confirm"));
    continuesTo(detailsObservation, runner, "race_runner");

    // View Results waits for Next, which sits right of the grey Try Again here.
    CHECK(matches(result, "race_runner_view_results_ready"));
    auto const resultObservation = observe(result, raceExecution);
    REQUIRE(resultObservation.screenId == "grand_masters_year_end_race_result");
    CHECK(matches(result, "grand_masters_year_end_result_next"));
    continuesTo(resultObservation, reward, "reward");

    // A lost year-end race enables Try Again (alarm clock), and Next still sits on the right.
    // The URA result chain must find it there, and no retry dialog follows Next.
    auto const lostResult = root / "testdata/hachimi/grand_masters/captures/race/wbc_result_2nd_20261213.png";
    auto const lostReward = root / "testdata/hachimi/grand_masters/captures/race/wbc_reward_2nd_20261213.png";
    CHECK(matches(lostResult, "race_runner_view_results_ready"));
    CHECK(matches(lostResult, "race_runner_result_next"));
    CHECK(matches(lostReward, "race_runner_last_next"));
    auto const lostObservation = observe(lostResult, raceExecution);
    REQUIRE(lostObservation.screenId == "grand_masters_year_end_race_result");
    continuesTo(lostObservation, lostReward, "reward");

    // The race reward page uses the decorated Next lower down, not the plain Rewards Next.
    for (auto const& rewardCapture : {reward, lostReward,
             root / "testdata/hachimi/grand_masters/captures/race/growth_race_reward_2nd_20261214.png"})
    {
        CAPTURE(rewardCapture);
        auto const rewardObservation = observe(rewardCapture, CareerTransitionPolicy::FromObservation("race_result"));
        REQUIRE(rewardObservation.screenId == "reward");
        auto const* rewardNext = resources->FindAction("reward", "reward.next");
        REQUIRE(rewardNext != nullptr);
        CHECK(matches(rewardCapture, rewardNext->taskName.c_str()));
    }

    // The post-race scenario event advances by itself like URA's.
    CHECK(observe(event, turn).screenId == "scenario_event");

    auto const scheduleObservation = observe(schedule, turn);
    REQUIRE(scheduleObservation.screenId == "grand_masters_year_end_schedule");
    CHECK(matches(schedule, "grand_masters_year_end_schedule_next"));
    continuesTo(scheduleObservation, nextEvent, "event_choice");
}

TEST_CASE("Grand Concert final concert runs from ON STAGE through its ending story",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_concert/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    auto const dir = root / "testdata/hachimi/grand_concert/captures/concert";
    auto const onStage = dir / "grand_concert_on_stage_20261215.png";
    auto const result = dir / "grand_concert_result_success_20261215.png";
    auto const story = dir / "grand_concert_event_gains_20261215.png";
    auto const schedule = dir / "grand_concert_schedule_final_20261215.png";
    auto const continuesTo = [&](const char* sourceScreen, const std::filesystem::path& capture,
                                 const char* action, const char* expected) {
        CAPTURE(sourceScreen, action);
        UmaAssistant::CareerDomain::CareerObservation source;
        source.screenId = sourceScreen;
        ScreenshotReplayContext context({capture, capture});
        context.nativeOcr = true;
        UmaAssistant::Career::CareerActionExecutor executor(config, resources);
        auto const intent = UmaAssistant::CareerDomain::ActionIntent::MakeScenarioAction(action, "test");
        REQUIRE(executor.ConfirmCompletion(intent, source, context));
        auto const handoff = executor.TakeConfirmedObservation();
        REQUIRE(handoff);
        CHECK(handoff->screenId == expected);
    };
    auto const matches = [&](const std::filesystem::path& capture, const char* task) {
        ScreenshotReplayContext context({capture});
        REQUIRE(context.CaptureScreen());
        return resources->MatchExecutionTask(task, context).found;
    };

    // Start (with the cutscene skipped) -> ON STAGE! huddle -> result.
    continuesTo("grand_concert_concert_confirmation", onStage, "concert.skip_cutscene_start", "grand_concert_on_stage");
    CHECK(matches(onStage, "grand_concert_on_stage"));
    continuesTo("grand_concert_on_stage", result, "concert.on_stage", "grand_concert_concert_result");
    // Result -> the banner-less ending story, which plays by itself -> the final schedule.
    continuesTo("grand_concert_concert_result", story, "concert_result.next", "grand_concert_story_event");
    continuesTo("grand_concert_story_event", schedule, "event.advance", "grand_concert_concert_schedule");
    CHECK(matches(schedule, "grand_concert_concert_next"));
    // Schedule Next -> a text-less stage scene -> "Bonuses Updated!" over Career Main (URA Finale).
    continuesTo("grand_concert_concert_schedule", dir / "grand_concert_after_schedule_stage_20261215.png",
        "concert_schedule.next", "grand_concert_story_event");
    continuesTo("grand_concert_story_event", dir / "bonuses_updated_finale_20261215.png", "event.advance",
        "grand_concert_bonuses_updated");

    // The generic story screen must lose to every specific screen sharing its Skip/Log bar.
    auto const turn = CareerTransitionPolicy::WithTurnDestinations(CareerTransitionPolicy::FromObservation("training_result"));
    for (auto const& [capture, expected] : {
             std::pair{dir / "concert_day_1st_20261215.png", "grand_concert_concert_day"},
             std::pair{dir / "grand_concert_day_20261215.png", "grand_concert_concert_day"},
             std::pair{dir / "scenario_event_first_concert_ends_20261215.png", "scenario_event"}})
    {
        CAPTURE(capture);
        ScreenshotReplayContext context({capture});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        auto candidates = turn;
        candidates.candidates.push_back("grand_concert_concert_result");
        CHECK(observer.ObserveTransition(context, candidates).screenId == expected);
    }
}

TEST_CASE("Grand Concert Complete Career page has Skills, Complete Career and Lessons",
    "[CareerRuntime][Replay][ScenarioPatch]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    for (auto const* manifest : {"ura", "grand_concert"})
    {
        CAPTURE(manifest);
        CareerRuntimeConfig config;
        config.resourceDirectory = root / "resource";
        config.manifestPath = std::string("hachimi/") + manifest + "/manifest.json";
        auto resources = std::make_shared<CareerVisualResources>(config);
        CAPTURE(resources->GetLoadDiagnostics());
        REQUIRE(resources->IsReady());
        bool const gc = std::string(manifest) == "grand_concert";
        auto const capture = gc
            ? root / "testdata/hachimi/grand_concert/captures/skill/complete_career_entry_20261215.png"
            : root / "testdata/hachimi/ura/captures/settlement/complete_career_entry.png";
        ScreenshotReplayContext context({capture});
        context.nativeOcr = true;
        CareerScreenObserver observer(resources);
        auto const observation = observer.ObserveScreens(context, {"complete_career_entry"}, true);
        REQUIRE(observation.screenId == "complete_career_entry");
        auto const matches = [&](const char* task) {
            ScreenshotReplayContext taskContext({capture});
            REQUIRE(taskContext.CaptureScreen());
            auto const match = resources->MatchExecutionTask(task, taskContext);
            INFO(task << " score=" << match.score << " at " << match.x << "," << match.y);
            return match;
        };
        auto const open = matches("complete_career_entry_open");
        REQUIRE(open.found);
        CHECK(open.x > (gc ? 280 : 470));
        auto const skills = matches("complete_career_entry_skills_open");
        REQUIRE(skills.found);
        CHECK(skills.x < (gc ? 260 : 380));
        if (gc)
        {
            CHECK(observation.scenarioFlags.at("lessons_badge"));
            CHECK(matches("grand_concert_complete_lessons").found);
            UmaAssistant::CareerDomain::GrandConcertScenarioModule module;
            UmaAssistant::CareerDomain::CareerState state;
            module.OnObserve(state, observation);
            CHECK(module.GetScreenIntent(state, observation)->customActionName == "complete.lessons");

            auto const continuesTo = [&](const char* sourceScreen, const std::filesystem::path& to,
                                         const char* action, const char* expected) {
                UmaAssistant::CareerDomain::CareerObservation source;
                source.screenId = sourceScreen;
                ScreenshotReplayContext transition({to, to});
                transition.nativeOcr = true;
                UmaAssistant::Career::CareerActionExecutor executor(config, resources);
                auto const intent = UmaAssistant::CareerDomain::ActionIntent::MakeScenarioAction(action, "test");
                CAPTURE(sourceScreen, action);
                auto const confirmed = executor.ConfirmCompletion(intent, source, transition);
                INFO(transition.diagnostics);
                REQUIRE(confirmed);
                auto const handoff = executor.TakeConfirmedObservation();
                REQUIRE(handoff);
                CHECK(handoff->screenId == expected);
            };
            auto const shop = root / "testdata/hachimi/grand_concert/captures/lesson/lessons_techniques_20261215.png";
            continuesTo("complete_career_entry", shop, "complete.lessons", "grand_concert_lessons");
            continuesTo("grand_concert_lessons", capture, "lessons.back", "complete_career_entry");
        }
    }
}

TEST_CASE("Event database decides options by trainee, scenario and user choice", "[CareerRuntime][Events]")
{
    using UmaAssistant::Career::CareerEventCatalog;
    using UmaAssistant::Career::CareerEventScope;
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerEventCatalog catalog(root / "resource");
    INFO(catalog.LoadError());
    REQUIRE(catalog.IsLoaded());

    CareerEventScope oguri;
    oguri.traineeId = 100601;
    oguri.scenarioPackage = "grand_masters";

    // Each trainee has her own New Year's Resolutions (different stat on the first option).
    auto const newYear = catalog.Decide("New Year's Resolutions", oguri, {});
    REQUIRE(newYear);
    CHECK(newYear->eventKey == "trainee:101:1006");
    CHECK(newYear->choiceCount == 3);
    CHECK_FALSE(newYear->userChoice);

    // The user's choice wins over the recommendation.
    auto const chosen = catalog.Decide("New Year's Resolutions", oguri, {{"trainee:101:1006", 3}});
    REQUIRE(chosen);
    CHECK(chosen->option == 3);
    CHECK(chosen->userChoice);
    // An out-of-range saved choice is ignored.
    CHECK_FALSE(catalog.Decide("New Year's Resolutions", oguri, {{"trainee:101:1006", 5}})->userChoice);

    // Authored scenario choices (resource/hachimi/*/events) are part of the database.
    auto const tutorial = catalog.Decide("Tutorial", oguri, {});
    REQUIRE(tutorial);
    CHECK(tutorial->eventKey == "scenario:grand_masters:gm_tutorial");
    CHECK(tutorial->option == 2);
    CHECK(tutorial->reason == "authored");
    CareerEventScope concert = oguri;
    concert.scenarioPackage = "grand_concert";
    CHECK(catalog.Decide("Tutorial", concert, {})->eventKey == "scenario:grand_concert:gc_tutorial");
    CareerEventScope ura = oguri;
    ura.scenarioPackage = "ura";
    CHECK_FALSE(catalog.Decide("Tutorial", ura, {}));

    // Generic events; OCR may drop the star or misread a letter.
    auto const acupuncture = catalog.Decide("Just an Acupuncturist, No Worries!", oguri, {});
    REQUIRE(acupuncture);
    CHECK(acupuncture->eventKey == "common:720");
    CHECK(acupuncture->choiceCount == 5);
    CHECK(catalog.Decide("New Years Resolutlons", oguri, {})->eventKey == "trainee:101:1006");

    // Another trainee's own event is out of scope.
    CareerEventScope special;
    special.traineeId = 100101;
    CHECK(catalog.Decide("New Year's Resolutions", special, {})->eventKey == "trainee:101:1001");
    CHECK_FALSE(catalog.Decide("Bottomless Pit", special, {}));
    CHECK(catalog.Decide("Bottomless Pit", oguri, {}));

    CHECK(CareerEventCatalog::ScenarioPackageFromManifest("hachimi/grand_concert/manifest.json") == "grand_concert");
}

TEST_CASE("Event options are tapped by their slot above the dialogue", "[CareerRuntime][Replay][Events]")
{
    using UmaAssistant::CareerDomain::ActionIntent;
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/grand_masters/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    auto const threeOptions = root / "testdata/hachimi/grand_masters/captures/event/new_years_resolutions_choice_20261213.png";
    auto const acupuncturistConfirm = root / "testdata/hachimi/ura/captures/event/acupuncturist_no_worries_choice.png";

    auto const tap = [&](const std::filesystem::path& capture, int option, int listed,
                         std::optional<std::string> authored = std::nullopt) {
        ScreenshotReplayContext context({capture, capture, capture});
        context.acceptTaps = true;
        UmaAssistant::Career::CareerActionExecutor executor(config, resources);
        UmaAssistant::CareerDomain::CareerObservation observation;
        observation.screenId = "event_choice";
        observation.screenKind = UmaAssistant::CareerDomain::CareerScreenKind::EventChoice;
        observation.eventActionId = authored;
        auto intent = ActionIntent::MakeEventChoice(option, "test");
        intent.eventChoiceCount = listed;
        auto const status = executor.Execute(intent, observation, context);
        INFO(context.diagnostics);
        REQUIRE(status == UmaAssistant::Career::ActionExecutionStatus::Success);
        REQUIRE(context.taps.size() == 1);
        return context.taps.front();
    };

    // Three options: green, yellow and pink hooves from top to bottom.
    auto const first = tap(threeOptions, 1, 3);
    CHECK(first.second > 740);
    CHECK(first.second < 830);
    auto const second = tap(threeOptions, 2, 3);
    CHECK(second.second > 905);
    CHECK(second.second < 995);
    auto const third = tap(threeOptions, 3, 3);
    CHECK(third.second > 1070);
    CHECK(third.second < 1160);
    CHECK(first.first < 130);

    // The acupuncturist's confirmation page shows two of its five options' worth:
    // the count differs, so the authored first option (Go ahead) is chosen.
    auto const confirm = tap(acupuncturistConfirm, 3, 5, std::string{"event.choice_first"});
    CHECK(confirm.second > 905);
    CHECK(confirm.second < 995);
    // An event missing from the database gets the authored option from the coordinator.
    auto const authoredSecond = tap(acupuncturistConfirm, 2, 0, std::string{"event.choice_second"});
    CHECK(authoredSecond.second > 1070);
}

TEST_CASE("Trackblazer race advances past Try Again to the concert reward",
    "[CareerRuntime][Replay][ScenarioPatch][Climax][TrackblazerRace]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/climax/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    CAPTURE(resources->GetLoadDiagnostics());
    REQUIRE(resources->IsReady());
    auto const race = root / "testdata/hachimi/climax/captures/race";
    ScreenshotReplayContext result({race / "result_1st_20261226.png"});
    CareerScreenObserver observer(resources);
    auto const observed = observer.ObserveTransition(result, CareerTransitionPolicy::FromObservation("race_runner"));
    CHECK(observed.screenId == "race_runner_result");
    CHECK(resources->MatchExecutionTask("race_runner_view_results_ready", result).found);
    CHECK(resources->MatchExecutionTask("race_runner_result_flow", result).found);
    auto const next = resources->MatchExecutionTask("race_runner_result_next", result);
    CHECK(next.found);
    CHECK(next.x > 450);

    ScreenshotReplayContext reward({race / "reward_1st_20261226.png"});
    auto const page = observer.ObserveTransition(reward, CareerTransitionPolicy::FromObservation("race_runner_result"));
    REQUIRE(page.screenId == "reward");
    auto const* action = resources->FindAction(page.screenId, "reward.next");
    REQUIRE(action != nullptr);
    auto const lastNext = resources->MatchExecutionTask(action->taskName, reward);
    CHECK(lastNext.found);
    CHECK(lastNext.x > 450);
}

TEST_CASE("Trackblazer advances the annual Goals list into the next scenario event",
    "[CareerRuntime][Replay][ScenarioPatch][Climax][ClimaxGoals]")
{
    auto const root = UmaAssistant::Paths::FromUtf8(CMAKE_SOURCE_DIR);
    CareerRuntimeConfig config;
    config.resourceDirectory = root / "resource";
    config.manifestPath = "hachimi/climax/manifest.json";
    auto resources = std::make_shared<CareerVisualResources>(config);
    REQUIRE(resources->IsReady());
    CareerScreenObserver observer(resources);
    ScreenshotReplayContext goals({root / "testdata/hachimi/climax/captures/race/goal_update_junior_20261226.png"});
    auto const update = observer.ObserveTransition(goals,
        CareerTransitionPolicy::AfterAction({}, "goal_objective_complete", "goal.next"));
    REQUIRE(update.screenId == "goal_update");
    auto const* action = resources->FindAction(update.screenId, "goal.update_next");
    REQUIRE(action != nullptr);
    CHECK(resources->MatchExecutionTask(action->taskName, goals).found);

    ScreenshotReplayContext event({root / "testdata/hachimi/climax/captures/event/after_goal_update_20261226.png"});
    auto const next = observer.ObserveTransition(event,
        CareerTransitionPolicy::AfterAction({}, update.screenId, "goal.update_next"));
    CHECK(next.screenId == "scenario_event");
}
