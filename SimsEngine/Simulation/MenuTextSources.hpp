#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class ISimulationMenuTextSources {
public:
    virtual ~ISimulationMenuTextSources() = default;
    virtual std::optional<std::string> FamilyName(int familyNumber) = 0;
    virtual std::optional<int> FamilyAssets(int familyNumber) = 0;
    virtual std::optional<std::string> FameTitle(int level) = 0;
};

}  // namespace SimsEngine::Simulation
