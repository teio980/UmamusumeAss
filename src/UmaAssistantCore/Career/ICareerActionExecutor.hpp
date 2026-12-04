#pragma once

#include "UmaAssistantCore/CareerDomain/ActionIntent.hpp"
#include "ICareerObserver.hpp"
#include "UmaAssistantCore/CareerDomain/CareerObservation.hpp"
#include "UmaAssistantCore/CareerDomain/IScenarioModule.hpp"
#include "CareerTransitionPolicy.hpp"
#include "UmaAssistantCore/TaskEngine/ITaskExecutionContext.hpp"
#include <memory>
#include <optional>

namespace UmaAssistant::Career
{

class CareerVisualResources;

struct CareerActionHandoff
{
    CareerTransitionContext transition;
    std::shared_ptr<const TaskEngine::TaskFrameSnapshot> frame;
    std::optional<CareerDomain::CareerObservation> observation;
};

enum class ActionExecutionStatus
{
    Success,
    Failed,
    InterruptedByEvent,
    InterruptedByDateChange,
    Cancelled,
    // No input was sent because the source action marker disappeared.
    Reobserve
};

class ICareerActionExecutor
{
public:
    virtual ~ICareerActionExecutor() = default;

    // The source observation supplies the only valid screen/action binding.
    virtual ActionExecutionStatus Execute(
        const CareerDomain::ActionIntent& intent,
        const CareerDomain::CareerObservation& source,
        TaskEngine::ITaskExecutionContext& context) = 0;

    [[nodiscard]] virtual std::shared_ptr<CareerVisualResources> GetCareerVisualResources() const
    {
        return {};
    }

    // Returns a result only when the authored race-result runtime-frame
    // template matched the current capture. This keeps expected placement data
    // scenario-owned while the runtime owns image/resource verification.
    virtual std::optional<CareerDomain::CareerRaceResultObservation> MatchRaceResult(
        const CareerDomain::CareerRaceResultExpectation& expectation,
        TaskEngine::ITaskExecutionContext& context)
    {
        (void)expectation;
        (void)context;
        return std::nullopt;
    }

    // The task graph's terminal outcome distinguishes an accepted alarm-clock
    // retry from its resource-authored cancel fallback.
    virtual std::optional<bool> TakeRaceRetryDeclined() { return std::nullopt; }

    // Hand over action graph outcome (e.g. race.replay.completed, race.retry.declined, etc.)
    virtual std::optional<std::string> TakeLastActionOutcome() { return std::nullopt; }
    virtual void SetTransitionContext(const CareerTransitionContext& transition) { (void)transition; }
    virtual std::optional<CareerActionHandoff> TakeActionHandoff() { return std::nullopt; }

    // Waits until the screen proves the action executed from `source` took effect.
    virtual bool ConfirmCompletion(
        const CareerDomain::ActionIntent& intent,
        const CareerDomain::CareerObservation& source,
        TaskEngine::ITaskExecutionContext& context) = 0;

    virtual std::optional<CareerDomain::CareerObservation> TakeConfirmedObservation()
    {
        return std::nullopt;
    }

    virtual void ResetAfterRecovery() noexcept {}
    virtual void SetObservationPolicy(const CareerObservationPolicy& policy) noexcept { (void)policy; }
    virtual void ClearLearnedSkills(const std::string& deviceKey) { (void)deviceKey; }
};

} // namespace UmaAssistant::Career
