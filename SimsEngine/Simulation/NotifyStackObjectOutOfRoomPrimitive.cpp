#include "SimsEngine/Simulation/NotifyStackObjectOutOfRoomPrimitive.hpp"

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult NotifyStackObjectOutOfRoomPrimitive::Execute(const TreeContext& context, Base::ByteSpan) {
    SimulationWorld& world = *context.World;
    XObject* stackObject = context.StackObject();
    if (stackObject == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    const std::optional<std::int16_t> opcode = world.WaitInstructionOpcode(stackObject);
    if (opcode == Sleep) {
        world.ClearWaitCounter(stackObject);
        world.ClockManager.SetWaitTicksAt(stackObject->ClockManagerIndex, 0);
    } else if (opcode == IdleForInput) {
        world.ClearWaitCounter(stackObject);
    }
    return PrimitiveResult::True;
}

}  // namespace SimsEngine::Simulation
