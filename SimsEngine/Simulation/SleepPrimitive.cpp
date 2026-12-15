#include "SimsEngine/Simulation/SleepPrimitive.hpp"

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult SleepPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const auto index = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    if (index < 0 || index >= static_cast<int>(frame.Parameters.size()))
        throw SimulationException(SimulationError::StackNumberOutOfRange);
    const std::int16_t managerSlot = me->ClockManagerIndex;
    const bool hasSlot = managerSlot >= 1 && managerSlot <= static_cast<int>(world.ClockManager.Entries.size());
    const std::int16_t waitCell = hasSlot ? world.ClockManager.WaitTicksAt(managerSlot) : static_cast<std::int16_t>(-1);
    std::int16_t& counter = frame.Parameters[static_cast<std::size_t>(index)];
    if (hasSlot && waitCell == 0) {
        counter = 0;
        world.ClockManager.SetWaitTicksAt(managerSlot, -1);
    }
    if (counter <= 0) {
        counter = 0;
        return PrimitiveResult::True;
    }
    if (hasSlot && world.SleepWritesWaitCell(me))
        world.ClockManager.SetWaitTicksAt(managerSlot, static_cast<std::int16_t>(counter - 1));
    else
        counter--;
    return PrimitiveResult::Stop;
}

}  // namespace SimsEngine::Simulation
