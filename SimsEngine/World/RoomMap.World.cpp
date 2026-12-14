// The part of RoomMap.cs that reads the live world. Kept apart so that the rest links without the simulation.
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::World {

RoomObjectStatisticsContribution RoomObjectStatistics::AccumulateTile(Simulation::SimulationWorld& world, int tileX,
                                                                      int tileY, int level, std::uint16_t statisticsWord0,
                                                                      bool roomBranchFlag, const LightingGate& lightingGate,
                                                                      const RoomLightGridCallbackContext* lightGrid) {
    return AccumulateKnown(world.ObjectsAtTile(tileX, tileY, level), statisticsWord0, roomBranchFlag, lightingGate,
                           lightGrid);
}

}  // namespace SimsEngine::World
