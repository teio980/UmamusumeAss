#pragma once

#include "UmaAssistantCore/Career/CareerTrainingFlowRegistry.hpp"

namespace UmaAssistant::Career
{

// The one place that knows every built-in scenario. A manifest selects one
// with "moduleType": "builtin:<moduleId>" (see docs/scenario-patch-spec.md).
// A new scenario adds its domain module and training flow registration here.

// Registers each built-in scenario module with CareerDomain::ScenarioRegistry
// unless an extension has already registered that id. Safe to call repeatedly.
void RegisterBuiltinScenarioModules();

// Registers each built-in scenario's training-candidate flow.
void RegisterBuiltinTrainingFlows(CareerTrainingFlowRegistry& registry);

} // namespace UmaAssistant::Career
