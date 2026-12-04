#pragma once

#include <functional>
#include <string>

namespace UmaAssistant::TaskEngine
{

// On-demand navigation recovery. The engine only asks for it after a flow has
// already failed to recognize its expected screen; a healthy run never pays
// for an extra capture or match. Hosts decide which controls are safe to use.
enum class ScreenRecoveryOutcome
{
    NotAttempted,    // The host has no recovery capability or it is disabled.
    ReachedExpected, // The caller's expected screen is visible on the current frame.
    Progressed,      // At least one escape input was sent; the caller should look again.
    NoEscape,        // No safe escape control was visible and nothing was sent.
    Failed           // Cancelled or input could not be delivered.
};

struct ScreenRecoveryRequest
{
    // Selects host safety rules, for example "home", "career" or "race".
    std::string scene{"home"};
    std::string reason;
    // Evaluated on the current frame immediately after each recovery capture.
    // It must not send input. An empty probe recovers until nothing is left to
    // dismiss.
    std::function<bool()> isExpected;
    int maxSteps{8};
    int timeoutMilliseconds{20000};
    // The escape control must be found at the same place on two captures
    // before it is tapped, so a fading or sliding button is never hit
    // mid-transition. Animated backgrounds do not block recovery.
    bool requireStableScreen{false};
};

[[nodiscard]] inline const char* ToString(ScreenRecoveryOutcome outcome) noexcept
{
    switch (outcome)
    {
    case ScreenRecoveryOutcome::NotAttempted: return "NotAttempted";
    case ScreenRecoveryOutcome::ReachedExpected: return "ReachedExpected";
    case ScreenRecoveryOutcome::Progressed: return "Progressed";
    case ScreenRecoveryOutcome::NoEscape: return "NoEscape";
    case ScreenRecoveryOutcome::Failed: return "Failed";
    }
    return "Unknown";
}

} // namespace UmaAssistant::TaskEngine
