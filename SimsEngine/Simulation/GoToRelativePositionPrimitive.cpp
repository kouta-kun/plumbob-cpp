#include "SimsEngine/Simulation/GoToRelativePositionPrimitive.hpp"

#include "SimsEngine/Simulation/RouteExecutor.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

void GoToRelativePositionPrimitive::AddDirection(RoutingSlotRequest& slot, int direction) {
    slot.Flags |= 1u << direction;
}

PrimitiveResult GoToRelativePositionPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    if (frame.Waiting()) {
        if (ISimulationHost* waitingHost = world.Host) return waitingHost->Route(me, frame, nullptr);
        return RouteExecutor::Continue(world, me, frame, context.Stack);
    }
    const auto slot = std::make_shared<RoutingSlotRequest>();
    slot->Standing = 1;
    slot->MinProximity = 16;
    slot->MaxProximity = 16;
    slot->OptimalProximity = 16;
    if ((operand[6] & 2) == 0) slot->Flags |= 0x4000;
    if ((operand[6] & 4) != 0) slot->Flags |= 0x8000;
    slot->CheckCandidateFootprintAgainstWall = (operand[6] & 4) != 0;

    const auto direction = static_cast<std::int8_t>(operand[2]);
    switch (direction) {
        case -2:
            slot->Flags &= ~0xffu;
            break;
        case 1:
        case 3:
        case 5:
        case 7:
            AddDirection(*slot, direction - 1);
            AddDirection(*slot, (direction + 1) % 8);
            break;
        case 0:
        case 2:
        case 4:
        case 6:
            AddDirection(*slot, direction);
            break;
        default:
            AddDirection(*slot, 0);
            AddDirection(*slot, 2);
            AddDirection(*slot, 4);
            AddDirection(*slot, 6);
            slot->MaxProximity = 32;
            break;
    }

    const auto facing = static_cast<std::int8_t>(operand[3]);
    if (facing == -2)
        slot->Facing = -2;
    else if (facing == -1)
        slot->Facing = -3;
    else if (facing >= 0 && facing <= 7)
        slot->Facing = facing;
    else
        return PrimitiveResult::False;
    if (ISimulationHost* host = world.Host) return host->Route(me, frame, slot);
    XObject* anchor = context.StackObject();
    if (anchor == nullptr || !world.RoutingEnabled) return PrimitiveResult::False;
    return RouteExecutor::Start(world, me, frame, anchor, slot, context.Stack);
}

}  // namespace SimsEngine::Simulation
