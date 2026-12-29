#include "CareerFlowCoordinator.hpp"
#include "Common/Text.hpp"
#include "CareerFrameEvidence.hpp"
#include "CareerVisualResources.hpp"
#include "CareerPersistenceStore.hpp"
#include "UmaAssistantCore/CareerDomain/CareerCalendar.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>

namespace UmaAssistant::Career
{

namespace
{

bool IsUnexpectedScreenAfterDeclinedRaceRetry(const std::string& screenId)
{
    const auto id = Text::ToLower(screenId);
    return id == "career_main" || id == "training_selection"
        || id == "race_runner" || id == "race_day" || id == "race_list"
        || id == "race_list_empty" || id == "race_streak_warning"
        || id == "race_details"
        || id == "race_playback" || id == "race_playback_start";
}

bool IsCommittedTurnAction(
    const CareerDomain::ActionIntent& intent,
    const CareerDomain::CareerObservation& source)
{
    const auto screenId = Text::ToLower(source.screenId);
    switch (intent.kind)
    {
    case CareerDomain::ActionIntentKind::Rest:
        // Main-turn Rest opens a confirmation dialog. The turn is consumed
        // only after the dialog's affirmative action is verified.
        return source.screenKind == CareerDomain::CareerScreenKind::Rest
            || screenId == "rest_confirmation"
            || screenId == "summer_rest_confirmation";
    case CareerDomain::ActionIntentKind::Infirmary:
        return source.screenKind == CareerDomain::CareerScreenKind::Infirmary
            || screenId == "infirmary_confirmation";
    case CareerDomain::ActionIntentKind::Recreation:
        // Selecting the trainee is an intermediate page. Recreation commits
        // only when its confirmation action is verified.
        return (source.screenKind == CareerDomain::CareerScreenKind::Recreation
                && screenId != "recreation_selection")
            || screenId == "recreation_confirmation" || screenId == "summer_rest_confirmation";
    default:
        return true;
    }
}

std::string IntentSemantic(const CareerDomain::ActionIntent& intent)
{
    using Kind = CareerDomain::ActionIntentKind;
    switch (intent.kind)
    {
    case Kind::Training: return "training.select";
    case Kind::Rest: return "rest.select";
    case Kind::Infirmary: return "infirmary.select";
    case Kind::Recreation: return "recreation.select";
    case Kind::SelectEventOption: return "event.choose";
    case Kind::Race: return "race.progress";
    case Kind::Skill: return "skill.learn";
    case Kind::DoNothing: return "wait";
    case Kind::Custom: return "custom";
    }
    return "advance";
}

std::string TransitionSemantic(const CareerDomain::ActionIntent& intent,
    const CareerDomain::CareerObservation& source)
{
    using Kind = CareerDomain::ActionIntentKind;
    const auto id = Text::ToLower(source.screenId);
    if (id == "career_main")
    {
        switch (intent.kind)
        {
        case Kind::Training: return "action.training";
        case Kind::Rest: return "action.rest";
        case Kind::Infirmary: return "action.infirmary";
        case Kind::Recreation: return "action.recreation";
        case Kind::Race: return intent.raceTarget == "finale" ? "action.finale_races" : "action.races";
        default: return {};
        }
    }
    if (id == "training_selection") return intent.kind == Kind::Training ? "training." + intent.trainingType : "training.back";
    if (id == "race_streak_warning") return intent.customActionName;
    if (id == "race_retry_dialog") return "";
    if (id == "recreation_confirmation") return "recreation.confirm";
    return source.eventActionId.value_or("");
}

void EmitCareerEvent(
    TaskEngine::ITaskExecutionContext& context,
    TaskEngine::TaskEventType type,
    const std::string& pipeline,
    const std::string& taskName,
    bool succeeded,
    double score,
    const std::string& message)
{
    TaskEngine::TaskExecutionEvent event{};
    event.type = type;
    event.pipelineName = pipeline;
    event.taskName = taskName;
    event.succeeded = succeeded;
    event.score = score;
    event.message = message;
    event.timestampMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    context.EmitEvent(event);
}

std::string DisplayValue(const std::string& value)
{
    const auto begin = value.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) return "Unknown";
    const auto end = value.find_last_not_of(" \t\r\n");
    return value.substr(begin, end - begin + 1);
}

bool IsSummerCampText(const std::string& turnPositionText)
{
    return CareerDomain::CareerCalendar::IsSummerCamp(turnPositionText);
}

std::string FormatCareerStatus(
    const CareerDomain::CareerObservation& observation,
    const CareerDomain::CareerState& state)
{
    std::string dateStr = "Unknown";
    if (state.turnPositionText.has_value() && !state.turnPositionText->empty())
    {
        dateStr = DisplayValue(*state.turnPositionText);
        if (dateStr != "Unknown" && IsSummerCampText(*state.turnPositionText))
            dateStr += " [Summer Camp]";
    }
    else if (observation.turnPositionText.has_value() && !observation.turnPositionText->empty())
    {
        dateStr = DisplayValue(*observation.turnPositionText);
        if (dateStr != "Unknown" && IsSummerCampText(*observation.turnPositionText))
            dateStr += " [Summer Camp]";
    }

    std::string turnsLeftStr = "Unknown";
    if (observation.turnsToGoal.has_value())
        turnsLeftStr = std::to_string(*observation.turnsToGoal);
    else if (state.turnsToGoal.HasValue())
        turnsLeftStr = std::to_string(state.turnsToGoal.Value());

    std::string goalStr = "Unknown";
    if (observation.goalText.has_value() && !observation.goalText->empty())
        goalStr = DisplayValue(*observation.goalText);
    else if (!state.goalText.empty())
        goalStr = DisplayValue(state.goalText);

    std::string moodStr = "Unknown";
    if (state.mood.HasValue())
        moodStr = DisplayValue(state.mood.Value());
    else if (observation.moodText.has_value())
        moodStr = DisplayValue(*observation.moodText);

    std::string energyStr = "Unknown";
    if (state.energy.HasValue())
        energyStr = std::to_string(state.energy.Value()) + "%";
    else if (observation.energyPercent.HasValue())
        energyStr = std::to_string(observation.energyPercent.Value()) + "%";

    return "Date: " + dateStr + "\n"
        + "Turns left: " + turnsLeftStr + "\n"
        + "Goal: " + goalStr + "\n"
        + "Mood: " + moodStr + "\n"
        + "Energy: " + energyStr;
}

CareerRunResult& Failed(CareerRunResult& result, std::string reason)
{
    result.status = CareerRunStatus::Failed;
    result.failureReason = std::move(reason);
    return result;
}

// Screens whose only safe response is their single resource-declared action.
std::optional<CareerDomain::ActionIntent> SimpleIntent(const CareerDomain::CareerObservation& observation)
{
    using Kind = CareerDomain::CareerScreenKind;
    using Intent = CareerDomain::ActionIntent;
    switch (observation.screenKind)
    {
    // CheckAndConfirmTrainingConsumed owns all ratio/scanner commits.
    case Kind::TrainingResult: return Intent::MakeAdvance("Advance the observed training result.");
    case Kind::EventChoice:
        // event_choice pages are decided by DecideEventChoice before this point.
        return Intent::MakeAdvance("Advance the observed career event.");
    case Kind::GoalUpdate:
    case Kind::ConfirmationDialog:
    case Kind::Settlement:
    case Kind::ClawMachine:
        return Intent::MakeAdvance("Advance the action registered for " + observation.screenId + ".");
    case Kind::Rest: return Intent::MakeRest("Confirm the resource-recognized Rest action.");
    case Kind::Infirmary: return Intent::MakeInfirmary("Confirm the resource-recognized Infirmary action.");
    case Kind::Recreation: return Intent::MakeRecreation("Complete the resource-recognized Recreation action.");
    case Kind::SkillLearning: return Intent::MakeAdvance("Recover the catalog-recognized skills page back to Race Day.");
    default: return std::nullopt;
    }
}

} // namespace

CareerFlowCoordinator::CareerFlowCoordinator(
    std::shared_ptr<ICareerObserver> observer,
    std::shared_ptr<ICareerActionExecutor> actionExecutor,
    std::shared_ptr<CareerDomain::IScenarioModule> scenario,
    std::shared_ptr<CareerDomain::ICareerStrategy> strategy,
    CareerRuntimeConfig config,
    std::shared_ptr<ICareerTrainingFlow> trainingFlow)
    : m_observer(std::move(observer))
    , m_actionExecutor(std::move(actionExecutor))
    , m_scenario(std::move(scenario))
    , m_strategy(std::move(strategy))
    , m_trainingFlow(std::move(trainingFlow))
    , m_config(std::move(config))
{
    if (m_scenario)
    {
        m_state.scenarioId = m_scenario->GetScenarioId();
        m_scenario->OnRunStart(m_state, m_config.continueExistingCareer);
    }
}

void CareerFlowCoordinator::ResetAfterRecovery() noexcept
{
    m_nextConfirmedObservation.reset();
    m_transitionContext = {};
    m_pendingTraining.reset();
    m_pendingTrainingBaseline.reset();
    m_pendingTrainingTurnsToGoal.reset();
    m_restoredSmartTrainingConfirmation = false;
    m_persistenceLoaded = false;
    // A race target is durable across the date-change/home recovery path: the
    // game may resume inside the same race flow after returning to Home.
    m_terminalScreenSeen = false;
    m_unknownObservations = 0;
    m_actionReobservations = 0;
    m_lastLoggedCareerStatus.clear();
    if (m_trainingFlow)
        m_trainingFlow->Reset();
    if (m_strategy)
        m_strategy->ClearTrainingCandidateEvidence();
    if (m_observer)
        m_observer->ResetForRecovery();
    if (m_actionExecutor)
        m_actionExecutor->ResetAfterRecovery();
}

void CareerFlowCoordinator::SynchronizeObservationPolicy() noexcept
{
    const CareerObservationPolicy policy{
        m_scenario && m_scenario->IsGoalCompletionProbeArmed(m_state),
        m_state.raceReplayFlowCompleted,
        m_pendingRaceIntent.has_value() && m_state.raceStrategyConfigured
            && Text::ToLower(m_state.lastScreenId) == "race_runner"};
    if (m_observer) m_observer->SetObservationPolicy(policy);
    if (m_actionExecutor) m_actionExecutor->SetObservationPolicy(policy);
}

bool CareerFlowCoordinator::CheckAndConfirmTrainingConsumed(
    const CareerDomain::CareerObservation& observation,
    TaskEngine::ITaskExecutionContext& context)
{
    if (!m_pendingTraining)
        return false;

    const auto id = Text::ToLower(observation.screenId);
    const bool resultShown = observation.screenKind == CareerDomain::CareerScreenKind::TrainingResult
        || id == "training_result";
    const bool mandatoryRaceReached = id == "race_day"
        || (id == "race_list" && observation.turnsToGoalEvidence.IsReliable()
            && observation.turnsToGoalEvidence.Value() == 0);
    const bool finaleCountdownAdvanced = id == "career_main"
        && observation.turnPositionText && Text::ToLower(*observation.turnPositionText).find("finale") != std::string::npos
        && m_pendingTrainingTurnsToGoal && *m_pendingTrainingTurnsToGoal > 0
        && observation.turnsToGoalEvidence.IsReliable()
        && observation.turnsToGoalEvidence.Value() == *m_pendingTrainingTurnsToGoal - 1;
    const bool mainPageProvedTurnAdvance = id == "career_main"
        && m_pendingTrainingBaseline && m_state.confirmedTurnActions > *m_pendingTrainingBaseline;

    if (!resultShown && !mandatoryRaceReached && !finaleCountdownAdvanced && !mainPageProvedTurnAdvance)
        return false;

    const auto trainingType = m_pendingTraining->trainingType;
    context.Log("INFO", "Training consumption verified (" + trainingType + ") via runtime evidence.");
    if (m_strategy)
        m_strategy->ConfirmTraining(m_state, trainingType);
    if (m_trainingFlow)
        m_trainingFlow->Reset();

    m_pendingTraining.reset();
    m_pendingTrainingBaseline.reset();
    m_pendingTrainingTurnsToGoal.reset();
    m_restoredSmartTrainingConfirmation = false;
    if (m_config.traineeId)
    {
        SmartTrainingConfirmationStore::Clear(
            m_config.checkpointDirectory, *m_config.traineeId, context.GetDeviceSerial());
    }
    return true;
}

bool CareerFlowCoordinator::TryReconcileResumedTrainingConfirmation(
    const CareerDomain::CareerObservation& observation,
    TaskEngine::ITaskExecutionContext& context)
{
    if (!m_restoredSmartTrainingConfirmation)
        return false;

    const auto id = Text::ToLower(observation.screenId);
    if (id == "career_main")
    {
        m_restoredSmartTrainingConfirmation = false;
        m_pendingTraining.reset();
        m_pendingTrainingBaseline.reset();
        m_pendingTrainingTurnsToGoal.reset();
        if (m_config.traineeId)
        {
            SmartTrainingConfirmationStore::Clear(
                m_config.checkpointDirectory, *m_config.traineeId, context.GetDeviceSerial());
        }
        context.Log("INFO",
            "Career Main is visible after resuming; the old confirmation guard was reset without counting a training result. The next action will use fresh observations.");
        return true;
    }
    return false;
}

void CareerFlowCoordinator::SetConfirmedObservation(const CareerDomain::CareerObservation& observation)
{
    if (observation.screenKind == CareerDomain::CareerScreenKind::Unknown) return;
    m_state.careerStarted = true;
    m_transitionContext = CareerTransitionPolicy::FromObservation(observation.screenId);
    m_nextConfirmedObservation = observation;
}

bool CareerFlowCoordinator::PerformAction(TaskEngine::ITaskExecutionContext& context,
    const CareerDomain::CareerObservation& observation, const CareerDomain::ActionIntent& intent,
    CareerRunResult& result)
{
    const auto failAction = [&](const std::string& operation, ActionExecutionStatus status) {
        if (status == ActionExecutionStatus::Cancelled || context.IsCancelled())
        {
            result.status = CareerRunStatus::Cancelled;
            return;
        }
        result.status = CareerRunStatus::Failed;
        result.failureReason = operation;
    };
    const auto previousIntent = m_state.lastIntent;
    const bool previousRaceReplayCompleted = m_state.raceReplayFlowCompleted;
    const bool previousRaceStrategyConfigured = m_state.raceStrategyConfigured;
    if ((observation.screenKind == CareerDomain::CareerScreenKind::MainTurn
            && intent.kind != CareerDomain::ActionIntentKind::DoNothing)
        || (intent.kind == CareerDomain::ActionIntentKind::Training
            && observation.screenKind == CareerDomain::CareerScreenKind::TrainingSelect)
        || Text::ToLower(observation.screenId) == "race_day")
    {
        m_state.raceReplayFlowCompleted = false;
        m_state.raceStrategyConfigured = false;
        SynchronizeObservationPolicy();
    }
    if (intent.kind == CareerDomain::ActionIntentKind::Training
        && observation.screenKind == CareerDomain::CareerScreenKind::TrainingSelect)
    {
        m_pendingTraining = intent;
        m_pendingTrainingBaseline = m_state.confirmedTurnActions;
        m_pendingTrainingTurnsToGoal = m_state.turnsToGoal.value;
        if (m_strategy->RequiresTrainingCandidateScan() && m_config.traineeId
            && !m_config.checkpointDirectory.empty() && !context.GetDeviceSerial().empty()
            && !SmartTrainingConfirmationStore::Save(m_config.checkpointDirectory,
                *m_config.traineeId, context.GetDeviceSerial(), intent.trainingType, m_state.turnIndex))
        {
            result.status = CareerRunStatus::Failed;
            result.failureReason = "Smart training confirmation guard could not be saved before input.";
            return false;
        }
    }
    m_observer->ClearMainTextCache();
    m_state.lastIntent = intent;
    m_actionExecutor->SetTransitionContext(m_transitionContext);
    const auto actionTask = Text::ToLower(observation.screenId) + "." + IntentSemantic(intent);
    EmitCareerEvent(context, TaskEngine::TaskEventType::ActionExecuting,
        m_state.scenarioId, actionTask, false, observation.score, intent.reason);
    const auto status = m_actionExecutor->Execute(intent, observation, context);
    if (status == ActionExecutionStatus::Reobserve && !context.IsCancelled())
    {
        EmitCareerEvent(context, TaskEngine::TaskEventType::ActionExecuted,
            m_state.scenarioId, actionTask, false, observation.score,
            "Action marker was absent; no input was sent. Re-identifying the current page.");
        m_nextConfirmedObservation.reset();
        // Widen recognition without discarding the race/training/outing
        // continuation that may still be producing consecutive events.
        m_transitionContext.candidates.clear();
        m_state.lastIntent = previousIntent;
        m_state.raceReplayFlowCompleted = previousRaceReplayCompleted;
        m_state.raceStrategyConfigured = previousRaceStrategyConfigured;
        SynchronizeObservationPolicy();
        m_observer->ClearMainTextCache();
        result.totalTurnsExecuted = m_state.turnIndex;
        if (++m_actionReobservations >= 3)
        {
            result.status = CareerRunStatus::Failed;
            result.failureReason = "Career Main action marker was missing in 3 consecutive attempts.";
        }
        return false;
    }
    if (status != ActionExecutionStatus::Success)
    {
        EmitCareerEvent(context, TaskEngine::TaskEventType::ActionExecuted,
            m_state.scenarioId, actionTask, false, observation.score,
            "Resource action failed or was cancelled.");
        failAction("Career action could not execute safely: " + intent.reason, status);
        return false;
    }
    m_actionReobservations = 0;
    EmitCareerEvent(context, TaskEngine::TaskEventType::ActionExecuted,
        m_state.scenarioId, actionTask, true, observation.score, intent.reason);
    if (intent.kind == CareerDomain::ActionIntentKind::Training
        && m_trainingFlow && m_trainingFlow->HasPendingConfirmedTap())
    {
        if (!m_trainingFlow->MarkTrainingTapSent())
        {
            result.status = CareerRunStatus::Failed;
            result.failureReason = "The confirmed Ura training tap could not be committed to its scan session.";
            return false;
        }
    }
    if (IsCommittedTurnAction(intent, observation))
    {
        m_scenario->OnTurnActionSubmitted(m_state, intent, observation);
        if (intent.kind == CareerDomain::ActionIntentKind::Race
            && observation.screenKind == CareerDomain::CareerScreenKind::MainTurn)
            m_raceTurnSubmitted = true;
    }
    const auto outcome = m_actionExecutor->TakeLastActionOutcome();
    if (outcome)
    {
        const auto foldedOutcome = Text::ToLower(*outcome);
        if (foldedOutcome == "race.replay.completed")
        {
            m_scenario->OnRaceReplayCompleted(m_state);
            m_state.raceReplayFlowCompleted = true;
        }
        else if (foldedOutcome == "race.retry.declined")
        {
            m_state.raceRetryDeclined = true;
        }
        else if (foldedOutcome == "race.retry.accepted")
        {
            m_state.raceRetryDeclined = false;
        }
    }
    if (Text::ToLower(observation.screenId) == "race_runner")
    {
        m_scenario->OnRaceStrategyConfigured(m_state);
        m_state.raceStrategyConfigured = true;
    }
    SynchronizeObservationPolicy();
    if (!m_actionExecutor->ConfirmCompletion(intent, observation, context))
    {
        result.status = context.IsCancelled() ? CareerRunStatus::Cancelled : CareerRunStatus::Failed;
        if (result.status == CareerRunStatus::Failed)
            result.failureReason = "Career action produced no resource-confirmed screen transition: " + observation.screenId;
        return false;
    }
    m_nextConfirmedObservation = m_actionExecutor->TakeConfirmedObservation();
    if (auto handoff = m_actionExecutor->TakeActionHandoff())
    {
        m_transitionContext = std::move(handoff->transition);
        if (handoff->observation) m_nextConfirmedObservation = std::move(handoff->observation);
    }
    else
    {
        m_transitionContext = CareerTransitionPolicy::AfterAction(m_transitionContext,
            observation.screenId, TransitionSemantic(intent, observation), outcome.value_or(""));
    }
    const auto destination = m_nextConfirmedObservation
        ? m_nextConfirmedObservation->screenId : std::string("recognized transition");
    const auto transitionScore = m_nextConfirmedObservation
        ? m_nextConfirmedObservation->score : observation.score;
    EmitCareerEvent(context, TaskEngine::TaskEventType::TransitionVerified,
        m_state.scenarioId, actionTask, true, transitionScore,
        observation.screenId + " -> " + destination);
    if (IsCommittedTurnAction(intent, observation))
    {
        SynchronizeObservationPolicy();
        if (intent.kind == CareerDomain::ActionIntentKind::Rest
            || intent.kind == CareerDomain::ActionIntentKind::Infirmary
            || intent.kind == CareerDomain::ActionIntentKind::Recreation
            || intent.kind == CareerDomain::ActionIntentKind::Race)
        {
            if (m_strategy) m_strategy->ClearTrainingCandidateEvidence();
            if (m_trainingFlow) m_trainingFlow->Reset();
        }
    }
    if (Text::ToLower(observation.screenId) == "race_retry_dialog")
    {
        const auto observedRetryChoice = m_actionExecutor->TakeRaceRetryDeclined();
        // The composed graph may fall back from a missing Try Again marker
        // to its explicit Cancel branch even when retry was configured.
        m_state.raceRetryDeclined = observedRetryChoice.value_or(
            !m_config.retryFailedRaceWithAlarmClock);
    }
    if (intent.kind == CareerDomain::ActionIntentKind::Race
        && observation.screenKind == CareerDomain::CareerScreenKind::MainTurn)
        m_pendingRaceIntent = intent;
    return true;
}

CareerRunResult CareerFlowCoordinator::FinishRunning(CareerRunResult& result) const
{
    result.status = CareerRunStatus::Running;
    result.totalTurnsExecuted = m_state.turnIndex;
    return result;
}

CareerRunResult CareerFlowCoordinator::HandleMainTurn(TaskEngine::ITaskExecutionContext& context,
    const CareerDomain::CareerObservation& observation, CareerRunResult& result)
{
    m_pendingRaceIntent.reset();
    m_raceTurnSubmitted = false;
    if (m_scenario->IsGoalCompletionProbeArmed(m_state)
        && (m_state.lastIntent.kind == CareerDomain::ActionIntentKind::Race || m_state.raceReplayFlowCompleted))
    {
        context.Log("INFO", "Waiting at Career Main for post-race event or goal completion banner to settle.");
        context.Sleep(250);
        return FinishRunning(result);
    }
    SynchronizeObservationPolicy();
    const bool candidateScanStrategy = m_strategy
        && m_strategy->RequiresTrainingCandidateScan();
    if (candidateScanStrategy && !m_trainingFlow)
        return Failed(result, "The selected strategy requires a registered scenario training flow.");
    m_scenario->OnTurnStart(m_state);
    if (candidateScanStrategy && !m_trainingFlow->HasPendingOutcome()
        && !m_trainingFlow->HasCandidatesForCurrentTurn(m_state))
    {
        m_strategy->ClearTrainingCandidateEvidence();
        m_trainingFlow->Reset();
    }
    CareerDomain::ActionIntent intent;
    {
        intent = m_strategy->Choose(m_state, m_scenario.get());
        if (candidateScanStrategy && m_trainingFlow
            && m_strategy->ShouldScanTrainingCandidates(m_state, m_scenario.get())
            && intent.kind == CareerDomain::ActionIntentKind::Rest)
        {
            // Smart mode must enter the resource-defined selection screen
            // to read the current card evidence before choosing.
            intent = CareerDomain::ActionIntent::MakeTraining(
                "speed", "Open training selection for frame-bound smart scan.");
        }
    }
    if (intent.kind == CareerDomain::ActionIntentKind::DoNothing)
    {
        context.Sleep(250);
        return FinishRunning(result);
    }
    if (intent.kind == CareerDomain::ActionIntentKind::Training
        && !m_state.energy.IsReliable())
    {
        const auto resources = m_actionExecutor->GetCareerVisualResources();
        const auto* rest = resources ? resources->FindAction("career_main", "action.rest") : nullptr;
        const auto* summerRest = resources
            ? resources->FindAction("career_main", "action.summer_rest") : nullptr;
        if ((rest && rest->valid) || (summerRest && summerRest->valid))
        {
            intent = CareerDomain::ActionIntent::MakeRest(
                "Energy could not be read reliably; use the managed cautious Rest fallback.",
                0.0,
                CareerDomain::ObservationSource::DefaultFallback);
        }
    }
    context.Log("INFO", "Career decision: energy="
        + (m_state.energy.IsReliable() ? std::to_string(m_state.energy.Value()) + "%" : std::string("unknown"))
        + ", confidence=" + std::to_string(m_state.energy.confidence) + "; " + intent.reason);
    if (!PerformAction(context, observation, intent, result)) return result;
    return FinishRunning(result);
}

CareerRunResult CareerFlowCoordinator::HandleTrainingSelection(TaskEngine::ITaskExecutionContext& context,
    const CareerDomain::CareerObservation& observation, CareerRunResult& result)
{
    CareerDomain::ActionIntent intent;
    if (m_strategy && m_strategy->RequiresTrainingCandidateScan())
    {
        if (!m_trainingFlow)
            return Failed(result, "Candidate-scanning strategy has no registered scenario training flow.");
        auto selected = m_trainingFlow->Select(context, m_state, *m_scenario, *m_strategy);
        if (selected.status == CareerTrainingSelectionStatus::Cancelled)
        {
            result.status = CareerRunStatus::Cancelled;
            return result;
        }
        if (selected.status == CareerTrainingSelectionStatus::Failed)
            return Failed(result, selected.error.empty()
                ? "Scenario training flow did not produce a safe action." : selected.error);
        intent = std::move(selected.intent);
        if (selected.status == CareerTrainingSelectionStatus::BackOut)
            intent.customActionName = "training.back";
    }
    else
    {
        intent = m_strategy->Choose(m_state, m_scenario.get());
    }
    if (intent.kind == CareerDomain::ActionIntentKind::Custom
        && intent.customActionName == "Advance" && Text::ToLower(observation.screenId) == "training_selection")
    {
        // Resource profiles use the same graph to return from the drawer.
        intent.customActionName = "training.back";
    }
    if (intent.kind == CareerDomain::ActionIntentKind::Custom
        && intent.customActionName == "training.back")
    {
        if (!PerformAction(context, observation, intent, result)) return result;
        return FinishRunning(result);
    }
    if (intent.kind != CareerDomain::ActionIntentKind::Training)
        return Failed(result, "Training selection screen has no confirmed training choice.");
    if (!PerformAction(context, observation, intent, result)) return result;
    return FinishRunning(result);
}

CareerRunResult CareerFlowCoordinator::HandleRace(TaskEngine::ITaskExecutionContext& context,
    const CareerDomain::CareerObservation& observation, CareerRunResult& result)
{
    if (Text::ToLower(observation.screenId) == "race_result" && !m_state.raceRetryDeclined)
    {
        const auto expectation = m_scenario->GetCurrentRaceResultExpectation(m_state);
        if (!expectation)
            return Failed(result, "Race result has no scenario-provided expected capture and placement.");
        const auto verified = m_actionExecutor->MatchRaceResult(*expectation, context);
        if (!verified)
        {
            result.status = context.IsCancelled() ? CareerRunStatus::Cancelled : CareerRunStatus::Failed;
            if (result.status == CareerRunStatus::Failed)
                result.failureReason = "The expected runtime frame did not verify race result '"
                    + expectation->raceId + "'; placement remains unknown.";
            return result;
        }
        const auto application = m_scenario->OnRaceResultConfirmed(m_state, *verified);
        if (!application.applied)
        {
            result.status = CareerRunStatus::Failed;
            result.failureReason = application.failureReason.empty()
                ? "Scenario rejected the verified race result; placement was not applied."
                : application.failureReason;
            return result;
        }
        SynchronizeObservationPolicy();
        context.Log("INFO", "Applied verified result for race " + verified->raceId
            + (application.retryPending ? "; scenario requests a permitted retry." : "."));
    }
    if (!m_pendingRaceIntent)
    {
        std::string target;
        if (!m_state.observedGoalKind.empty())
            target = m_state.observedGoalKind;
        else if (Text::ToLower(observation.screenId) == "race_day")
            target = "race";
        else if (Text::ToLower(observation.screenId) == "race_list")
            target = "fans";
        m_pendingRaceIntent = CareerDomain::ActionIntent::MakeRace(
            target, m_config.normalLineupStrategy,
            "Resume the recognized resource-defined race flow.");
    }
    const auto raceScreenId = Text::ToLower(observation.screenId);
    if ((raceScreenId == "race_list" || raceScreenId == "race_details" || raceScreenId == "race_runner")
        && !m_raceTurnSubmitted)
    {
        if (m_scenario->ShouldDeferRace(m_state))
        {
            result.status = CareerRunStatus::Failed;
            result.failureReason = "Two consecutive races are confirmed or cannot be ruled out; this race can be delayed, but the current race page has no verified route back to a non-race action. Automation paused before entering a third race.";
            return result;
        }
        if (m_scenario->WouldBeThirdRace() && m_scenario->MustRaceNow())
        {
            context.Log("INFO", "Third consecutive race is required by the current career objective; proceeding.");
        }
    }
    auto intent = *m_pendingRaceIntent;
    if (Text::ToLower(observation.screenId) == "race_streak_warning")
    {
        const auto resolution = m_scenario->GetRaceStreakWarningResolution(m_state);
        if (!resolution)
        {
            context.Log("WARNING", "Race-streak decision lacks current scenario evidence; waiting for another observation.");
            ++m_unknownObservations;
            context.Sleep(500);
            return FinishRunning(result);
        }
        intent.customActionName = *resolution
                == CareerDomain::RaceStreakWarningResolution::ConfirmRace
            ? "race.streak.confirm" : "race.streak.cancel";
    }
    if (!PerformAction(context, observation, intent, result)) return result;
    return FinishRunning(result);
}

CareerRunResult CareerFlowCoordinator::HandleUnknown(TaskEngine::ITaskExecutionContext& context,
    const CareerDomain::CareerObservation& observation, CareerRunResult& result)
{
    if (!m_state.careerStarted)
        return Failed(result, "Career coordinator received a non-career entry screen: " + observation.screenId);
    ++m_unknownObservations;
    const int maximumUnknownObservations = m_config.pauseOnUnknownOutcome ? 30 : 120;
    // A persistent, settled unknown page is usually a popup or a stray
    // sub-page. Send one safe escape input, then let the observer decide
    // again; animated pages are left alone by the stability check.
    constexpr int kRecoverAfterUnknownObservations = 6;
    constexpr int kRecoverEveryUnknownObservations = 10;
    if (m_unknownObservations < maximumUnknownObservations
        && m_unknownObservations >= kRecoverAfterUnknownObservations
        && (m_unknownObservations - kRecoverAfterUnknownObservations) % kRecoverEveryUnknownObservations == 0)
    {
        TaskEngine::ScreenRecoveryRequest request;
        request.scene = "career";
        request.reason = "Career screen remained unrecognized for "
            + std::to_string(m_unknownObservations) + " observations.";
        request.maxSteps = 1;
        request.timeoutMilliseconds = 5000;
        request.requireStableScreen = true;
        const auto outcome = context.TryRecoverScreen(request);
        if (outcome == TaskEngine::ScreenRecoveryOutcome::Progressed)
        {
            context.Log("WARNING", "Sent one escape input on an unrecognized career screen; observing again.");
            return FinishRunning(result);
        }
    }
    if (m_unknownObservations >= maximumUnknownObservations)
        return Failed(result, "Career screen remained unrecognized for "
            + std::to_string(maximumUnknownObservations) + " observations. "
            + (m_config.pauseOnUnknownOutcome
                ? "Paused because pauseOnUnknownOutcome is enabled."
                : "Stopped at the runtime recovery limit."));
    context.Log("WARNING", "Career screen is currently unrecognized; waiting for profile evidence.");
    context.Sleep(500);
    return FinishRunning(result);
}

CareerRunResult CareerFlowCoordinator::Step(TaskEngine::ITaskExecutionContext& context)
{
    CareerRunResult result;
    result.status = CareerRunStatus::Running;
    if (context.IsCancelled())
    {
        result.status = CareerRunStatus::Cancelled;
        return result;
    }
    if (!m_observer || !m_actionExecutor || !m_scenario || !m_strategy)
        return Failed(result, "Career runtime is missing its observer, action executor, scenario, or normal-mode strategy.");

    if (!m_persistenceLoaded)
    {
        m_persistenceLoaded = true;
        if (m_config.continueExistingCareer && m_config.traineeId
            && m_strategy->RequiresTrainingCandidateScan() && !m_config.checkpointDirectory.empty()
            && !context.GetDeviceSerial().empty())
        {
            try
            {
                if (auto record = SmartTrainingConfirmationStore::Load(
                        m_config.checkpointDirectory, *m_config.traineeId, context.GetDeviceSerial()))
                {
                    m_restoredSmartTrainingConfirmation = true;
                    m_pendingTraining = CareerDomain::ActionIntent::MakeTraining(
                        record->trainingType, "Restored smart training confirmation guard.");
                    m_pendingTrainingBaseline = m_state.confirmedTurnActions;
                }
            }
            catch (const std::exception& error)
            {
                return Failed(result, std::string("Smart training confirmation guard could not be read: ") + error.what());
            }
        }
    }
    auto confirmedObservation = std::move(m_nextConfirmedObservation);
    m_nextConfirmedObservation.reset();
    if (!confirmedObservation)
        confirmedObservation = m_actionExecutor->TakeConfirmedObservation();
    auto observation = confirmedObservation
        ? std::move(*confirmedObservation)
        : m_transitionContext.candidates.empty() ? m_observer->ObserveCareer(context)
            : m_observer->ObserveTransition(context, m_transitionContext);
    if (context.IsCancelled())
    {
        result.status = CareerRunStatus::Cancelled;
        return result;
    }
    if (observation.screenId == "capture_cancelled" || context.IsCancelled())
    {
        result.status = CareerRunStatus::Cancelled;
        return result;
    }
    if (observation.screenId == "resource_error")
        return Failed(result, "Career screen observation failed: " + observation.screenId);
    if (m_state.raceRetryDeclined && IsUnexpectedScreenAfterDeclinedRaceRetry(observation.screenId))
        return Failed(result, "Race retry was declined, but '" + observation.screenId
            + "' appeared instead of the race result or settlement.");
    EmitCareerEvent(context, TaskEngine::TaskEventType::RecognitionEvaluated,
        m_state.scenarioId, observation.screenId,
        observation.screenKind != CareerDomain::CareerScreenKind::Unknown,
        observation.score,
        "Career screen observation evaluated; frame-bound evidence retained.");
    if (observation.screenKind == CareerDomain::CareerScreenKind::MainTurn)
    {
        // The managed runtime treats missing readings on a new main-turn frame
        // as unknown instead of carrying a previous turn's values into a new
        // decision. Preserve the numeric turn counter for reporting, but clear
        // per-observation evidence before this frame is applied.
        m_state.energy = CareerDomain::ObservedValue<int>::Unknown();
        m_state.mood = CareerDomain::ObservedValue<std::string>::Unknown();
        m_state.infirmaryAvailable = false;
        m_state.infirmaryEvidence = CareerDomain::ObservedValue<bool>::Unknown();
        m_state.turnIndexEvidence = CareerDomain::ObservedValue<int>::Unknown();
        m_state.turnPositionText.reset();
        m_state.turnsToGoal = CareerDomain::ObservedValue<int>::Unknown();
        m_state.fansToGoal = CareerDomain::ObservedValue<int>::Unknown();
        m_state.objectiveCompleted = CareerDomain::ObservedValue<bool>::Unknown();
        m_state.goalText.clear();
    }
    if (m_restoredSmartTrainingConfirmation && m_pendingTraining
        && (Text::ToLower(observation.screenId) == "training_result" || Text::ToLower(observation.screenId) == "race_day"
            || (Text::ToLower(observation.screenId) == "race_list" && observation.turnsToGoalEvidence.IsReliable()
                && observation.turnsToGoalEvidence.Value() == 0)))
    {
        // A persisted training tap followed by its result or mandatory race boundary
        // proves the non-race action finished, including on process restart.
        // Restore its scenario accounting before applying the destination.
        CareerDomain::CareerObservation trainingSource;
        trainingSource.screenId = "training_selection";
        trainingSource.screenKind = CareerDomain::CareerScreenKind::TrainingSelect;
        m_scenario->OnTurnActionSubmitted(m_state, *m_pendingTraining, trainingSource);
    }
    m_scenario->OnObserve(m_state, observation);
    if (observation.screenKind != CareerDomain::CareerScreenKind::Unknown)
        m_transitionContext = CareerTransitionPolicy::FromObservation(observation.screenId, m_transitionContext);
    SynchronizeObservationPolicy();
    if (observation.screenKind != CareerDomain::CareerScreenKind::Unknown)
        m_unknownObservations = 0;

    if (Text::ToLower(observation.screenId) == "career_main")
    {
        const auto careerStatus = FormatCareerStatus(observation, m_state);
        if (careerStatus != m_lastLoggedCareerStatus)
        {
            m_lastLoggedCareerStatus = careerStatus;
            EmitCareerEvent(context, TaskEngine::TaskEventType::RecognitionEvaluated,
                m_state.scenarioId, "career_status", true, observation.score, careerStatus);
        }
    }


    if (Text::ToLower(observation.screenId) == "home")
    {
        if (m_terminalScreenSeen)
        {
            if (m_actionExecutor)
                m_actionExecutor->ClearLearnedSkills(context.GetDeviceSerial());
            if (m_config.traineeId)
                SmartTrainingConfirmationStore::Clear(
                    m_config.checkpointDirectory, *m_config.traineeId, context.GetDeviceSerial());
            result.status = CareerRunStatus::Completed;
            result.totalTurnsExecuted = m_state.turnIndex;
            return result;
        }
        result.status = CareerRunStatus::Failed;
        result.failureReason = "Career returned to Home before a terminal settlement screen was confirmed.";
        return result;
    }
    if (Text::ToLower(observation.screenId) == "home_unselected")
    {
        if (!m_terminalScreenSeen)
            return Failed(result, "Career returned to an unselected Home tab before a terminal settlement screen was confirmed.");
        if (!PerformAction(context, observation, CareerDomain::ActionIntent::MakeAdvance(
                "Select the resource-confirmed Home tab after terminal settlement."), result)) return result;
        return FinishRunning(result);
    }
    if (CareerTransitionPolicy::IsCareerEnd(observation.screenId))
        m_terminalScreenSeen = true;

    TryReconcileResumedTrainingConfirmation(observation, context);
    if (m_restoredSmartTrainingConfirmation && Text::ToLower(observation.screenId) == "training_selection")
    {
        result.status = CareerRunStatus::Failed;
        result.failureReason = "Smart training confirmation guard detected while on training selection; pause automation to avoid double-tapping.";
        return result;
    }
    CheckAndConfirmTrainingConsumed(observation, context);

    // Screens owned by a scenario patch are handled by its module first.
    if (const auto intent = m_scenario->GetScreenIntent(m_state, observation))
    {
        if (!PerformAction(context, observation, *intent, result)) return result;
        return FinishRunning(result);
    }

    if (observation.screenKind == CareerDomain::CareerScreenKind::EventChoice
        && Text::ToLower(observation.screenId) == "event_choice")
    {
        if (!PerformAction(context, observation, DecideEventChoice(context, observation), result)) return result;
        return FinishRunning(result);
    }

    if (const auto intent = SimpleIntent(observation))
    {
        if (!PerformAction(context, observation, *intent, result)) return result;
        return FinishRunning(result);
    }

    switch (observation.screenKind)
    {
    case CareerDomain::CareerScreenKind::MainTurn:
        return HandleMainTurn(context, observation, result);
    case CareerDomain::CareerScreenKind::TrainingSelect:
        return HandleTrainingSelection(context, observation, result);
    case CareerDomain::CareerScreenKind::RaceEntry:
    case CareerDomain::CareerScreenKind::RaceExecution:
    case CareerDomain::CareerScreenKind::RaceResult:
        return HandleRace(context, observation, result);
    case CareerDomain::CareerScreenKind::Unknown:
    default:
        return HandleUnknown(context, observation, result);
    }
}

CareerDomain::ActionIntent CareerFlowCoordinator::DecideEventChoice(
    TaskEngine::ITaskExecutionContext& context, const CareerDomain::CareerObservation& observation)
{
    using Intent = CareerDomain::ActionIntent;
    const auto authored = observation.eventActionId == std::optional<std::string>{"event.choice_second"} ? 2 : 1;
    if (!m_eventCatalog)
    {
        m_eventCatalog = std::make_shared<const CareerEventCatalog>(m_config.resourceDirectory);
        if (!m_eventCatalog->IsLoaded())
            context.Log("WARNING", "Event database unavailable (" + m_eventCatalog->LoadError()
                + "); events use their first option.");
    }
    const auto title = observation.eventTitle.value_or("");
    CareerEventScope scope;
    scope.traineeId = m_config.traineeId;
    scope.supportCardIds = m_config.supportCardIds;
    if (m_config.friendSupportCardId) scope.supportCardIds.push_back(*m_config.friendSupportCardId);
    scope.scenarioPackage = CareerEventCatalog::ScenarioPackageFromManifest(m_config.manifestPath);
    auto decision = m_eventCatalog->Decide(title, scope, m_config.eventChoices);
    if (!decision)
    {
        context.Log("INFO", "Event '" + title + "' is not in the event database; choosing option "
            + std::to_string(authored) + ".");
        return Intent::MakeEventChoice(authored, "Event not in the database; authored default option.");
    }
    if (!decision->userChoice)
        if (const auto option = m_scenario->RecommendEventOption(m_state, decision->name);
            option && *option >= 1 && *option <= decision->choiceCount && *option != decision->option)
        {
            decision->option = *option;
            decision->reason = "scenario_state";
            decision->summary.clear(); // it described the database's option
        }
    const std::string source = decision->userChoice ? "your setting"
        : decision->reason == "scenario_state" ? "scenario state"
        : decision->reason == "authored" ? "scenario default"
        : decision->reason == "only_choice" ? "only choice" : "recommended";
    context.Log("INFO", "Event '" + decision->name + "' [" + decision->eventKey + "]: option "
        + std::to_string(decision->option) + " of " + std::to_string(decision->choiceCount) + " (" + source
        + ")" + (decision->summary.empty() ? std::string{} : ": " + decision->summary));
    auto intent = Intent::MakeEventChoice(decision->option, "Event database choice (" + source + ").");
    intent.eventChoiceCount = decision->choiceCount;
    return intent;
}

CareerRunResult CareerFlowCoordinator::RunToCompletion(
    TaskEngine::ITaskExecutionContext& context,
    int maxSteps)
{
    CareerRunResult finalResult;
    if (maxSteps <= 0)
    {
        finalResult.status = CareerRunStatus::Failed;
        finalResult.failureReason = "Career step budget must be positive.";
        return finalResult;
    }
    for (int step = 0; step < maxSteps; ++step)
    {
        if (context.IsCancelled())
        {
            finalResult.status = CareerRunStatus::Cancelled;
            finalResult.totalTurnsExecuted = m_state.turnIndex;
            return finalResult;
        }
        auto stepResult = Step(context);
        if (stepResult.status != CareerRunStatus::Running)
            return stepResult;
        // A confirmed current frame already paid the observation/stability
        // cost. Let the next action rematch it without another scheduling wait.
        const bool readyConfirmation = m_nextConfirmedObservation
            && CurrentConfirmedCareerFrame(*m_nextConfirmedObservation, context);
        if (!readyConfirmation) context.Sleep(250);
    }
    finalResult.status = CareerRunStatus::Failed;
    finalResult.failureReason = "Career exceeded the configured step budget before reaching the confirmed Home screen.";
    finalResult.totalTurnsExecuted = m_state.turnIndex;
    return finalResult;
}

} // namespace UmaAssistant::Career
