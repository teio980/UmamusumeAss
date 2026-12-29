#include "BuiltinScenarios.hpp"

#include "UmaAssistantCore/Career/Scenarios/Ura/UraTrainingFlowAdapter.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Aoharu/AoharuScenarioModule.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/Climax/ClimaxScenarioModule.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/GrandConcert/GrandConcertScenarioModule.hpp"
#include "UmaAssistantCore/CareerDomain/Scenarios/GrandMasters/GrandMastersScenarioModule.hpp"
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
        if (!registry.HasModule("grand_concert"))
            CareerDomain::GrandConcertScenarioModule::Register();
        if (!registry.HasModule("climax"))
            CareerDomain::ClimaxScenarioModule::Register();
        if (!registry.HasModule("aoharu"))
            CareerDomain::AoharuScenarioModule::Register();
        if (!registry.HasModule("grand_masters"))
            CareerDomain::GrandMastersScenarioModule::Register();
    });
}

void RegisterBuiltinTrainingFlows(CareerTrainingFlowRegistry& registry)
{
    Ura::RegisterTrainingFlow(registry);
    // Patch scenarios that scan training like URA reuse UraTrainingFlowAdapter directly.
    // Unity Cup's Unity Training icons need an IScenarioTrainingExtension later.
    for (const auto* scenarioId : {"grand_concert", "climax", "aoharu", "grand_masters"})
    {
        registry.Register(scenarioId, [](std::shared_ptr<CareerVisualResources> resources) {
            return std::make_shared<Ura::UraTrainingFlowAdapter>(std::move(resources));
        });
    }
}

} // namespace UmaAssistant::Career
