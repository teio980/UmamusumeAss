#include "CareerEntryFlow.hpp"
#include "CareerEntryDetail.hpp"
#include "Common/Text.hpp"

#include "Common/PathEncoding.hpp"
#include "Career/SupportDeckComposition.hpp"
#include "TaskEngine/ITaskExecutionContext.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <fstream>
#include <set>
#include <string_view>

namespace UmaAssistant::GameTasks
{
namespace
{
using namespace EntryDetail;

std::optional<std::string> AptitudeBest(std::map<std::string, std::string, std::less<>> const& aptitudes,
    std::string_view key)
{
    auto const found = aptitudes.find(key);
    if (found == aptitudes.end() || found->second.empty()) return {};
    std::string value = found->second;
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
    });
    return value;
}

std::vector<std::string> DesiredAptitudeLabels(GameData::UmaTraineeRecord const& trainee)
{
    static const std::array<std::string_view, 8> grades{"S", "A", "B", "C", "D", "E", "F", "G"};
    auto bestKeys = [&](auto const& values) {
        std::vector<std::string> result;
        int bestRank = static_cast<int>(grades.size());
        for (auto const& [key, grade] : values)
        {
            std::string normalized = grade;
            std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](unsigned char ch) {
                return static_cast<char>(std::toupper(ch));
            });
            auto it = std::find(grades.begin(), grades.end(), normalized);
            if (it == grades.end()) continue;
            auto const rank = static_cast<int>(it - grades.begin());
            if (rank < bestRank) { bestRank = rank; result.clear(); }
            if (rank == bestRank) result.push_back(key);
        }
        return result;
    };
    std::vector<std::string> labels;
    for (auto const& key : bestKeys(trainee.surfaceAptitudes))
        labels.push_back(key == "turf" || key == "dirt" ? key : key);
    for (auto const& key : bestKeys(trainee.distanceAptitudes))
    {
        if (key == "short") labels.emplace_back("sprint");
        else labels.push_back(key);
    }
    for (auto const& key : bestKeys(trainee.strategyAptitudes)) labels.push_back(key);
    return labels;
}

bool SelectTrainee(const Career::CareerRuntimeConfig& config,
    GameData::UmaGameDatabase const& trainees, TaskEngine::ITaskExecutionContext& context)
{
    VisualCatalog visual;
    if (!visual.Load(config)) { context.Log("ERROR", "Career visual catalog is invalid for trainee selection."); return false; }
    auto const trainee = config.traineeId ? trainees.TryGetTrainee(*config.traineeId) : nullptr;
    if (!trainee || !trainee->available)
    {
        context.Log("ERROR", "Configured Career trainee is missing or unavailable.");
        return false;
    }
    auto const templates = trainees.GetTraineeImagePaths(*trainee);
    if (templates.empty()) { context.Log("ERROR", "No identity templates exist for the configured trainee."); return false; }

    if (!WaitTapAsset(context, visual, "career.entry.trainee.display_button", "career.entry.trainee.display_button")
        || !WaitTapAsset(context, visual, "career.entry.trainee.filter_tab", "career.entry.trainee.filter_tab"))
        return false;

    // Reset first, then apply every category's highest aptitude, matching the
    // managed Career selector's persisted filter semantics.
    if (!TapRegion(context, visual, "career.entry.trainee.filter_reset"))
    {
        context.Log("ERROR", "Career trainee filter reset region is missing.");
        return false;
    }
    context.Sleep(250);
    auto const labels = DesiredAptitudeLabels(*trainee);
    if (labels.empty()) { context.Log("ERROR", "Configured trainee has no usable aptitude filter metadata."); return false; }
    for (auto const& label : labels)
    {
        std::string const semantic = "career.entry.trainee.filter.aptitude." + label;
        auto const option = visual.Asset(semantic);
        auto const roi = visual.Roi(semantic);
        auto const checkbox = visual.Asset("career.entry.trainee.filter_checkbox");
        if (option.empty() || checkbox.empty() || !roi)
        {
            context.Log("ERROR", "Career trainee filter metadata is incomplete for " + label);
            return false;
        }
        TaskEngine::TaskMatchResult optionMatch;
        auto const scales = std::vector<double>{0.7, 0.8, 0.9, 1.0, 1.1, 1.2};
        if (!context.CaptureScreen()) return false;
        optionMatch = context.MatchTemplateAdvanced(Paths::ToUtf8(option), visual.Threshold(semantic), roi,
            "MatchTemplateScaled", kReferenceWidth, kReferenceHeight, scales);
        if (!optionMatch.found)
        {
            context.Log("ERROR", "Configured trainee's aptitude filter is not visible: " + label);
            return false;
        }
        auto checkboxMatch = context.MatchTemplateAdvanced(Paths::ToUtf8(checkbox),
            visual.Threshold("career.entry.trainee.filter_checkbox"), roi,
            "MatchTemplateScaled", kReferenceWidth, kReferenceHeight, scales);
        if (!checkboxMatch.found || !context.TapMatch(checkboxMatch.CenterX(), checkboxMatch.CenterY(), checkboxMatch))
        {
            context.Log("ERROR", "Could not verify/toggle trainee aptitude checkbox: " + label);
            return false;
        }
        context.Sleep(150);
    }
    if (!WaitTapAsset(context, visual, "career.entry.trainee.filter_confirm", "career.entry.trainee.filter_confirm"))
        return false;

    auto const policyId = "career.entry.trainee.card.matching_policy";
    auto const& policy = visual.Metadata(policyId);
    const int maxScrolls = std::clamp(policy.value("maxScrolls", 16), 0, 32);
    const double threshold = std::clamp(policy.value("minimumMatchScore", 0.70), 0.0, 1.0);
    auto swipe = policy.value("swipe", std::vector<int>{760, 1150, 760, 850, 550});
    if (swipe.size() < 5) { context.Log("ERROR", "Trainee matching policy has invalid scroll settings."); return false; }
    auto const cellPrefix = std::string("career.entry.trainee.card.cell.");
    std::vector<TaskEngine::TaskRoi> cells;
    for (int index = 1; index <= 15; ++index)
    {
        auto const cell = visual.Roi(cellPrefix + std::to_string(index));
        if (cell) cells.push_back(*cell);
    }
    if (cells.empty()) { context.Log("ERROR", "Trainee card-cell regions are missing."); return false; }
    auto scales = policy.value("sampleScaleCandidates", std::vector<double>{0.32, 0.4, 0.48, 0.56, 0.64, 0.72, 0.8, 0.9, 1.0});
    double bestScore = 0.0;
    for (int page = 0; page <= maxScrolls; ++page)
    {
        if (context.IsCancelled() || !context.CaptureScreen()) return false;
        for (auto const& cell : cells)
        {
            TaskEngine::TaskMatchResult best;
            for (auto const& path : templates)
            {
                auto match = context.MatchTemplateAdvanced(Paths::ToUtf8(path), threshold,
                    cell, "MatchTemplateScaled", kReferenceWidth, kReferenceHeight, scales);
                if (match.found && match.score > best.score) best = std::move(match);
            }
            bestScore = std::max(bestScore, best.score);
            if (best.found && best.score >= threshold)
            {
                if (context.TapMatch(best.CenterX(), best.CenterY(), best))
                {
                    context.Log("INFO", "Selected configured Career trainee by matching identity template.");
                    return true;
                }
                context.Log("ERROR", "Matched configured trainee but tap evidence expired before selection.");
                return false;
            }
        }
        if (page == maxScrolls) break;
        context.SetCoordinateReference(kReferenceWidth, kReferenceHeight);
        if (!context.Swipe(swipe[0], swipe[1], swipe[2], swipe[3], swipe[4])) return false;
        context.Sleep(std::clamp(policy.value("scrollDelayMs", 350), 50, 5000));
    }
    context.Log("ERROR", "Configured trainee identity was not found; best template score=" + std::to_string(bestScore));
    return false;
}

bool LegacyAutoSelect(Career::CareerRuntimeConfig const& config, TaskEngine::ITaskExecutionContext& context,
    VisualCatalog const& visual)
{
    TaskEngine::TaskMatchResult cached1, cached2;
    bool const has1 = MatchAsset(context, visual, "career.entry.legacy.legacy1_cached_record", "career.entry.legacy.cached1", cached1);
    bool const has2 = MatchAsset(context, visual, "career.entry.legacy.legacy2_cached_record", "career.entry.legacy.cached2", cached2);
    if (config.useCachedLegacy && has1 && has2)
        return WaitTapAsset(context, visual, "career.entry.legacy.legacy_next_enabled", "career.entry.legacy.next");

    if (!WaitTapAsset(context, visual, "career.entry.legacy.legacy_auto_select", "career.entry.legacy.auto_select")) return false;
    if (config.useLegacyGuest)
    {
        if (!context.CaptureScreen()) return false;
        TaskEngine::TaskMatchResult on;
        if (!MatchAsset(context, visual, "career.entry.legacy.legacy_auto_select_include_guests_on",
                "career.entry.legacy.guest.checkbox", on)
            && !WaitTapAsset(context, visual, "career.entry.legacy.legacy_auto_select_include_guests",
                "career.entry.legacy.guest.checkbox")) return false;
    }
    if (!WaitTapAsset(context, visual, "career.entry.legacy.legacy_auto_select_ok", "career.entry.legacy.auto_select.confirm")) return false;
    const auto start = std::chrono::steady_clock::now();
    bool borrowConfirmed = false;
    while (std::chrono::steady_clock::now() - start < std::chrono::seconds(20))
    {
        if (context.IsCancelled() || !context.CaptureScreen()) return false;
        TaskEngine::TaskMatchResult borrow;
        if (config.useLegacyGuest && MatchAsset(context, visual, "career.entry.legacy.legacy_borrow_confirmation_title",
                "career.entry.legacy.borrow_confirmation.title", borrow))
        {
            if (!borrowConfirmed && !WaitTapAsset(context, visual, "career.entry.legacy.legacy_borrow_confirmation_ok",
                    "career.entry.legacy.borrow_confirmation.ok")) return false;
            borrowConfirmed = true;
        }
        else
        {
            TaskEngine::TaskMatchResult next;
            if (MatchAsset(context, visual, "career.entry.legacy.legacy_next_enabled", "career.entry.legacy.next", next))
                return context.TapMatch(next.CenterX(), next.CenterY(), next);
        }
        context.Sleep(250);
    }
    context.Log("ERROR", "URA Auto-Select did not return to verified Legacy Select.");
    return false;
}

bool LegacyManualSelect(Career::CareerRuntimeConfig const& config, TaskEngine::ITaskExecutionContext& context,
    VisualCatalog const& visual)
{
    if (config.useCachedLegacy)
    {
        TaskEngine::TaskMatchResult one, two;
        if (MatchAsset(context, visual, "career.entry.legacy.legacy1_cached_record", "career.entry.legacy.cached1", one)
            && MatchAsset(context, visual, "career.entry.legacy.legacy2_cached_record", "career.entry.legacy.cached2", two))
            return WaitTapAsset(context, visual, "career.entry.legacy.legacy_next_enabled", "career.entry.legacy.next");
    }
    auto const doSlot = [&](int slot) -> bool {
        std::string const suffix = std::to_string(slot);
        auto const useGuest = slot == 1 && config.useLegacyGuest;
        TaskEngine::TaskMatchResult cached;
        bool opened = false;
        if (MatchAsset(context, visual, "career.entry.legacy.legacy" + suffix + "_cached_record",
                "career.entry.legacy.cached" + suffix, cached))
        {
            if (config.useCachedLegacy) return true;
            if (!context.TapMatch(cached.CenterX(), cached.CenterY(), cached)) return false;
            context.Sleep(350);
            opened = true;
        }
        if (!opened && !WaitTapAsset(context, visual, "career.entry.legacy.legacy" + suffix + "_slot", "")) return false;

        if (slot == 1)
        {
            TaskEngine::TaskMatchResult sparksOff, sparksOn;
            if (MatchAsset(context, visual, "career.entry.legacy.legacy_view_sparks_off", "career.entry.legacy.view_sparks", sparksOff))
            {
                if (!context.TapMatch(sparksOff.CenterX(), sparksOff.CenterY(), sparksOff)) return false;
                context.Sleep(250);
            }
            else if (!MatchAsset(context, visual, "career.entry.legacy.legacy_view_sparks_on", "career.entry.legacy.view_sparks", sparksOn))
                return false;
            if (!WaitTapAsset(context, visual, "career.entry.legacy.legacy_display_button", "career.entry.legacy.display.open")
                || !WaitTapAsset(context, visual, "career.entry.legacy.legacy_display_sparks", "career.entry.legacy.display.sparks")
                || !WaitTapAsset(context, visual, "career.entry.legacy.legacy_display_filter_tab", "career.entry.legacy.display.filter_tab")
                || !WaitTapAsset(context, visual, "career.entry.legacy.legacy_filter_reset", "career.entry.legacy.filter.reset")) return false;
            for (auto const& raw : config.legacyAttributeSparks)
            {
                auto key = Text::ToLower(raw);
                if (key != "speed" && key != "stamina" && key != "power" && key != "guts" && key != "wit") return false;
                if (!TapRegion(context, visual, "career.entry.legacy.filter." + key)) return false;
            }
            for (auto const& raw : config.legacyAptitudeSparks)
            {
                auto key = Text::ToLower(raw);
                if (key == "short") key = "sprint";
                if (key != "turf" && key != "dirt" && key != "sprint" && key != "mile" && key != "medium"
                    && key != "long" && key != "front" && key != "pace" && key != "late" && key != "end") return false;
                if (!TapRegion(context, visual, "career.entry.legacy.filter." + key)) return false;
            }
            if (!WaitTapAsset(context, visual, "career.entry.legacy.legacy_filter_ok", "career.entry.legacy.filter.ok")) return false;
            TaskEngine::TaskMatchResult asc, desc;
            if (MatchAsset(context, visual, "career.entry.legacy.legacy_sort_asc", "career.entry.legacy.sort", asc))
            {
                if (!context.TapMatch(asc.CenterX(), asc.CenterY(), asc)) return false;
                context.Sleep(250);
            }
            else if (!MatchAsset(context, visual, "career.entry.legacy.legacy_sort_desc", "career.entry.legacy.sort", desc)) return false;
        }
        if (useGuest)
        {
            TaskEngine::TaskMatchResult selected;
            if (!MatchAsset(context, visual, "career.entry.legacy.legacy_guests_tab_selected", "career.entry.legacy.guests.tab", selected)
                && !WaitTapAsset(context, visual, "career.entry.legacy.legacy_guests_tab", "career.entry.legacy.guests.tab")) return false;
        }
        std::vector<TaskEngine::TaskRoi> cells;
        for (int cell = 1; cell <= 4; ++cell)
        {
            auto roi = visual.Roi("career.entry.legacy.cell." + std::to_string(cell));
            if (roi) cells.push_back(*roi);
        }
        auto badgePath = visual.Asset("career.entry.legacy.legacy_trainee_badge");
        if (cells.empty() || badgePath.empty()) return false;
        if (!context.CaptureScreen()) return false;
        std::optional<TaskEngine::TaskMatchResult> selectedCell;
        for (auto const& cell : cells)
        {
            auto badgeRoi = visual.Roi("career.entry.legacy.cell." + std::to_string(&cell - cells.data() + 1), true).value_or(cell);
            auto badge = context.MatchTemplateAdvanced(Paths::ToUtf8(badgePath), visual.Threshold("career.entry.legacy.legacy_trainee_badge"),
                badgeRoi, "MatchTemplate", kReferenceWidth, kReferenceHeight, {});
            if (!badge.found) { selectedCell = TaskEngine::TaskMatchResult{}; selectedCell->found = true;
                selectedCell->x = cell.x; selectedCell->y = cell.y; selectedCell->width = cell.width; selectedCell->height = cell.height;
                selectedCell->referenceWidth = kReferenceWidth; selectedCell->referenceHeight = kReferenceHeight; break; }
        }
        if (!selectedCell) { context.Log("ERROR", "All visible URA Legacy cards are marked as trainee cards."); return false; }
        auto const x = selectedCell->x + selectedCell->width / 2;
        auto const y = selectedCell->y + selectedCell->height / 2;
        if (!context.TapMatch(x, y, *selectedCell)) return false;
        context.Sleep(350);
        if (!WaitTapAsset(context, visual, "career.entry.legacy.legacy_confirm_selection", "career.entry.legacy.confirm_selection")) return false;
        if (useGuest)
        {
            auto const start = std::chrono::steady_clock::now();
            bool borrowConfirmed = false;
            while (std::chrono::steady_clock::now() - start < std::chrono::seconds(10))
            {
                if (!context.CaptureScreen()) return false;
                TaskEngine::TaskMatchResult borrow, done;
                if (MatchAsset(context, visual, "career.entry.legacy.legacy_borrow_confirmation_title", "career.entry.legacy.borrow_confirmation.title", borrow))
                {
                    if (!borrowConfirmed && !WaitTapAsset(context, visual, "career.entry.legacy.legacy_borrow_confirmation_ok", "career.entry.legacy.borrow_confirmation.ok")) return false;
                    borrowConfirmed = true;
                }
                else if (borrowConfirmed && MatchAsset(context, visual,
                    "career.entry.legacy.legacy" + suffix + "_cached_record", "career.entry.legacy.cached" + suffix, done)) return true;
                context.Sleep(200);
            }
            return false;
        }
        const auto start = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - start < std::chrono::seconds(10))
        {
            if (!context.CaptureScreen()) return false;
            TaskEngine::TaskMatchResult done;
            if (MatchAsset(context, visual, "career.entry.legacy.legacy" + suffix + "_cached_record",
                    "career.entry.legacy.cached" + suffix, done)) return true;
            context.Sleep(200);
        }
        return false;
    };
    if (!doSlot(1)) { context.Log("ERROR", "Manual selection of Legacy 1 did not verify."); return false; }
    if (!doSlot(2)) { context.Log("ERROR", "Manual selection of Legacy 2 did not verify."); return false; }
    return WaitTapAsset(context, visual, "career.entry.legacy.legacy_next_enabled", "career.entry.legacy.next");
}

bool SelectLegacy(Career::CareerRuntimeConfig const& config, TaskEngine::ITaskExecutionContext& context)
{
    VisualCatalog visual;
    if (!visual.Load(config)) return false;
    return Text::ToLower(config.legacySelectionMode) == "manual"
        ? LegacyManualSelect(config, context, visual)
        : LegacyAutoSelect(config, context, visual);
}

bool IsRuntimeCareerScreen(std::string const& id)
{
    static const std::array<std::string_view, 6> known{
        "career_main", "training_selection", "training_result", "event_choice", "race_result", "career_complete"};
    return std::any_of(known.begin(), known.end(), [&](auto const value) { return Text::ToLower(id) == value; });
}



CareerDomain::CareerObservation ObserveStable(Career::ICareerObserver& observer,
    TaskEngine::ITaskExecutionContext& context, CareerEntryResult& result,
    std::vector<std::string> const& screenIds, bool allowResume, bool& stoppedOnUnknown)
{
    // Three unknown frames in a row (about 1.5 s) are enough to look for a
    // popup; the caller keeps waiting if nothing can be dismissed.
    constexpr int kUnknownBeforeEscape = 3;
    auto observation = observer.ObserveStableScreens(context, screenIds, allowResume, kUnknownBeforeEscape,
        &stoppedOnUnknown);
    result.lastScreenId = observation.screenId;
    result.cancelled = context.IsCancelled() || observation.screenId == "capture_cancelled";
    return observation;
}

struct ScenarioCard
{
    std::string scenarioId;
    std::string displayName;
    std::string asset;
};

// Scenario Select cards come from entry/profile.json scenarioSelection.scenarios,
// so a new scenario only needs a template, a catalog asset and one entry here.
std::vector<ScenarioCard> ScenarioCards(Json const& selection)
{
    std::vector<ScenarioCard> cards;
    auto const list = selection.find("scenarios");
    if (list == selection.end() || !list->is_array()) return cards;
    for (auto const& item : *list)
    {
        if (!item.is_object()) continue;
        ScenarioCard card{item.value("scenarioId", std::string{}), item.value("displayName", std::string{}),
            item.value("asset", std::string{})};
        if (card.scenarioId.empty() || card.asset.empty()) continue;
        if (card.displayName.empty()) card.displayName = card.scenarioId;
        cards.push_back(std::move(card));
    }
    return cards;
}

} // namespace

void CareerEntryFlow::RegisterActions(Career::CareerRuntimeConfig const& config,
    GameData::UmaGameDatabase const& trainees, GameData::CareerSelectionCatalog const& catalogs,
    TaskEngine::ActionRegistry& registry)
{
    registry.RegisterHandler("SelectUraTrainee", [&config, &trainees](auto const&, auto const&, auto& context) {
        return SelectTrainee(config, trainees, context)
            ? TaskEngine::ActionResult::Success : TaskEngine::ActionResult::Failed;
    });
    registry.RegisterHandler("SelectUraLegacy", [&config](auto const&, auto const&, auto& context) {
        return SelectLegacy(config, context)
            ? TaskEngine::ActionResult::Success : TaskEngine::ActionResult::Failed;
    });
    (void)catalogs;
}

CareerEntryResult CareerEntryFlow::Run(Career::CareerRuntimeConfig const& config,
    Career::CareerVisualResources& resources, Career::ICareerObserver& observer,
    TaskEngine::ITaskExecutionContext& context, const std::vector<std::string>& initialScreens)
{
    CareerEntryResult result;
    // Opening settings may also be resumed after an interrupted start.
    auto const runtimeScreens = RuntimeCandidateScreens(resources);
    auto eligibleScreens = runtimeScreens;
    for (auto const& screen : resources.GetScreens())
        if (IsEntryFlowScreen(resources, screen.screenId)) eligibleScreens.push_back(screen.screenId);
    if (!initialScreens.empty()) eligibleScreens = initialScreens;
    bool supportConfigured = false;
    int tpRestores = 0;
    int scenarioAdvanceAttempts = 0;
    auto const scenarioSelection = resources.GetProfileOptions().value("scenarioSelection", Json::object());
    auto const maxScenarioAdvances = std::clamp(scenarioSelection.value("maxAdvanceAttempts", 8), 1, 32);
    auto const scenarioCards = ScenarioCards(scenarioSelection);
    auto const targetCard = std::find_if(scenarioCards.begin(), scenarioCards.end(), [&](auto const& card) {
        return Text::ToLower(card.scenarioId) == Text::ToLower(resources.GetScenarioId());
    });
    bool allowResume = config.continueExistingCareer;
    // Only the first observation of a fresh start can find a Career already
    // in progress; later runtime screens are reached by the entry itself.
    bool firstObservation = initialScreens.empty();
    int entryRecoveries = 0;
    constexpr int kMaxEntryRecoveries = 6;
    // Roughly the former 30-observation stability budget for slow loading.
    int unknownRounds = 0;
    constexpr int kMaxUnknownRounds = 10;
    for (int step = 0; step < 48; ++step)
    {
        if (context.IsCancelled()) { result.cancelled = true; return result; }
        bool stoppedOnUnknown = false;
        auto const observation = ObserveStable(observer, context, result, eligibleScreens, allowResume,
            stoppedOnUnknown);
        allowResume = false;
        if (result.cancelled || context.IsCancelled()) { result.cancelled = true; return result; }
        auto const& screen = observation.screenId;
        // Final Confirmation has not started the Career yet; every other
        // runtime candidate means one is already underway.
        auto const takenOver = firstObservation && screen != "career_final_confirmation"
            && std::find(runtimeScreens.begin(), runtimeScreens.end(), screen) != runtimeScreens.end();
        if (screen != "unknown") firstObservation = false;
        if (takenOver && !config.allowMidCareerTakeover)
        {
            result.lastScreenId = screen;
            result.error = "A Career is already in progress (" + screen
                + ") and mid-career takeover is disabled. Finish it in the game or enable takeover in the task settings.";
            return result;
        }
        if (takenOver) context.Log("INFO", "A Career is already in progress (" + screen + "); taking over from here.");
        if (screen == "career_final_confirmation" || IsRuntimeCareerScreen(screen))
        { result.runtimeObservation = observation; result.succeeded = true; return result; }
        if (screen != "unknown") unknownRounds = 0;
        if (screen == "unknown" && entryRecoveries < kMaxEntryRecoveries)
        {
            // Login bonuses, notices and stray dialogs can cover Home before
            // entry starts. Press a safe escape control as soon as one is
            // visible, then observe again.
            TaskEngine::ScreenRecoveryRequest request;
            request.scene = "career-entry";
            request.reason = "Career entry could not identify the current screen.";
            request.maxSteps = 1;
            request.timeoutMilliseconds = 5000;
            request.requireStableScreen = true;
            if (context.TryRecoverScreen(request) == TaskEngine::ScreenRecoveryOutcome::Progressed)
            {
                ++entryRecoveries;
                context.Log("WARN", "Sent one escape input during career entry ("
                    + std::to_string(entryRecoveries) + "/" + std::to_string(kMaxEntryRecoveries) + ").");
                continue;
            }
            if (context.IsCancelled()) { result.cancelled = true; return result; }
        }
        // Nothing to dismiss: the page may still be loading.
        // An exhausted stability budget keeps its original meaning: fail.
        if (screen == "unknown" && stoppedOnUnknown && ++unknownRounds < kMaxUnknownRounds) continue;
        if (screen == "unknown" || screen == "capture_failed" || screen == "resource_error")
        { result.error = "Career entry could not identify the current screen safely (" + screen + ")."; return result; }
        if (screen == "home")
        {
            if (!RunAction(result, resources, context, "home", "home.career")) return result;
            eligibleScreens = {"career_continue", "scenario_select"};
        }
        else if (screen == "home_unselected")
        {
            if (!RunAction(result, resources, context, "home_unselected", "home.select")) return result;
            eligibleScreens = {"home"};
        }
        else if (screen == "career_continue")
        {
            if (!RunAction(result, resources, context, screen,
                config.continueExistingCareer ? "career.continue.resume" : "career.continue.delete")) return result;
            eligibleScreens = config.continueExistingCareer ? runtimeScreens
                : std::vector<std::string>{"home", "home_unselected", "scenario_select"};
            allowResume = config.continueExistingCareer;
        }
        else if (screen == "scenario_select")
        {
            if (targetCard == scenarioCards.end())
            {
                result.error = "Scenario Select has no card definition for scenario '"
                    + resources.GetScenarioId() + "' in entry/profile.json scenarioSelection.scenarios.";
                return result;
            }
            auto const frame = context.GetCurrentFrame();
            auto const frameId = frame ? frame->frameId : 0;
            auto const selected = resources.MatchAsset(targetCard->asset, context, frameId);
            if (selected.found)
            {
                context.Log("INFO", targetCard->displayName + " scenario verified; proceeding to Trainee Select.");
                if (!RunAction(result, resources, context, screen, "scenario.next")) return result;
                eligibleScreens = {"trainee_select"};
            }
            else
            {
                if (scenarioAdvanceAttempts >= maxScenarioAdvances)
                {
                    result.error = targetCard->displayName + " was not found after "
                        + std::to_string(maxScenarioAdvances) + " right-arrow advances on Scenario Select.";
                    return result;
                }
                std::string current = "an unknown scenario";
                for (auto const& card : scenarioCards)
                {
                    if (&card == &*targetCard) continue;
                    if (resources.MatchAsset(card.asset, context, frameId).found)
                    { current = card.displayName; break; }
                }
                context.Log("INFO", targetCard->displayName + " is not selected (showing " + current
                    + "); advancing with the right arrow (" + std::to_string(scenarioAdvanceAttempts + 1) + "/"
                    + std::to_string(maxScenarioAdvances) + ").");
                if (!RunAction(result, resources, context, screen, "scenario.next_card")) return result;
                ++scenarioAdvanceAttempts;
                // The carousel wraps around. Re-observe selection after every
                // advance; Next is only valid after the target card is verified.
                eligibleScreens = {"scenario_select"};
            }
        }
        else if (screen == "trainee_select")
        {
            if (!RunAction(result, resources, context, screen, "trainee.pick")) return result;
            // trainee.pick already chains Next in the resource graph.
            eligibleScreens = {"legacy_select"};
        }
        else if (screen == "legacy_select")
        {
            if (!RunAction(result, resources, context, screen, "legacy.choose")) return result;
            eligibleScreens = {"support_select", "support_autofill_confirmation", "support_ready"};
        }
        else if (screen == "support_select" || (screen == "support_ready"
            && !supportConfigured && config.supportDeckMode != "auto"))
        {
            GameData::CareerSelectionCatalog catalogs(config.resourceDirectory);
            std::string catalogError;
            if (!catalogs.Load(catalogError)) { result.error = catalogError; return result; }
            if (!ConfigureSupportDeck(config, catalogs, resources, context, result))
            {
                if (result.error.empty()) result.error = "Support deck setup was not verified.";
                return result;
            }
            supportConfigured = true;
            eligibleScreens = config.supportDeckMode == "auto"
                ? std::vector<std::string>{"support_autofill_confirmation", "support_ready", "career_final_confirmation", "career_tp_restore_prompt"}
                : std::vector<std::string>{"career_final_confirmation", "career_tp_restore_prompt"};
        }
        else if (screen == "support_autofill_confirmation")
        {
            if (!RunAction(result, resources, context, screen, "support.autofill_ok")) return result;
            eligibleScreens = {"support_ready", "career_final_confirmation", "career_tp_restore_prompt"};
        }
        else if (screen == "support_ready")
        {
            if (!RunAction(result, resources, context, screen, "support.start")) return result;
            eligibleScreens = {"career_final_confirmation", "career_tp_restore_prompt"};
        }
        else if (screen == "career_tp_restore_prompt")
        {
            if (!config.autoRestoreTp)
            {
                result.error = "Insufficient TP to start Career; automatic TP restoration is disabled.";
                return result;
            }
            if (tpRestores >= 2)
            {
                result.error = "TP is still insufficient after two Toughness 30 restorations; stopping.";
                return result;
            }
            context.Log("INFO", "Insufficient TP; restoring with one Toughness 30.");
            if (!RunAction(result, resources, context, screen, "tp.restore")) return result;
            ++tpRestores;
            context.Log("INFO", "Toughness 30 confirmed; returning to Career entry.");
            // The recovery graph verifies Close before returning. Re-enter the
            // normal Start action without rebuilding the configured deck.
            eligibleScreens = {"support_ready"};
            supportConfigured = true;
        }
        else if (!IsEntryFlowScreen(resources, screen))
        {
            // Hand off only a screen loaded from the pinned Career resource
            // snapshot. An arbitrary observer ID is not proof that entry is
            // complete and must never become a success-shaped fallback.
            if (resources.FindScreen(screen) == nullptr)
            {
                result.error = "Career entry observed an unregistered screen and cannot safely hand it to the runtime: " + screen;
                return result;
            }
            result.runtimeObservation = observation;
            result.succeeded = true;
            return result;
        }
    }
    result.lastScreenId = "entry_budget_exhausted";
    result.error = "Career entry did not reach Final Confirmation within 48 verified transitions.";
    return result;
}

} // namespace UmaAssistant::GameTasks
