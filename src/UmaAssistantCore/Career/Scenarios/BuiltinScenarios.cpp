#include "BuiltinScenarios.hpp"

#include "UmaAssistantCore/Career/Scenarios/Ura/UraTrainingFlowAdapter.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Ura/UraScenarioModule.hpp"

#include <mutex>

namespace UmaAssistant::Career
{

void RegisterBuiltinScenarioModules()
{
    static std::once_flag registered;
    std::call_once(registered, [] {
        auto& registry = CareerDomain::ScenarioRegistry::Instance();
        if (!registry.HasModule("ura"))
            CareerDomain::UraScenarioModule::Register();
        // Patch scenarios register here, e.g.:
        // if (!registry.HasModule("aoharu")) CareerDomain::AoharuScenarioModule::Register();
    });
}

void RegisterBuiltinTrainingFlows(CareerTrainingFlowRegistry& registry)
{
    Ura::RegisterTrainingFlow(registry);
    // Patch scenarios reuse the URA flow with their own training extension, e.g.:
    // Aoharu::RegisterTrainingFlow(registry);
}

} // namespace UmaAssistant::Career
