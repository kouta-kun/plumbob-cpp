#include "SimsEngine/Simulation/StopAllSoundsPrimitive.hpp"

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult StopAllSoundsPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    const auto word0 = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    std::int16_t ownerId = 0;
    if (word0 == 0) {
        ownerId = me->Id;
    } else if (XObject* stackObject = context.StackObject()) {
        ownerId = stackObject->Id;
    } else {
        ownerId = !me->HasRequestKey ? frame.StackObject : static_cast<std::int16_t>(0);
    }
    if (ownerId != 0) {
        if (ISimulationHost* host = world.Host)
            host->StopOwnerSounds(ownerId);
        else if (world.StopOwnerSounds)
            world.StopOwnerSounds(ownerId);
    }
    return PrimitiveResult::True;
}

}  // namespace SimsEngine::Simulation
