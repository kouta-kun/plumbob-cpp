#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class AutonomyCandidateEligibility {
public:
    static bool IsEligible(XObject* item, XObject* root, const Formats::InteractionTable* interactions);
};

}  // namespace SimsEngine::Simulation
