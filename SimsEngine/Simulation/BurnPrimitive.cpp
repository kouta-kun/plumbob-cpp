#include "SimsEngine/Simulation/BurnPrimitive.hpp"

#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult BurnPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    XObject* origin = world.ObjectByStackObject(me, frame.StackObject);
    if (origin == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    if (world.Host == nullptr) {
        if (!SimulationWorld::BurnSourceOnLot(me)) return PrimitiveResult::False;
    } else if (!world.Host->BurnEnabled()) {
        return PrimitiveResult::False;
    }
    const std::uint8_t mode = operand[0];
    const bool strictFlags = (operand[1] & 1) == 0;
    int x = origin->Position.X;
    int y = origin->Position.Y;
    const int height = origin->Position.Height;
    const std::int16_t direction = (*origin)[ObjectData::Direction];
    if (mode == 1) {
        const auto [dx, dy] = LotGeometry::FootprintOffset(direction);
        x += dx;
        y += dy;
    }
    const auto tileX = static_cast<std::int8_t>(x >> 4);
    const auto tileY = static_cast<std::int8_t>(y >> 4);
    const int last = LotGeometry::LotDimension - 1;
    if (tileX <= 0 || tileY <= 0 || tileX >= last || tileY >= last) return PrimitiveResult::False;
    if (world.Host == nullptr) {
        if (mode == 1) {
            const auto* roomMap = world.LotRoomMaps.Find(height);
            if (roomMap == nullptr) return PrimitiveResult::False;
            const auto walls = (*roomMap)->ExpandedWallAt(tileX, tileY);
            if (!walls) return PrimitiveResult::False;
            const std::uint32_t rotatedBit = SimulationWorld::RotatePlacementWallBit(8u, (direction & 7) / 2);
            if ((walls->UInt32At(0) & rotatedBit) != 0) {
                const std::uint16_t category = walls->WallCategory(rotatedBit);
                if (category != 3 && category != 5 && category != 6 && category != 15 && category != 23)
                    return PrimitiveResult::False;
            }
            if ((walls->UInt32At(0) & 0x30u) != 0) return PrimitiveResult::False;
        }
        return world.TryBurnTile(ObjectPosition{x, y, height}, strictFlags) ? PrimitiveResult::True
                                                                            : PrimitiveResult::False;
    }
    ISimulationHost* host = world.Host;
    const auto fire = host->FindObjectType(FireType);
    if (mode == 1 && !host->BurnFootprintClear(tileX, tileY, height, direction)) return PrimitiveResult::False;
    return host->BurnSpread(me, ObjectPosition{x, y, height}, fire, strictFlags) ? PrimitiveResult::True
                                                                                 : PrimitiveResult::False;
}

}  // namespace SimsEngine::Simulation
