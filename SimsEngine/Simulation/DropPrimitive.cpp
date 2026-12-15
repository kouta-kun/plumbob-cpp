#include "SimsEngine/Simulation/DropPrimitive.hpp"

#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult DropPrimitive::Execute(const TreeContext& context, Base::ByteSpan) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    if (me->Slots.size() <= 1) return PrimitiveResult::False;
    XObject* item = world.ObjectByStackObject(me, me->Slots[1]);
    if (item == nullptr) return PrimitiveResult::False;
    const auto offset = LotGeometry::FootprintOffset((*me)[ObjectData::Direction]);
    const ObjectPosition at{me->Position.X + offset.first, me->Position.Y + offset.second, me->Position.Height};
    if (world.Host == nullptr) {
        if (!world.CanPlaceObject(item, at, context.Stack)) return PrimitiveResult::False;
        world.PlaceObject(item, at, context.Stack);
        return PrimitiveResult::True;
    }

    ISimulationHost* host = world.Host;
    if (!host->CanDrop(item, at, nullptr, 0)) return PrimitiveResult::False;
    host->Drop(item, at, nullptr, 0);
    return PrimitiveResult::True;
}

}  // namespace SimsEngine::Simulation
