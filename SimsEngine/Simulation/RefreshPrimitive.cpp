#include "SimsEngine/Simulation/RefreshPrimitive.hpp"

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult RefreshPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    const auto mode = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const auto selector = static_cast<std::int16_t>(operand[2] | operand[3] << 8);
    if (mode != 0 && mode != 1) throw SimulationException(SimulationError::BadParameterToUpdatePrimitive);
    XObject* subject = mode == 0 ? me : world.ObjectByStackObject(me, frame.StackObject);
    if (subject == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    if (selector < 0 || selector > 2) throw SimulationException(SimulationError::BadParameterToUpdatePrimitive);
    switch (selector) {
        case 0:
            world.RequestDisplayRefresh();
            break;
        case 1:
            world.DispatchNotice(RefreshNotice, subject->Id);
            break;
        case 2: {
            const std::int16_t room = (*subject)[ObjectData::Room];
            if (room != NoRoom) {
                const auto roomId = static_cast<std::uint16_t>(room);
                const RoomRefreshResult refresh = world.RefreshRoomRecord(roomId);
                if (refresh == RoomRefreshResult::ManagerUnavailable && world.Host != nullptr)
                    world.Host->RefreshRoom(roomId);
            }
            break;
        }
    }
    return PrimitiveResult::True;
}

}  // namespace SimsEngine::Simulation
