#include "GameTasks/ScreenRecoveryNavigator.hpp"
#include "Resources/ImageTransforms.hpp"
#include "Resources/WicImageDecoder.hpp"

#include <catch2/catch_test_macros.hpp>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <time.h>
#endif

#include <chrono>
#include <cstdint>
#include <deque>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
using namespace UmaAssistant;
using TaskEngine::ScreenRecoveryOutcome;

auto Root() { return std::filesystem::path(CMAKE_SOURCE_DIR) / "resource"; }

Vision::GrayImage Capture(const char* relative)
{
    return Resources::WicImageDecoder::decode_file(Root().parent_path() / "testdata/hachimi/ura/captures" / relative);
}

std::shared_ptr<TaskEngine::TaskFrameSnapshot> Frame(const Vision::GrayImage& image, std::uint64_t id = 17)
{
    return std::make_shared<TaskEngine::TaskFrameSnapshot>(TaskEngine::TaskFrameSnapshot{
        image.width, image.height, 0, id, 23, 29, image.gray, image.rgba});
}

GameTasks::ScreenRecoveryConfig Config()
{
    std::string error;
    auto config = GameTasks::LoadScreenRecoveryConfig(Root(), error);
    INFO(error);
    REQUIRE(config);
    return *config;
}

// Measure CPU time consumed by the current thread rather than wall-clock time:
// parallel CTest runs on saturated CI runners can preempt a process for >1 s
// even when the detection work itself takes only a few milliseconds.
std::int64_t ThreadCpuMilliseconds()
{
#if defined(_WIN32)
    FILETIME creation{}, exit{}, kernel{}, user{};
    if (GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user) != 0)
    {
        ULARGE_INTEGER k{}, u{};
        k.LowPart = kernel.dwLowDateTime;
        k.HighPart = kernel.dwHighDateTime;
        u.LowPart = user.dwLowDateTime;
        u.HighPart = user.dwHighDateTime;
        return static_cast<std::int64_t>((k.QuadPart + u.QuadPart) / 10000ULL);
    }
#elif defined(CLOCK_THREAD_CPUTIME_ID)
    timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
        return static_cast<std::int64_t>(ts.tv_sec) * 1000 + static_cast<std::int64_t>(ts.tv_nsec) / 1000000;
#endif
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Each screen is a named frame; a tap or key press moves to the configured
// destination, so the loop is exercised against real captured pixels.
class ScreenReplayContext final : public TaskEngine::ITaskExecutionContext
{
public:
    std::map<std::string, std::shared_ptr<TaskEngine::TaskFrameSnapshot>> screens;
    std::map<std::string, std::string> afterTap;
    std::map<std::string, std::string> afterBack;
    std::string screen;
    std::shared_ptr<const TaskEngine::TaskFrameSnapshot> current;
    std::vector<std::pair<int, int>> taps;
    std::vector<std::string> keys;
    int captures{0};

    std::deque<std::string> captureSequence;

    bool CaptureScreen() override
    {
        ++captures;
        if (!captureSequence.empty())
        {
            screen = captureSequence.front();
            captureSequence.pop_front();
        }
        current = screens.at(screen);
        return true;
    }
    std::shared_ptr<const TaskEngine::TaskFrameSnapshot> GetCurrentFrame() const override { return current; }
    TaskEngine::TaskMatchResult MatchTemplate(const std::string&, double, const std::optional<TaskEngine::TaskRoi>&,
        const std::string&) override { return {}; }
    bool CheckImageChange(const TaskEngine::TaskMatchResult&) override { return true; }
    std::vector<TaskEngine::TaskOcrDetection> RecognizeText(const std::string&,
        const std::optional<TaskEngine::TaskRoi>&) override { return {}; }
    bool ProbeHsv(int, int, int, double, double, double, double, double, double, double) override { return false; }
    bool TapMatch(int x, int y, const TaskEngine::TaskMatchResult& match) override
    {
        if (!current || match.frameId != current->frameId) return false;
        return Tap(x, y);
    }
    bool Tap(int x, int y) override
    {
        taps.emplace_back(x, y);
        if (auto next = afterTap.find(screen); next != afterTap.end()) screen = next->second;
        return true;
    }
    bool Swipe(int, int, int, int, int) override { return false; }
    bool InputText(const std::string&) override { return false; }
    bool SendKey(const std::string& key) override
    {
        keys.push_back(key);
        if (auto next = afterBack.find(screen); next != afterBack.end()) screen = next->second;
        return true;
    }
    void Sleep(int) override {}
    bool IsCancelled() const override { return false; }
    void Log(const std::string&, const std::string&) override {}
    void EmitEvent(const TaskEngine::TaskExecutionEvent&) override {}
};
}

TEST_CASE("Screen recovery rules load from the shipped resources", "[ScreenRecovery]")
{
    auto const config = Config();
    REQUIRE(config.rules.size() >= 4);
    CHECK(config.rules.front().id == "dialog.cancel");
    CHECK(GameTasks::IsSceneListed(config.backKeyDeniedScenes, "career"));
    CHECK(GameTasks::IsSceneListed(config.backKeyDeniedScenes, "RACE"));
    CHECK_FALSE(GameTasks::IsSceneListed(config.backKeyDeniedScenes, "home"));
    CHECK(GameTasks::IsSceneListed(config.restartScenes, "home"));
    for (auto const& rule : config.rules)
    {
        CAPTURE(rule.id);
        CHECK(std::filesystem::exists(Root() / "hachimi" / rule.templatePath));
        // Confirmation controls must never become generic escape rules.
        CHECK(rule.kind != "ok");
        CHECK(rule.kind != "confirm");
    }
}

TEST_CASE("Escape controls are located on captured pixels at three resolutions", "[ScreenRecovery][CapturedPixels]")
{
    Resources::ResourceSnapshot resources(Root());
    auto const config = Config();
    struct Case { const char* capture; const char* rule; int x; int y; };
    const Case cases[]{
        {"settlement/event_home_mumu_20261016.png", "dialog.cancel", 251, 1146},
        {"skill/career_skill_exit_confirmation_sample.png", "dialog.cancel", 251, 1041},
        {"race/race_streak_warning.png", "dialog.cancel", 251, 1041},
        {"settlement/rewards_collected.png", "dialog.close", 450, 1042},
        {"skill/career_skill_learn_sample.png", "nav.back", 110, 1540},
        {"recovery/login_bonus_skip_bluestacks_mac_20261204.png", "popup.skip", 818, 1515},
        {"recovery/login_bonus_oguri_skip_bluestacks_mac_20261204.png", "popup.skip", 818, 1515},
    };
    for (auto const& item : cases)
    {
        auto const original = Capture(item.capture);
        for (auto const width : {900, 720, 1080})
        {
            CAPTURE(item.capture, width);
            auto const frame = Frame(Resources::resize_image(original, width, width * 16 / 9));
            auto const started = ThreadCpuMilliseconds();
            auto const escape = GameTasks::DetectScreenEscape(frame.get(), &resources, Root(), config, "home");
            auto const elapsed = ThreadCpuMilliseconds() - started;
            REQUIRE(escape);
            CHECK(escape->ruleId == item.rule);
            CHECK(std::abs(escape->match.CenterX() - item.x) <= 12);
            CHECK(std::abs(escape->match.CenterY() - item.y) <= 12);
            CHECK(escape->match.referenceWidth == 900);
            CHECK(escape->match.referenceHeight == 1600);
            CHECK(escape->match.frameId == 17);
            CHECK(escape->match.sessionGeneration == 23);
            CHECK(escape->match.geometryGeneration == 29);
            // Recovery runs only after a failure, but it must still be cheap.
            CHECK(elapsed < 1000);
        }
    }
}

TEST_CASE("Career entry recovers from the TS Climax menu with Close", "[ScreenRecovery][ClimaxEntry]")
{
    Resources::ResourceSnapshot resources(Root());
    auto const frame = Frame(Capture("../../climax/captures/turn/ts_climax_menu.png"));
    auto const escape = GameTasks::DetectScreenEscape(frame.get(), &resources, Root(), Config(), "career-entry");
    REQUIRE(escape);
    CHECK(escape->ruleId == "dialog.close");
    CHECK(std::abs(escape->match.CenterX() - 450) <= 12);
    CHECK(std::abs(escape->match.CenterY() - 1146) <= 12);
}

TEST_CASE("Recognized pages without escape labels are left alone", "[ScreenRecovery][CapturedPixels]")
{
    Resources::ResourceSnapshot resources(Root());
    auto const config = Config();
    for (auto const* capture : {"runtime_frames/ura_returned_home.png", "settlement/settlement_home_mumu_20261013.png",
             "runtime_frames/training_main_turn1_ura.png", "runtime_frames/training_main_turn2_ura.png"})
    {
        CAPTURE(capture);
        auto const frame = Frame(Capture(capture));
        auto const started = ThreadCpuMilliseconds();
        auto const escape = GameTasks::DetectScreenEscape(frame.get(), &resources, Root(), config, "home");
        auto const elapsed = ThreadCpuMilliseconds() - started;
        // A miss scans every rule, which is the slowest recovery round.
        CHECK(elapsed < 1000);
        if (escape)
        {
            INFO(escape->ruleId << " score " << escape->match.score
                << " at " << escape->match.x << "," << escape->match.y);
            CHECK_FALSE(escape);
        }
    }
}

TEST_CASE("Blocked and scene-denied rules are skipped", "[ScreenRecovery][CapturedPixels]")
{
    Resources::ResourceSnapshot resources(Root());
    auto config = Config();
    auto const frame = Frame(Capture("skill/career_skill_exit_confirmation_sample.png"));
    CHECK_FALSE(GameTasks::DetectScreenEscape(frame.get(), &resources, Root(), config, "home", {"dialog.cancel"}));
    config.rules.front().deniedScenes = {"career"};
    CHECK_FALSE(GameTasks::DetectScreenEscape(frame.get(), &resources, Root(), config, "career"));
    CHECK(GameTasks::DetectScreenEscape(frame.get(), &resources, Root(), config, "home"));
    CHECK_FALSE(GameTasks::DetectScreenEscape(nullptr, &resources, Root(), config, "home"));
    CHECK_FALSE(GameTasks::DetectScreenEscape(frame.get(), nullptr, Root(), config, "home"));
}

TEST_CASE("Recovery dismisses a dialog and stops on the expected screen", "[ScreenRecovery]")
{
    Resources::ResourceSnapshot resources(Root());
    auto const config = Config();
    ScreenReplayContext context;
    context.screens["dialog"] = Frame(Capture("settlement/event_home_mumu_20261016.png"), 1);
    context.screens["home"] = Frame(Capture("runtime_frames/ura_returned_home.png"), 2);
    context.afterTap["dialog"] = "home";
    context.screen = "dialog";

    TaskEngine::ScreenRecoveryRequest request;
    request.scene = "home";
    request.isExpected = [&context] { return context.current && context.current->frameId == 2; };
    auto const result = GameTasks::RunScreenRecovery(context, request, config, &resources, Root());
    CHECK(result.outcome == ScreenRecoveryOutcome::ReachedExpected);
    REQUIRE(context.taps.size() == 1);
    CHECK(std::abs(context.taps.front().first - 251) <= 12);
    CHECK(std::abs(context.taps.front().second - 1146) <= 12);
    CHECK(context.keys.empty());
    CHECK(result.actions == std::vector<std::string>{"dialog.cancel"});
}

TEST_CASE("Recovery returns immediately when the expected screen is already visible", "[ScreenRecovery]")
{
    Resources::ResourceSnapshot resources(Root());
    ScreenReplayContext context;
    context.screens["dialog"] = Frame(Capture("settlement/event_home_mumu_20261016.png"), 1);
    context.screen = "dialog";
    TaskEngine::ScreenRecoveryRequest request;
    request.isExpected = [] { return true; };
    auto const result = GameTasks::RunScreenRecovery(context, request, Config(), &resources, Root());
    CHECK(result.outcome == ScreenRecoveryOutcome::ReachedExpected);
    CHECK(context.taps.empty());
    CHECK(context.captures == 1);
}

TEST_CASE("Back key is the bounded fallback outside denied scenes", "[ScreenRecovery]")
{
    Resources::ResourceSnapshot resources(Root());
    auto const config = Config();
    for (auto const* scene : {"home", "career", "race"})
    {
        CAPTURE(scene);
        ScreenReplayContext context;
        context.screens["unknown"] = Frame(Capture("runtime_frames/training_main_turn1_ura.png"), 3);
        context.screen = "unknown";
        TaskEngine::ScreenRecoveryRequest request;
        request.scene = scene;
        request.isExpected = [] { return false; };
        auto const result = GameTasks::RunScreenRecovery(context, request, config, &resources, Root());
        CHECK(context.taps.empty());
        if (std::string(scene) == "home")
        {
            CHECK(result.outcome == ScreenRecoveryOutcome::Progressed);
            CHECK(context.keys == std::vector<std::string>{"KEYCODE_BACK"});
        }
        else
        {
            CHECK(result.outcome == ScreenRecoveryOutcome::NoEscape);
            CHECK(context.keys.empty());
        }
    }
}

TEST_CASE("A control that does not leave the page is tapped a bounded number of times", "[ScreenRecovery]")
{
    Resources::ResourceSnapshot resources(Root());
    auto const config = Config();
    ScreenReplayContext context;
    context.screens["stuck"] = Frame(Capture("settlement/rewards_collected.png"), 4);
    context.screen = "stuck";
    TaskEngine::ScreenRecoveryRequest request;
    request.scene = "career";
    request.maxSteps = 10;
    auto const result = GameTasks::RunScreenRecovery(context, request, config, &resources, Root());
    CHECK(result.outcome == ScreenRecoveryOutcome::Progressed);
    CHECK(static_cast<int>(context.taps.size()) == config.maxTapsPerRule);
    CHECK(context.keys.empty());
}

TEST_CASE("Stable mode taps a still control on an animated login bonus", "[ScreenRecovery][CapturedPixels]")
{
    Resources::ResourceSnapshot resources(Root());
    auto const config = Config();
    auto const original = Capture("recovery/login_bonus_oguri_skip_bluestacks_mac_20261204.png");
    auto animated = original;
    // Disturb the character area heavily; the Skip control stays in place.
    for (int y = 300; y < 1000; ++y)
        for (int x = 200; x < 700; ++x)
        {
            auto const offset = static_cast<std::size_t>(y * animated.width + x);
            animated.gray[offset] = static_cast<std::uint8_t>(255 - animated.gray[offset]);
            for (std::size_t channel = 0; channel < 3; ++channel)
                animated.rgba[offset * 4 + channel] = static_cast<std::uint8_t>(255 - animated.rgba[offset * 4 + channel]);
        }
    ScreenReplayContext context;
    context.screens["first"] = Frame(original, 1);
    context.screens["second"] = Frame(animated, 2);
    context.screens["after"] = Frame(Capture("runtime_frames/training_main_turn1_ura.png"), 3);
    context.captureSequence = {"first", "second"};
    context.afterTap["second"] = "after";
    TaskEngine::ScreenRecoveryRequest request;
    request.scene = "career";
    request.maxSteps = 1;
    request.requireStableScreen = true;
    auto const result = GameTasks::RunScreenRecovery(context, request, config, &resources, Root());
    CHECK(result.outcome == ScreenRecoveryOutcome::Progressed);
    REQUIRE(context.taps.size() == 1);
    CHECK(std::abs(context.taps.front().first - 818) <= 12);
    CHECK(std::abs(context.taps.front().second - 1515) <= 12);
    CHECK(context.captures == 2);
}

TEST_CASE("Stable mode never taps a control that is still appearing", "[ScreenRecovery][CapturedPixels]")
{
    Resources::ResourceSnapshot resources(Root());
    ScreenReplayContext context;
    context.screens["popup"] = Frame(Capture("recovery/login_bonus_oguri_skip_bluestacks_mac_20261204.png"), 1);
    context.screens["plain"] = Frame(Capture("runtime_frames/training_main_turn1_ura.png"), 2);
    context.captureSequence = {"popup", "plain"};
    TaskEngine::ScreenRecoveryRequest request;
    request.scene = "career";
    request.maxSteps = 1;
    request.requireStableScreen = true;
    auto const result = GameTasks::RunScreenRecovery(context, request, Config(), &resources, Root());
    CHECK(result.outcome == ScreenRecoveryOutcome::NoEscape);
    CHECK(context.taps.empty());
}
