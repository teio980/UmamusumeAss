#pragma once

#include "UmaAssistantCore/CareerDomain/CareerObservation.hpp"
#include "UmaAssistantCore/TaskEngine/ITaskExecutionContext.hpp"
#include "CareerTransitionPolicy.hpp"
#include <algorithm>
#include <vector>

namespace UmaAssistant::Career
{

// Runtime facts that widen or narrow which pages are credible next.
struct CareerObservationPolicy
{
    // A goal banner may follow the current race or turn.
    bool goalProbeArmed{false};
    bool raceReplayCompleted{false};
    // View Results may skip Replay; Next alone then proves the runner result.
    bool raceRunnerResultExpected{false};
};

class ICareerObserver
{
public:
    virtual ~ICareerObserver() = default;

    [[nodiscard]] virtual CareerDomain::CareerObservation Observe(
        TaskEngine::ITaskExecutionContext& context) = 0;

    [[nodiscard]] virtual CareerDomain::CareerObservation ObserveCareer(
        TaskEngine::ITaskExecutionContext& context) { return Observe(context); }

    // Entry owns navigation stages; recognition only evaluates the screens
    // eligible for that stage. Runtime observers retain their unrestricted API.
    [[nodiscard]] virtual CareerDomain::CareerObservation ObserveScreens(
        TaskEngine::ITaskExecutionContext& context, const std::vector<std::string>& screenIds,
        bool allowResume = false)
    {
        (void)allowResume;
        auto observation = Observe(context);
        if (!screenIds.empty() && std::find(screenIds.begin(), screenIds.end(), observation.screenId) == screenIds.end()
            && observation.screenId != "capture_failed" && observation.screenId != "resource_error"
            && observation.screenId != "capture_cancelled")
            return {};
        return observation;
    }

    virtual void ResetForRecovery() noexcept {}
    [[nodiscard]] virtual CareerDomain::CareerObservation ObserveTransition(
        TaskEngine::ITaskExecutionContext& context, const CareerTransitionContext& transition,
        std::shared_ptr<const TaskEngine::TaskFrameSnapshot> seed = {})
    {
        (void)seed;
        return ObserveScreens(context, transition.candidates);
    }

    // maxConsecutiveUnknown > 0 returns an unknown observation early so the
    // caller can react to a popup instead of waiting out the whole budget.
    // stoppedOnUnknown tells that early return apart from an exhausted budget.
    [[nodiscard]] virtual CareerDomain::CareerObservation ObserveStableScreens(
        TaskEngine::ITaskExecutionContext& context, const std::vector<std::string>& screens,
        bool allowResume = false, int maxConsecutiveUnknown = 0, bool* stoppedOnUnknown = nullptr)
    {
        if (stoppedOnUnknown) *stoppedOnUnknown = false;
        CareerDomain::CareerObservation prior;
        int consecutiveUnknown = 0;
        for (int attempt = 0; attempt <= 30 && !context.IsCancelled(); ++attempt)
        {
            auto current = ObserveScreens(context, screens, allowResume);
            if (current.screenId == "resource_error" || current.screenId == "capture_cancelled") return current;
            consecutiveUnknown = current.screenId == "unknown" ? consecutiveUnknown + 1 : 0;
            if (maxConsecutiveUnknown > 0 && consecutiveUnknown >= maxConsecutiveUnknown)
            {
                if (stoppedOnUnknown) *stoppedOnUnknown = true;
                return current;
            }
            const bool known = current.screenId != "unknown" && current.screenId != "capture_failed";
            if (known && (current.stableFrameCount >= 2 || (attempt > 0 && prior.screenId == current.screenId)))
                return current;
            prior = std::move(current);
            if (attempt < 30) context.Sleep(250);
        }
        return {};
    }
    virtual void SetObservationPolicy(const CareerObservationPolicy& policy) noexcept { (void)policy; }
    virtual void ClearMainTextCache() noexcept {}
};

} // namespace UmaAssistant::Career
