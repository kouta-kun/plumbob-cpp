#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/ObjectPosition.hpp"

namespace SimsEngine::Simulation {

class SnapshotExecutor {
public:
    static PrimitiveResult PlaceAtFreePosition(SimulationWorld& world, XObject* me, ObjectPosition position,
                                               int directionMask, bool bypassPlacementChecks,
                                               TreeStack* checkStack = nullptr);
    static PrimitiveResult PlaceAtAnchorPosition(SimulationWorld& world, XObject* me, XObject* target,
                                                 ObjectPosition position, int directionMask, bool checkWallFootprint,
                                                 TreeStack* checkStack = nullptr);
    static PrimitiveResult PlaceInFootprintSlot(SimulationWorld& world, XObject* me, XObject* target, int slotIndex,
                                                int directionMask, bool bypassPlacementChecks, bool checkWallFootprint,
                                                TreeStack* checkStack = nullptr);

private:
    static void CompletePlacement(SimulationWorld& world, XObject* me);
    static bool SameRoomAndUnblocked(SimulationWorld& world, const World::RoomMap& map, XObject* me,
                                     ObjectPosition destination);
    static bool PassesSlotWallCheck(SimulationWorld& world, XObject* me, ObjectPosition destination, int directionMask);
};

}  // namespace SimsEngine::Simulation
