#pragma once

#include "UmaAssistantCore/CareerDomain/CareerState.hpp"
#include "UmaAssistantCore/CareerDomain/TrainingCandidateEvidence.hpp"
#include "UmaAssistantCore/TaskEngine/ITaskExecutionContext.hpp"

#include <vector>

namespace UmaAssistant::Career
{

class CareerVisualResources;

// Visual half of a scenario patch for training selection. The URA training
// flow calls Enrich after its own scan and before the strategy sees the
// candidates, so a patch can read scenario-only values (for example a gauge
// on the training screen) into TrainingCandidateEvidence::scenarioValues.
// Scoring belongs to the domain module (IScenarioModule::ScoreTrainingCandidates).
class IScenarioTrainingExtension
{
public:
    virtual ~IScenarioTrainingExtension() = default;

    virtual void Enrich(
        TaskEngine::ITaskExecutionContext& context,
        const CareerVisualResources& resources,
        const CareerDomain::CareerState& state,
        std::vector<CareerDomain::TrainingCandidateEvidence>& candidates) = 0;
};

} // namespace UmaAssistant::Career
