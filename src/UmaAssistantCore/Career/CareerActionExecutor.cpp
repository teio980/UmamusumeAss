#include "CareerActionExecutor.hpp"
#include "Common/Text.hpp"
#include "UmaAssistantCore/Career/CareerCatalog.hpp"
#include "CareerFrameEvidence.hpp"
#include "Flows/CareerClawMachineFlow.hpp"
#include "Flows/CareerSkillLearningFlow.hpp"
#include "UmaAssistantCore/CareerDomain/CareerCalendar.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace UmaAssistant::Career
{

namespace
{

std::optional<std::string> OnlyAction(const CareerVisualScreenDefinition* screen)
{
    if (!screen || screen->actions.size() != 1)
        return std::nullopt;
    return screen->actions.begin()->second.semanticId;
}

// A turn changes its date, countdown or energy. Only readings present on both
// pages count; with no comparable turn evidence the page is not called stale.
bool IsUnchangedMain(const CareerDomain::CareerObservation& before,
    const CareerDomain::CareerObservation& after)
{
    bool compared = false;
    const auto unchanged = [&compared](const auto& left, const auto& right, int tolerance) {
        if (!left.IsReliable() || !right.IsReliable()) return true;
        compared = true;
        return std::abs(left.Value() - right.Value()) <= tolerance;
    };
    return unchanged(before.turnIndexEvidence, after.turnIndexEvidence, 0)
        && unchanged(before.turnsToGoalEvidence, after.turnsToGoalEvidence, 0)
        && unchanged(before.energyPercent, after.energyPercent, 2)
        && compared;
}

// Same screen, same geometry, different authored page-state signature.
bool PageSignatureChanged(const CareerDomain::CareerObservation& before, const CareerDomain::CareerObservation& after)
{
    const auto& a = before.pageStateEvidence;
    const auto& b = after.pageStateEvidence;
    return a && b && a->frameWidth == b->frameWidth && a->frameHeight == b->frameHeight
        && a->sessionGeneration == b->sessionGeneration && a->geometryGeneration == b->geometryGeneration
        && a->signature != b->signature;
}

// A reliable turn counter or the event title/id/state differs between frames.
bool TurnOrEventChanged(const CareerDomain::CareerObservation& before, const CareerDomain::CareerObservation& after)
{
    const auto differs = [](const auto& x, const auto& y) { return x && y && *x != *y; };
    return (before.turnIndexEvidence.IsReliable() && after.turnIndexEvidence.IsReliable()
               && before.turnIndexEvidence.Value() != after.turnIndexEvidence.Value())
        || differs(before.eventTitle, after.eventTitle) || differs(before.eventId, after.eventId)
        || differs(before.eventStateSignature, after.eventStateSignature);
}

} // namespace

CareerActionExecutor::CareerActionExecutor()
    : CareerActionExecutor(CareerRuntimeConfig{})
{
}

CareerActionExecutor::CareerActionExecutor(std::shared_ptr<CareerVisualResources> resources)
    : m_resources(std::move(resources))
{
    m_skillLearningFlow = std::make_shared<CareerSkillLearningFlow>(m_config, m_resources);
    if (m_resources)
        m_observer = std::make_shared<CareerScreenObserver>(m_resources);
}

CareerActionExecutor::CareerActionExecutor(
    const CareerRuntimeConfig& config,
    std::shared_ptr<CareerVisualResources> resources)
    : m_resources(std::move(resources))
    , m_observer(m_resources ? std::make_shared<CareerScreenObserver>(m_resources) : nullptr)
    , m_config(config)
{
    m_skillLearningFlow = std::make_shared<CareerSkillLearningFlow>(m_config, m_resources);
}

CareerActionExecutor::CareerActionExecutor(
    const CareerRuntimeConfig& config,
    TaskEngine::ActionRegistry actionRegistry)
    : m_resources(std::make_shared<CareerVisualResources>(config, std::move(actionRegistry)))
    , m_observer(std::make_shared<CareerScreenObserver>(m_resources))
    , m_config(config)
{
    m_skillLearningFlow = std::make_shared<CareerSkillLearningFlow>(m_config, m_resources);
}

ActionExecutionStatus CareerActionExecutor::Execute(
    const CareerDomain::ActionIntent& intent,
    const CareerDomain::CareerObservation& observation,
    TaskEngine::ITaskExecutionContext& context)
{
    m_raceRetryDeclined.reset();
    m_lastActionOutcome.reset();
    m_actionHandoff.reset();
    m_transitionContext = CareerTransitionPolicy::FromObservation(observation.screenId, m_transitionContext);
    if (intent.kind == CareerDomain::ActionIntentKind::Race
        && (Text::ToLower(observation.screenId) == "career_main" || Text::ToLower(observation.screenId) == "race_day"))
        m_raceStrategyConfigured = false;
    if (m_observer) m_observer->RememberObservation(observation);
    TaskEngine::TaskGraphRunOptions observedOptions;
    const auto observedScreen = Text::ToLower(observation.screenId);
    const bool turnConfirmation = observedScreen == "recreation_confirmation"
        || observedScreen == "infirmary_confirmation" || observedScreen == "rest_confirmation"
        || observedScreen == "summer_rest_confirmation";
    const bool openingTurnAction = observedScreen == "career_main"
        && (intent.kind == CareerDomain::ActionIntentKind::Rest
            || intent.kind == CareerDomain::ActionIntentKind::Infirmary
            || intent.kind == CareerDomain::ActionIntentKind::Recreation);
    if (openingTurnAction) m_turnSourceMain = observation;
    else if (observedScreen == "career_main") m_turnSourceMain.reset();
    const bool recreationSelection = observedScreen == "recreation_selection"
        && intent.kind == CareerDomain::ActionIntentKind::Recreation;
    observedOptions.traceTurnActionTiming = turnConfirmation || openingTurnAction || recreationSelection;
    const bool reusablePage = observedScreen != "career_main" && observedScreen != "training_selection"
        && observedScreen != "race_runner" && observedScreen != "career_skills"
        && observedScreen.find("claw_machine") == std::string::npos;
    if (observedOptions.traceTurnActionTiming || reusablePage)
    {
        if (const auto frame = CurrentConfirmedCareerFrame(observation, context))
        {
            observedOptions.initialFrame = frame;
            observedOptions.initialFrameValidUntil = observation.visualFrameEvidence->capturedAt + std::chrono::seconds(1);
        }
    }
    // Last chance to spend Skill Pts: buy the configured skills still missing.
    if (observedScreen == "complete_career_entry" && !intent.scenarioAction && !m_completeCareerSkillsDone
        && !m_config.normalSkillIds.empty() && Text::ToLower(m_config.careerMode) != "independent")
    {
        m_completeCareerSkillsDone = true;
        const auto status = m_skillLearningFlow
            ? m_skillLearningFlow->RunBeforeCompleteCareer(context) : ActionExecutionStatus::Failed;
        if (status != ActionExecutionStatus::Success)
            return status;
    }
    if (Text::ToLower(observation.screenId) == "race_day"
        && intent.kind == CareerDomain::ActionIntentKind::Race
        && !m_config.normalSkillIds.empty()
        && Text::ToLower(m_config.careerMode) != "independent")
    {
        const auto status = m_skillLearningFlow
            ? m_skillLearningFlow->RunBeforeRace(context) : ActionExecutionStatus::Failed;
        if (status != ActionExecutionStatus::Success)
            return status;
        return ExecuteAction(observation.screenId, "race.open_list", context);
    }
    if (Text::ToLower(observation.screenId) == "career_skills")
    {
        if (!m_resources) return ActionExecutionStatus::Failed;
        const bool returned = m_skillLearningFlow
            && m_skillLearningFlow->ReturnToRaceDay(context);
        return returned ? ActionExecutionStatus::Success
            : context.IsCancelled() ? ActionExecutionStatus::Cancelled : ActionExecutionStatus::Failed;
    }
    if (observedScreen == "race_runner"
        && intent.kind == CareerDomain::ActionIntentKind::Race)
    {
        auto lineup = Text::ToLower(intent.tactic);
        if (lineup.empty())
            lineup = Text::ToLower(m_config.normalLineupStrategy);
        if (lineup != "front" && lineup != "pace" && lineup != "late" && lineup != "end")
        {
            context.Log("ERROR", "Race intent or normal-mode configuration has no resource-defined lineup action.");
            return ActionExecutionStatus::Failed;
        }
        if (!m_raceStrategyConfigured)
        {
            const auto strategy = ExecuteAction(observation.screenId, "strategy.apply." + lineup, context);
            if (strategy != ActionExecutionStatus::Success) return strategy;
            m_raceStrategyConfigured = true;
        }
        // Prefer View Results on the verified runner page;
        // only its locked state routes through entry.start and playback.
        return ExecuteAction(observation.screenId, "entry.view_results", context);
    }
    if (Text::ToLower(observation.screenId).find("claw_machine") != std::string::npos)
    {
        CareerClawMachineFlow clawFlow(m_resources);
        const auto result = clawFlow.Run(context, Text::ToLower(observation.screenId) == "claw_machine_result");
        if (result.status != ActionExecutionStatus::Success)
            context.Log("ERROR", "Claw machine flow failed: " + result.error);
        return result.status;
    }
    if (Text::ToLower(observation.screenId) == "training_selection"
        && intent.kind == CareerDomain::ActionIntentKind::Training)
    {
        auto type = Text::ToLower(intent.trainingType);
        if (type == "intelligence") type = "wit";
        if (!type.empty())
        {
            const std::string raisedTask = "training_selection_" + type + "_raised_probe";
            const auto* normalTask = m_resources
                ? m_resources->FindExecutionTask("training_selection_training_" + type) : nullptr;
            const auto selectedMarker = m_resources
                ? m_resources->MatchExecutionTask("training_selection_selected_chevron", context)
                : TaskEngine::TaskMatchResult{};
            // A broad raised-icon search can match background in another card.
            // Only take the single-click path when the selected chevron is in
            // the target column; otherwise use the normal select/raised chain.
            const bool targetSelected = normalTask && normalTask->roi && normalTask->roi->size() >= 4
                && selectedMarker.found
                && selectedMarker.CenterX() >= (*normalTask->roi)[0]
                && selectedMarker.CenterX() < (*normalTask->roi)[0] + (*normalTask->roi)[2];
            if (targetSelected && m_resources->MatchExecutionTask(raisedTask, context).found)
            {
                return ExecuteTask(observation.screenId, "training." + type, raisedTask, context);
            }
        }
    }
    if (observedScreen == "event_choice" && intent.kind == CareerDomain::ActionIntentKind::SelectEventOption)
        return SelectEventChoice(intent, observation, context, observedOptions);
    if (intent.scenarioAction)
        if (const auto status = TapListRow(intent, observation, context))
            return *status;
    const auto semantic = ResolveSemanticAction(intent, observation);
    if (!semantic)
    {
        context.Log("ERROR", "No resource-defined career action for screen '" + observation.screenId
            + "' and intent '" + intent.reason + "'.");
        return context.IsCancelled() ? ActionExecutionStatus::Cancelled : ActionExecutionStatus::Failed;
    }
    return ExecuteAction(observation.screenId, *semantic, context, observedOptions);
}

ActionExecutionStatus CareerActionExecutor::ExecuteTask(
    const std::string& screenId,
    const std::string& semanticId,
    const std::string& taskName,
    TaskEngine::ITaskExecutionContext& context,
    const TaskEngine::TaskGraphRunOptions& options)
{
    if (context.IsCancelled())
        return ActionExecutionStatus::Cancelled;
    if (!m_resources || !m_resources->IsReady())
    {
        context.Log("ERROR", "Career visual resources are unavailable; refusing to tap.");
        return ActionExecutionStatus::Failed;
    }

    context.Log("INFO", "Running profile action " + screenId + "." + semanticId
        + " (task " + taskName + ").");
    auto runOptions = options;
    const auto& definition = m_resources->GetExecutionDefinition();
    for (const auto& [name, task] : definition.tasks)
    {
        if (task.postDelay != 650 && task.postDelay != 700) continue;
        const auto next = std::find_if(task.next.begin(), task.next.end(), [&](const auto& candidate) {
            return definition.TryGetTask(candidate) != nullptr;
        });
        const auto* successor = next == task.next.end() ? nullptr : definition.TryGetTask(*next);
        // Keep 300 ms for the UI to settle before visual transition recognition.
        // Unguarded coordinate sequences still need their authored pacing.
        const bool visualSuccessor = successor
            && ((successor->templatePath && !successor->templatePath->empty())
                || (successor->targetText && !successor->targetText->empty()));
        if (!successor || visualSuccessor)
            runOptions.postDelayOverrides.try_emplace(name, 300);
    }
    const auto result = m_resources->RunTask(taskName, context, runOptions);
    if (context.IsCancelled() || result.status == TaskEngine::TaskGraphStatus::Cancelled)
        return ActionExecutionStatus::Cancelled;
    // Opening a turn dialog cannot consume a turn until its confirmation is
    // clicked. A missing entry marker means no input was sent: let the
    // coordinator identify the current page instead of waiting for a dialog.
    const bool openingTurnDialog = Text::ToLower(screenId) == "career_main"
        && (semanticId == "action.rest" || semanticId == "action.summer_rest"
            || semanticId == "action.infirmary" || semanticId == "action.recreation");
    if (openingTurnDialog && result.status == TaskEngine::TaskGraphStatus::TimedOut
        && Text::ToLower(result.finalTask) == Text::ToLower(taskName))
    {
        context.Log("WARNING", "Career Main action marker disappeared before input; re-observing the current page.");
        return ActionExecutionStatus::Reobserve;
    }
    if (result.status == TaskEngine::TaskGraphStatus::Success
        || result.status == TaskEngine::TaskGraphStatus::Completed)
    {
        std::string outcomeValue;
        if (const auto* finalTask = m_resources->FindExecutionTask(result.finalTask);
            finalTask && finalTask->outcome)
        {
            m_lastActionOutcome = *finalTask->outcome;
            outcomeValue = *finalTask->outcome;
            const auto outcome = Text::ToLower(*finalTask->outcome);
            if (outcome == "race.retry.declined")
                m_raceRetryDeclined = true;
            else if (outcome == "race.retry.accepted")
            {
                m_raceRetryDeclined = false;
                m_raceStrategyConfigured = false;
            }
        }
        m_transitionContext = CareerTransitionPolicy::AfterAction(m_transitionContext, screenId, semanticId, outcomeValue);
        m_actionHandoff = CareerActionHandoff{m_transitionContext, {}, {}};
        // This terminal task observed the destination after the click. A
        // ClickSelf frame predates its input and must never seed the next page.
        if (Text::ToLower(outcomeValue) == "training.selection.confirmed")
            m_actionHandoff->frame = context.GetCurrentFrame();
        m_handoffCreated = std::chrono::steady_clock::now();
        return ActionExecutionStatus::Success;
    }
    context.Log("ERROR", "Career profile action failed: " + result.errorMessage);
    return ActionExecutionStatus::Failed;
}

// Event options stack upward from the dialogue box, one slot every 165 px; the
// last option always sits in the lowest slot. Each starts with a hoof glyph
// (green, yellow, pink, ...) whose shape matches the green template in gray.
ActionExecutionStatus CareerActionExecutor::SelectEventChoice(
    const CareerDomain::ActionIntent& intent,
    const CareerDomain::CareerObservation& observation,
    TaskEngine::ITaskExecutionContext& context,
    const TaskEngine::TaskGraphRunOptions& options)
{
    constexpr int kLowestSlotCenterY = 1117;
    constexpr int kSlotSpacing = 165;
    constexpr int kMaxSlots = 5;
    constexpr double kHoofThreshold = 0.7;
    const auto authoredOption = observation.eventActionId == std::optional<std::string>{"event.choice_second"} ? 2 : 1;
    const auto fallback = [&](int option) {
        return ExecuteAction(observation.screenId, option == 2 ? "event.choice_second" : "event.choice_first",
            context, options);
    };
    const auto* hoof = m_resources ? m_resources->FindExecutionTask("event_choice_event_choice_first") : nullptr;
    if (!hoof || !hoof->templatePath) return fallback(authoredOption);
    if (!context.CaptureScreen())
        return context.IsCancelled() ? ActionExecutionStatus::Cancelled : ActionExecutionStatus::Failed;

    std::vector<TaskEngine::TaskMatchResult> slots;  // Index 0 is the lowest option.
    for (int slot = 0; slot < kMaxSlots; ++slot)
    {
        const int center = kLowestSlotCenterY - slot * kSlotSpacing;
        const auto match = context.MatchTemplateAdvanced(*hoof->templatePath, kHoofThreshold,
            TaskEngine::TaskRoi{25, center - 65, 120, 130}, "MatchTemplate", 900, 1600, {});
        if (!match.found) break;
        slots.push_back(match);
    }
    const int visible = static_cast<int>(slots.size());
    if (visible == 0)
    {
        context.Log("WARNING", "No event options were found on screen; using the authored event action.");
        return fallback(authoredOption);
    }

    int option = intent.optionIndex;
    if (intent.eventChoiceCount > 0 && visible != intent.eventChoiceCount)
    {
        context.Log("INFO", "The event shows " + std::to_string(visible) + " option(s) but the database lists "
            + std::to_string(intent.eventChoiceCount) + "; choosing option " + std::to_string(authoredOption)
            + " on this page.");
        option = authoredOption;
    }
    if (option < 1 || option > visible)
    {
        context.Log("WARNING", "Event option " + std::to_string(option) + " is not on screen ("
            + std::to_string(visible) + " shown); choosing option 1.");
        option = 1;
    }
    const auto& target = slots[static_cast<std::size_t>(visible - option)];
    context.Log("INFO", "Selecting event option " + std::to_string(option) + " of " + std::to_string(visible) + ".");
    if (!context.TapMatch(target.CenterX(), target.CenterY(), target))
        return context.IsCancelled() ? ActionExecutionStatus::Cancelled : ActionExecutionStatus::Failed;
    context.Sleep(300);
    if (context.IsCancelled()) return ActionExecutionStatus::Cancelled;
    const std::string semantic = option == 1 ? "event.choice_first" : "event.choice_second";
    m_transitionContext = CareerTransitionPolicy::AfterAction(m_transitionContext, observation.screenId, semantic, {});
    m_actionHandoff = CareerActionHandoff{m_transitionContext, {}, {}};
    m_handoffCreated = std::chrono::steady_clock::now();
    return ActionExecutionStatus::Success;
}

// Taps the point an action such as "shop.item_2" declares inside a list row.
// Empty when the action is not a row action of this screen.
std::optional<ActionExecutionStatus> CareerActionExecutor::TapListRow(
    const CareerDomain::ActionIntent& intent,
    const CareerDomain::CareerObservation& observation,
    TaskEngine::ITaskExecutionContext& context)
{
    const auto* screen = m_resources ? m_resources->FindScreen(observation.screenId) : nullptr;
    if (!screen || !screen->rows) return std::nullopt;
    for (std::size_t row = 0; row < observation.listRowPositions.size(); ++row)
        for (const auto& action : screen->rows->actions)
        {
            if (CareerObservationReader::RowSemanticId(action.semanticId, row + 1) != intent.customActionName) continue;
            if (!context.CaptureScreen())
                return context.IsCancelled() ? ActionExecutionStatus::Cancelled : ActionExecutionStatus::Failed;
            // The list must still be where the decision read it.
            const auto rows = m_resources->FindRows(*screen->rows, context);
            const auto target = std::find_if(rows.begin(), rows.end(), [&](const auto& match) {
                return std::abs(match.y - observation.listRowPositions[row]) <= 6;
            });
            if (target == rows.end())
            {
                context.Log("WARNING", "List moved before " + intent.customActionName + "; reading it again.");
                return ActionExecutionStatus::Reobserve;
            }
            context.Log("INFO", "Tapping list row action " + observation.screenId + "." + intent.customActionName + ".");
            if (!context.TapMatch(action.x, action.y + target->y - screen->rows->anchorY, *target))
                return context.IsCancelled() ? ActionExecutionStatus::Cancelled : ActionExecutionStatus::Failed;
            context.Sleep(300);
            if (context.IsCancelled()) return ActionExecutionStatus::Cancelled;
            m_transitionContext = CareerTransitionPolicy::AfterAction(
                m_transitionContext, observation.screenId, intent.customActionName, {});
            m_actionHandoff = CareerActionHandoff{m_transitionContext, {}, {}};
            m_handoffCreated = std::chrono::steady_clock::now();
            return ActionExecutionStatus::Success;
        }
    return std::nullopt;
}

ActionExecutionStatus CareerActionExecutor::ExecuteAction(
    const std::string& screenId,
    const std::string& semanticId,
    TaskEngine::ITaskExecutionContext& context,
    const TaskEngine::TaskGraphRunOptions& options)
{
    if (context.IsCancelled())
        return ActionExecutionStatus::Cancelled;
    if (!m_resources || !m_resources->IsReady())
    {
        context.Log("ERROR", "Career visual resources are unavailable; refusing to tap.");
        return ActionExecutionStatus::Failed;
    }
    const auto* action = m_resources->FindAction(screenId, semanticId);
    if (!action || !action->valid)
    {
        context.Log("ERROR", "Career visual action is unavailable: " + screenId + "." + semanticId);
        return ActionExecutionStatus::Failed;
    }

    return ExecuteTask(screenId, semanticId, action->taskName, context, options);
}

bool CareerActionExecutor::ConfirmCompletion(
    const CareerDomain::ActionIntent& intent,
    const CareerDomain::CareerObservation& observation,
    TaskEngine::ITaskExecutionContext& context)
{
    m_confirmedObservation.reset();
    if (!m_observer || observation.screenId.empty() || observation.screenId == "unknown")
    {
        context.Log("ERROR", "Cannot confirm a career action without a recognized source screen.");
        return false;
    }

    constexpr int pollMs = 250;
    m_observer->RememberObservation(observation);
    auto transition = m_actionHandoff && m_actionHandoff->transition.sourceScreenId == Text::ToLower(observation.screenId)
        ? m_actionHandoff->transition
        : CareerTransitionPolicy::AfterAction(CareerTransitionPolicy::FromObservation(observation.screenId, m_transitionContext), observation.screenId,
            ResolveSemanticAction(intent, observation).value_or(""));
    // A scenario interrupt popup has no URA contract; it returns to the turn
    // or continues to the screens it declares as next.
    // A scenario action on a shared screen (e.g. opening a scenario menu from
    // Career Main) has no URA contract either: the turn destinations include
    // every scenario popup that appears with them.
    if (transition.phase == CareerTransitionPhase::Unknown && intent.scenarioAction)
        if (const auto* source = m_resources ? m_resources->FindScreen(observation.screenId) : nullptr;
            !source || !source->interrupt)
            transition = CareerTransitionPolicy::WithTurnDestinations(transition);
    if (transition.phase == CareerTransitionPhase::Unknown && m_resources)
        if (const auto* source = m_resources->FindScreen(observation.screenId); source && source->interrupt)
        {
            transition = CareerTransitionPolicy::WithTurnDestinations(transition);
            for (const auto& next : source->next)
                if (std::find(transition.candidates.begin(), transition.candidates.end(), next) == transition.candidates.end())
                    transition.candidates.push_back(next);
        }
    if (transition.phase == CareerTransitionPhase::Unknown)
    {
        context.Log("ERROR", "No local transition contract for " + observation.screenId + "." + transition.semanticActionId);
        return false;
    }
    // Row taps and actions such as scrolling keep their list screen open.
    const bool staysOnScreen = [&] {
        const auto* screen = intent.scenarioAction && m_resources ? m_resources->FindScreen(observation.screenId) : nullptr;
        if (!screen) return false;
        if (const auto* action = m_resources->FindAction(observation.screenId, intent.customActionName))
            return action->staysOnScreen;
        return screen->rows.has_value();
    }();
    bool const raceTransition = transition.retryUnchangedRaceEntry;
    int const timeoutMs = transition.timeoutMs;
    int const maxPolls = timeoutMs / pollMs;
    auto seed = m_actionHandoff && std::chrono::steady_clock::now() - m_handoffCreated < std::chrono::seconds(1)
        ? m_actionHandoff->frame : std::shared_ptr<const TaskEngine::TaskFrameSnapshot>{};
    bool entryRetried = false;
    bool unchangedRewardsSettled = false;
    int observations = 0;
    std::string lastObservedId = "unknown";
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    const auto source = Text::ToLower(observation.screenId);
    const bool openingTurnDialog = (source == "career_main"
        && (intent.kind == CareerDomain::ActionIntentKind::Rest
            || intent.kind == CareerDomain::ActionIntentKind::Infirmary
            || intent.kind == CareerDomain::ActionIntentKind::Recreation))
        || source == "recreation_selection";
    const bool committingTurn = source == "rest_confirmation" || source == "summer_rest_confirmation"
        || source == "infirmary_confirmation" || source == "recreation_confirmation";
    // Counted in observations (each needs two captures), so a missed OK tap
    // still returns to the coordinator instead of failing the career.
    constexpr int maxStaleMainObservations = 15;
    constexpr int recoveryProbeAfter = 8;
    int staleMainObservations = 0;
    auto dialogProbe = transition;
    if (openingTurnDialog)
        std::erase(dialogProbe.candidates, source);
    const auto recoveryTransition = CareerTransitionPolicy::WithTurnDestinations(transition);
    const auto accept = [&](const CareerDomain::CareerObservation& current) {
        m_confirmedObservation = current;
        if (m_actionHandoff) m_actionHandoff->observation = current;
        return true;
    };
    for (int poll = 0; poll < maxPolls && !context.IsCancelled()
        && std::chrono::steady_clock::now() < deadline; ++poll)
    {
        if (poll > 0) context.Sleep(pollMs);
        if (context.IsCancelled())
            return false;
        // First look only for the expected dialog/outing selection. Reading
        // the old Main's date, goal and energy cannot confirm this action.
        // Preserve the original source-page checks on subsequent polls.
        // A dialog that never opens can mean the previous turn was still
        // finishing. Accept its destinations rather than time out behind them.
        const bool recoveryProbe = openingTurnDialog && poll >= recoveryProbeAfter;
        if (recoveryProbe)
        {
            auto policy = m_observer->GetObservationPolicy();
            policy.goalProbeArmed = true;
            m_observer->SetObservationPolicy(policy);
        }
        const auto current = m_observer->ObserveTransition(context,
            recoveryProbe ? recoveryTransition
                : openingTurnDialog && poll == 0 && !dialogProbe.candidates.empty() ? dialogProbe : transition,
            std::move(seed));
        seed.reset();
        ++observations;
        lastObservedId = current.screenId;
        if (current.screenId == "resource_error" || current.screenId == "capture_cancelled")
            return false;
        if (current.screenId == "capture_failed") continue;
        if (current.screenId != "unknown" && Text::ToLower(current.screenId) != Text::ToLower(observation.screenId))
        {
            if (committingTurn && Text::ToLower(current.screenId) == "career_main" && m_turnSourceMain
                && IsUnchangedMain(*m_turnSourceMain, current)
                && ++staleMainObservations < maxStaleMainObservations)
            {
                if (staleMainObservations == 1)
                    context.Log("DEBUG", "Career Main still shows the state before " + source
                        + "; waiting for the turn to finish.");
                continue;
            }
            if (staleMainObservations >= maxStaleMainObservations)
                context.Log("WARNING", "Career Main did not change after " + source + "; deciding again.");
            context.Log("INFO", "Career action transition observed: " + observation.screenId
                + " -> " + current.screenId);
            m_confirmedObservation = current;
            if (m_actionHandoff)
            {
                m_actionHandoff->observation = current;
                if (recoveryProbe && std::find(transition.candidates.begin(), transition.candidates.end(),
                        Text::ToLower(current.screenId)) == transition.candidates.end())
                    m_actionHandoff->transition = recoveryTransition;
            }
            return true;
        }
        if (current.screenId == observation.screenId)
        {
            if (staysOnScreen) return accept(current);
            const bool pageStateChanged = PageSignatureChanged(observation, current);
            // Rewards contains several pages with the same header and Next
            // button. Let the coordinator run the matched Next action again;
            // neither a changed title nor a changed page signature is needed.
            // Evolved skills likewise share one animated page.
            if ((source == "rewards" && transition.semanticActionId == "rewards.next")
                || (source == "skill_evolved" && transition.semanticActionId == "skill_evolved.tap"))
            {
                // Identical reward pages can legitimately follow each other.
                // If capture is fast, retain the old minimum pacing only for
                // this ambiguous case, then verify fresh frames before retry.
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - m_handoffCreated).count();
                if (!pageStateChanged && !unchangedRewardsSettled && elapsed < 650)
                {
                    unchangedRewardsSettled = true;
                    context.Sleep(static_cast<int>(650 - elapsed));
                    continue;
                }
                context.Log("INFO", source == "rewards"
                    ? "Rewards Next is still available; continuing to advance rewards."
                    : "Evolved skill is still shown; tapping again.");
                return accept(current);
            }
            if (raceTransition && !entryRetried && current.consecutiveFramesIdentical)
            {
                // ObserveScreens confirmed identical complete frames. The
                // action graph must also rematch its button before this retry.
                context.Log("INFO", "Race transition is unchanged in two frames; retrying its verified action once.");
                entryRetried = true;
                if (Execute(intent, current, context) != ActionExecutionStatus::Success) return false;
                continue;
            }
            if (!raceTransition && (pageStateChanged || TurnOrEventChanged(observation, current)))
            {
                context.Log("INFO", "Career action state transition observed within " + current.screenId + ".");
                return accept(current);
            }
        }
    }
    context.Log("ERROR", context.IsCancelled()
        ? "Career action transition confirmation was cancelled."
        : "Career action produced no resource-confirmed screen transition after "
            + std::to_string(observations) + " observations (window " + std::to_string(timeoutMs)
            + " ms, source " + observation.screenId + ", last " + lastObservedId + ").");
    return false;
}

std::optional<CareerDomain::CareerObservation> CareerActionExecutor::TakeConfirmedObservation()
{
    auto result = std::move(m_confirmedObservation);
    m_confirmedObservation.reset();
    return result;
}

void CareerActionExecutor::ResetAfterRecovery() noexcept
{
    m_turnSourceMain.reset();
    m_confirmedObservation.reset();
    m_raceRetryDeclined.reset();
    m_lastActionOutcome.reset();
    m_actionHandoff.reset();
    m_transitionContext = {};
    m_raceStrategyConfigured = false;
    if (m_observer)
        m_observer->ResetForRecovery();
}

std::optional<CareerActionHandoff> CareerActionExecutor::TakeActionHandoff()
{
    auto result = std::move(m_actionHandoff);
    m_actionHandoff.reset();
    return result;
}

std::optional<bool> CareerActionExecutor::TakeRaceRetryDeclined()
{
    auto result = m_raceRetryDeclined;
    m_raceRetryDeclined.reset();
    return result;
}

void CareerActionExecutor::SetObservationPolicy(const CareerObservationPolicy& policy) noexcept
{
    if (m_observer) m_observer->SetObservationPolicy(policy);
}

std::optional<std::string> CareerActionExecutor::TakeLastActionOutcome()
{
    auto result = m_lastActionOutcome;
    m_lastActionOutcome.reset();
    return result;
}

void CareerActionExecutor::ClearLearnedSkills(const std::string& deviceKey)
{
    if (m_skillLearningFlow)
        m_skillLearningFlow->ClearLearnedSkills(deviceKey);
}

std::optional<CareerDomain::CareerRaceResultObservation> CareerActionExecutor::MatchRaceResult(
    const CareerDomain::CareerRaceResultExpectation& expectation,
    TaskEngine::ITaskExecutionContext& context)
{
    if (!m_resources || !m_resources->IsReady() || expectation.raceId.empty()
        || expectation.runtimeFrameCatalogId.empty() || expectation.expectedPlacement <= 0
        || !std::isfinite(expectation.confidence) || expectation.confidence <= 0.0
        || expectation.confidence > 1.0)
    {
        context.Log("ERROR", "Race result expectation is incomplete; refusing to advance without a verified outcome.");
        return std::nullopt;
    }

    const auto capture = m_resources->ResolveCollectionAsset(expectation.runtimeFrameCatalogId);
    const auto placement = m_resources->ResolveCollectionAsset(
        "career.runtime_frame:race_result_placement_" + std::to_string(expectation.expectedPlacement));
    const auto* region = m_resources->FindRegion("career.race.result.runtime_frame_match");
    if (!capture || !placement || !region || !region->is_object() || !region->contains("threshold")
        || !(*region)["threshold"].is_number() || !region->contains("metadata")
        || !(*region)["metadata"].is_object())
    {
        context.Log("ERROR", "Race result capture or authored runtime-frame match policy is missing.");
        return std::nullopt;
    }

    const auto& metadata = (*region)["metadata"];
    if (!metadata.contains("maximumConfidence") || !metadata["maximumConfidence"].is_number()
        || !metadata.contains("waitTimeoutMs") || !metadata["waitTimeoutMs"].is_number_integer()
        || !metadata.contains("pollIntervalMs") || !metadata["pollIntervalMs"].is_number_integer())
    {
        context.Log("ERROR", "Race result match policy has incomplete timeout/confidence metadata.");
        return std::nullopt;
    }
    const double minimumConfidence = (*region)["threshold"].get<double>();
    const double maximumConfidence = metadata["maximumConfidence"].get<double>();
    const int timeoutMs = metadata["waitTimeoutMs"].get<int>();
    const int pollIntervalMs = metadata["pollIntervalMs"].get<int>();
    if (!std::isfinite(minimumConfidence) || !std::isfinite(maximumConfidence)
        || minimumConfidence < 0.0 || maximumConfidence > 1.0
        || minimumConfidence > maximumConfidence || timeoutMs <= 0 || pollIntervalMs <= 0)
    {
        context.Log("ERROR", "Race result match policy values are invalid.");
        return std::nullopt;
    }
    const double threshold = std::clamp(expectation.confidence, minimumConfidence, maximumConfidence);

    // Race title and placement badge are small crops; neither may fall back to
    // a full-frame search.
    const auto parseRoi = [&context](const nlohmann::json& owner, const char* key)
        -> std::optional<TaskEngine::TaskRoi>
    {
        const auto bounds = owner.contains(key) ? owner[key] : nlohmann::json{};
        if (!bounds.is_array() || bounds.size() < 4
            || !std::all_of(bounds.begin(), bounds.begin() + 4,
                [](const auto& value) { return value.is_number_integer(); }))
        {
            context.Log("ERROR", "Race result match region has a malformed ROI.");
            return std::nullopt;
        }
        const double x = bounds[0].get<double>();
        const double y = bounds[1].get<double>();
        const double width = bounds[2].get<double>();
        const double height = bounds[3].get<double>();
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width)
            || !std::isfinite(height) || x < 0 || y < 0 || width <= 0 || height <= 0
            || x + width > kReferenceWidth || y + height > kReferenceHeight)
        {
            context.Log("ERROR", "Race result match region ROI is outside the authored reference frame.");
            return std::nullopt;
        }
        return TaskEngine::TaskRoi{
            static_cast<int>(x), static_cast<int>(y),
            static_cast<int>(width), static_cast<int>(height)};
    };
    const auto roi = parseRoi(*region, "roi");
    const auto placementRoi = parseRoi(metadata, "placementRoi");
    const double placementThreshold = metadata.contains("placementThreshold")
        && metadata["placementThreshold"].is_number() ? metadata["placementThreshold"].get<double>() : 0.0;
    if (!roi || !placementRoi || !std::isfinite(placementThreshold)
        || placementThreshold <= 0.0 || placementThreshold > 1.0)
    {
        context.Log("ERROR", "Race result match policy has no valid title or placement region.");
        return std::nullopt;
    }

    const int maximumPolls = (std::max)(1, timeoutMs / pollIntervalMs + 1);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    for (int poll = 0; poll < maximumPolls
        && std::chrono::steady_clock::now() <= deadline && !context.IsCancelled(); ++poll)
    {
        if (context.CaptureScreen())
        {
            const auto frame = context.GetCurrentFrame();
            if (frame && frame->width > 0 && frame->height > 0)
            {
                const auto match = context.MatchTemplateAdvanced(
                    capture->path, threshold, roi, "MatchTemplate", kReferenceWidth, kReferenceHeight, {});
                const auto current = context.GetCurrentFrame();
                const bool sameFrame = current && current.get() == frame.get()
                    && current->frameId == frame->frameId
                    && match.frameId == frame->frameId
                    && match.sessionGeneration == frame->sessionGeneration
                    && match.geometryGeneration == frame->geometryGeneration;
                if (sameFrame && match.found && std::isfinite(match.score)
                    && match.score >= threshold && match.score <= 1.0
                    && context.MatchTemplateAdvanced(placement->path, placementThreshold, placementRoi,
                        "MatchTemplate", kReferenceWidth, kReferenceHeight, {}).found
                    && context.GetCurrentFrame().get() == frame.get())
                {
                    const double confidence = std::min(expectation.confidence, match.score);
                    context.Log("INFO", "Verified race result " + expectation.raceId
                        + " against its packaged runtime frame.");
                    return CareerDomain::CareerRaceResultObservation{
                        expectation.raceId, expectation.expectedPlacement, confidence};
                }
            }
        }
        if (poll + 1 < maximumPolls && std::chrono::steady_clock::now() < deadline)
            context.Sleep(pollIntervalMs);
    }

    context.Log("ERROR", context.IsCancelled()
        ? "Race result runtime-frame matching was canceled."
        : "The expected packaged race-result frame did not match; placement remains unknown.");
    return std::nullopt;
}

std::optional<std::string> CareerActionExecutor::ResolveSemanticAction(
    const CareerDomain::ActionIntent& intent,
    const CareerDomain::CareerObservation& observation) const
{
    const auto screenId = Text::ToLower(observation.screenId);
    const auto* screen = m_resources ? m_resources->FindScreen(observation.screenId) : nullptr;
    const auto choose = [&](const std::string& semantic) -> std::optional<std::string> {
        return screen && screen->actions.contains(Text::ToLower(semantic))
            ? std::optional<std::string>(semantic) : std::nullopt;
    };

    using Kind = CareerDomain::ActionIntentKind;
    switch (intent.kind)
    {
    case Kind::Training:
    {
        std::string type = Text::ToLower(intent.trainingType);
        if (type == "intelligence") type = "wit";
        if (screenId == "career_main")
            return choose("action.training");
        if (screenId == "training_selection")
            return choose("training." + type);
        return std::nullopt;
    }
    case Kind::Rest:
        if (screenId == "career_main")
        {
            if (observation.turnPositionText
                && CareerDomain::CareerCalendar::IsSummerCamp(*observation.turnPositionText))
                return choose("action.summer_rest");
            return choose("action.rest");
        }
        if (screenId == "summer_rest_confirmation" || screenId == "rest_confirmation")
            return choose("rest.confirm");
        return std::nullopt;
    case Kind::Infirmary:
        if (screenId == "career_main")
            return choose("action.infirmary");
        if (screenId == "infirmary_confirmation")
            return choose("infirmary.confirm");
        return std::nullopt;
    case Kind::Recreation:
        if (screenId == "career_main")
        {
            if (observation.turnPositionText
                && CareerDomain::CareerCalendar::IsSummerCamp(*observation.turnPositionText))
                return choose("action.summer_rest");
            return choose("action.recreation");
        }
        if (screenId == "summer_rest_confirmation")
            return choose("rest.confirm");
        if (screenId == "recreation_selection")
            return choose("recreation.trainee");
        if (screenId == "recreation_confirmation")
            return choose("recreation.confirm");
        return std::nullopt;
    case Kind::SelectEventOption:
        if (observation.eventActionId) return choose(*observation.eventActionId);
        if (screenId == "event_choice")
            return intent.optionIndex == 1 ? choose("event.choice_first") : std::nullopt;
        return OnlyAction(screen);
    case Kind::Race:
    {
        if (screenId == "career_main")
        {
            if (Text::ToLower(intent.raceTarget) == "finale")
                return choose("action.finale_races");
            return choose("action.races");
        }
        if (screenId == "race_day")
            return intent.skillIds.empty() ? choose("race.open_list") : choose("skills.open");
        if (screenId == "race_list")
        {
            const auto target = Text::ToLower(intent.raceTarget);
            if (target == "grade_race_count")
                return choose("race.fans_entry");
            if (auto rec = choose("race.recommended_entry"))
                return rec;
            return choose("race.fans_entry");
        }
        if (screenId == "race_streak_warning")
            return choose(intent.customActionName);
        if (screenId == "race_retry_dialog")
            return choose(m_config.retryFailedRaceWithAlarmClock
                ? "retry_with_alarm_clock" : "cancel");
        if (screenId == "race_runner")
            return choose("entry.view_results");
        if (screenId == "race_details")
            return choose("race.confirm");
        if (screenId == "race_result" || screenId == "race_runner_result")
            return choose("result.next");
        if (screenId == "career_complete" || screenId == "career_complete_close")
            return choose("career.to_home") ? choose("career.to_home") : choose("career.close");
        return OnlyAction(screen);
    }
    case Kind::Skill:
        // Skill navigation is owned by the dedicated learning flow.
        return std::nullopt;
    case Kind::Custom:
    case Kind::DoNothing:
    default:
        if (intent.scenarioAction)
            return choose(intent.customActionName);
        if (screenId == "career_main")
            return std::nullopt;
        if (screenId == "training_selection" && intent.customActionName == "training.back")
            return choose("training.back");
        // Skills on this page are bought by the skill flow before Complete Career.
        if (screenId == "complete_career_entry")
            return choose("career.open");
        return OnlyAction(screen);
    }
}

} // namespace UmaAssistant::Career
