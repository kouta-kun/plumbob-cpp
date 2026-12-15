#include "SimsEngine/Simulation/GrabPrimitive.hpp"

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult GrabPrimitive::Execute(const TreeContext& context, Base::ByteSpan) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    XObject* item = world.ObjectByStackObject(me, frame.StackObject);
    if (item == nullptr) return PrimitiveResult::False;
    if (ISimulationHost* host = world.Host) {
        if (!host->CanGrab(item, me->Position, me, 0)) return PrimitiveResult::False;
        host->Grab(item, me->Position, me, 0);
        return PrimitiveResult::True;
    }

    // Slot 0 is reserved for overlap ancestry; hand placement attaches to slot 1.
    if (!world.CanPlaceRelativeObject(item, me->Position, me, 0)) return PrimitiveResult::False;
    world.PlaceObject(item, me->Position, context.Stack, me, 1);
    return PrimitiveResult::True;
}

}  // namespace SimsEngine::Simulation
