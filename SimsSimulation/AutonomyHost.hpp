#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/FindBestInteractionPrimitive.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsSimulation {

class AutonomyHost : public SimsEngine::Simulation::ISimulationAutonomyHost {
public:
    using ScoreFunction = std::function<float(SimsEngine::Simulation::XPerson*, SimsEngine::Simulation::XObject*, std::int16_t,
                                              const std::string&, float)>;
    using DirectsFunction = std::function<bool(SimsEngine::Simulation::XPerson*)>;
    using SelectFunction = std::function<std::optional<int>(const SimsEngine::Simulation::AutonomySelectionContext&,
                                                            const std::vector<SimsEngine::Simulation::AutonomyCandidateSnapshot>&)>;

    AutonomyHost(SimsEngine::Simulation::SimulationWorld& world, int lotKey, std::function<bool()> paused,
                 ScoreFunction scoreAutonomy = nullptr, DirectsFunction directsAutonomy = nullptr,
                 SelectFunction selectAutonomy = nullptr);

    float ScoreAutonomy(SimsEngine::Simulation::XPerson* person, SimsEngine::Simulation::XObject* target,
                        std::int16_t actionIndex, const std::string& actionName, float score) override;
    bool DirectsAutonomy(SimsEngine::Simulation::XPerson* person) override;
    std::optional<int> SelectAutonomyCandidate(const SimsEngine::Simulation::AutonomySelectionContext& context,
                                               const std::vector<SimsEngine::Simulation::AutonomyCandidateSnapshot>& candidates) override;
    SimsEngine::Simulation::AutonomyLot AutonomyLotState() override;

private:
    SimsEngine::Simulation::SimulationWorld& world_;
    int lotKey_;
    std::function<bool()> paused_;
    ScoreFunction scoreAutonomy_;
    DirectsFunction directsAutonomy_;
    SelectFunction selectAutonomy_;
};

}  // namespace SimsSimulation
