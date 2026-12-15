#pragma once

#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/World/RoofGrid.hpp"

namespace SimsEngine::World {

class LotRoofGrid {
    static constexpr int StairsBuildModeType = 3;

public:
    static RoofGrid Build(const Formats::IffFile& lot, int level, const std::vector<Simulation::XObject*>& objects,
                          bool grow = false);

    static RoofGrid Build(const Formats::IffFile& lot, int level, const std::vector<Simulation::XObject*>& objects,
                          const RoofGrid* upperRoof);

    static RoofGrid Seed(const Formats::IffFile& lot, int level, const std::vector<Simulation::XObject*>& objects);
};

}  // namespace SimsEngine::World
