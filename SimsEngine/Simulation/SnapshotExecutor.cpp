#include "SimsEngine/Simulation/SnapshotExecutor.hpp"

#include <limits>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/RouteExecutor.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

namespace {

bool OnLotEdge(int x, int y, int size) { return x <= 0 || y <= 0 || x >= size - 1 || y >= size - 1; }

}  // namespace

PrimitiveResult SnapshotExecutor::PlaceAtFreePosition(SimulationWorld& world, XObject* me, ObjectPosition position,
                                                      int directionMask, bool bypassPlacementChecks,
                                                      TreeStack* checkStack) {
    if (!me) throw Base::ArgumentNullException("me");
    const int x = position.X >> 4;
    const int y = position.Y >> 4;
    if (!bypassPlacementChecks && OnLotEdge(x, y, world.ActiveLotDimension())) {
        world.LastPlacementFailureCode = 1;
        return PrimitiveResult::False;
    }
    const auto* found = world.LotRoomMaps.Find(position.Height);
    if (!found) return PrimitiveResult::False;
    const auto map = *found;
    if (!bypassPlacementChecks && !SameRoomAndUnblocked(world, *map, me, position)) return PrimitiveResult::False;

    if (!world.CanPlaceRouteCandidate(me, position, nullptr, -1, checkStack)) return PrimitiveResult::False;
    world.PlaceObject(me, position, checkStack);
    (*me)[ObjectData::Direction] = static_cast<std::int16_t>(directionMask & 7);
    CompletePlacement(world, me);
    return PrimitiveResult::True;
}

PrimitiveResult SnapshotExecutor::PlaceAtAnchorPosition(SimulationWorld& world, XObject* me, XObject* target,
                                                        ObjectPosition position, int directionMask,
                                                        bool checkWallFootprint, TreeStack* checkStack) {
    if (!me) throw Base::ArgumentNullException("me");
    if (!target) throw Base::ArgumentNullException("target");
    const int x = position.X >> 4;
    const int y = position.Y >> 4;
    if (OnLotEdge(x, y, world.ActiveLotDimension())) return PrimitiveResult::False;
    const auto* found = world.LotRoomMaps.Find(position.Height);
    if (!found) return PrimitiveResult::False;
    const auto map = *found;
    if (!SameRoomAndUnblocked(world, *map, me, position)) return PrimitiveResult::False;

    const int occupant = world.TileValueAt(x, y, position.Height);
    if (occupant != 0 && occupant != target->ClockManagerIndex && occupant != me->ClockManagerIndex)
        return PrimitiveResult::False;

    if (checkWallFootprint && !PassesSlotWallCheck(world, me, position, directionMask)) return PrimitiveResult::False;

    world.PlaceObject(me, position, checkStack);
    (*me)[ObjectData::Direction] = static_cast<std::int16_t>(directionMask & 7);
    CompletePlacement(world, me);
    return PrimitiveResult::True;
}

PrimitiveResult SnapshotExecutor::PlaceInFootprintSlot(SimulationWorld& world, XObject* me, XObject* target,
                                                       int slotIndex, int directionMask, bool bypassPlacementChecks,
                                                       bool checkWallFootprint, TreeStack* checkStack) {
    if (!me) throw Base::ArgumentNullException("me");
    if (!target) throw Base::ArgumentNullException("target");
    const auto* found = world.LotRoomMaps.Find(target->Position.Height);
    if (!bypassPlacementChecks) {
        if (OnLotEdge(target->Position.X >> 4, target->Position.Y >> 4, world.ActiveLotDimension())) {
            world.LastPlacementFailureCode = 1;
            return PrimitiveResult::False;
        }
        if (!found) return PrimitiveResult::False;
        const auto map = *found;
        if (!SameRoomAndUnblocked(world, *map, me, target->Position)) return PrimitiveResult::False;
    } else if (!found) {
        return PrimitiveResult::False;
    }
    if (static_cast<std::uint32_t>(slotIndex) >= target->FootprintSlots.size()) {
        world.LastPlacementFailureCode = 0x0d;
        return PrimitiveResult::False;
    }

    if (!world.CanPlaceRouteCandidate(me, target->Position, target, slotIndex)) return PrimitiveResult::False;
    if (checkWallFootprint && !PassesSlotWallCheck(world, me, target->Position, directionMask)) {
        world.LastPlacementFailureCode = 7;
        (*me)[ObjectData::PrimitiveResultId] = 0;
        return PrimitiveResult::False;
    }
    if (slotIndex + 1 > std::numeric_limits<std::int16_t>::max())
        throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    world.PlaceObject(me, target->Position, checkStack, target, static_cast<std::int16_t>(slotIndex + 1));
    (*me)[ObjectData::Direction] = static_cast<std::int16_t>(directionMask & 7);
    CompletePlacement(world, me);
    return PrimitiveResult::True;
}

void SnapshotExecutor::CompletePlacement(SimulationWorld& world, XObject* me) {
    if (auto* person = dynamic_cast<XPerson*>(me)) {
        person->RefreshFootprintBounds();
        person->AnimatorRootX.reset();
        person->AnimatorRootY.reset();
        person->AnimatorRootDirection.reset();
        person->AnimatorPoolTile = world.IsPoolTile(person->Position);
    } else if (me->TypeRecord) {
        me->FootprintBounds = SimulationWorld::PlacementFootprintBounds(me, me->Position);
        me->FootprintBoundsDirection = (*me)[ObjectData::Direction];
    }
    (*me)[ObjectData::PrimitiveResult] = 0;
}

bool SnapshotExecutor::SameRoomAndUnblocked(SimulationWorld& world, const World::RoomMap& map, XObject* me,
                                            ObjectPosition destination) {
    const int toX = destination.X >> 4;
    const int toY = destination.Y >> 4;
    const auto destinationRoom = map.RoomAt(toX, toY);
    if (destinationRoom == World::RoomMap::NoRoom ||
        (*me)[ObjectData::Room] != static_cast<std::int16_t>(destinationRoom))
        return false;
    const int fromX = me->Position.X >> 4;
    const int fromY = me->Position.Y >> 4;
    if (OnLotEdge(fromX, fromY, world.ActiveLotDimension())) return true;
    if (me->Position.X == destination.X && me->Position.Y == destination.Y) return true;

    const int direction =
        RouteExecutor::DirectionToWaypoint({me->Position.X, me->Position.Y}, {destination.X, destination.Y});
    return !world.BlocksRouteDirectionAt(map, fromX, fromY, direction) &&
           !world.BlocksRouteDirectionAt(map, toX, toY, (direction + 4) & 7);
}

bool SnapshotExecutor::PassesSlotWallCheck(SimulationWorld& world, XObject* me, ObjectPosition destination,
                                           int directionMask) {
    Simulation::FootprintBounds proposedBounds;
    {
        struct Restore {
            XObject* Object;
            std::int16_t Direction;
            ~Restore() { (*Object)[ObjectData::Direction] = Direction; }
        } restore{me, (*me)[ObjectData::Direction]};
        (*me)[ObjectData::Direction] = static_cast<std::int16_t>(directionMask & 7);
        auto* person = dynamic_cast<XPerson*>(me);
        proposedBounds = person ? person->FootprintBoundsAt(destination)
                                : SimulationWorld::PlacementFootprintBounds(me, destination);
    }
    return !world.FootprintIntersectsWall(proposedBounds, destination.Height);
}

}  // namespace SimsEngine::Simulation
