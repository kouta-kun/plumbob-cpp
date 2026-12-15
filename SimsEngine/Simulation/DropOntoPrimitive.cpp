#include "SimsEngine/Simulation/DropOntoPrimitive.hpp"

#include <limits>
#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

const ObjectPosition DropOntoPrimitive::Place{-16, -16, 1};

PrimitiveResult DropOntoPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    const std::int16_t slot = Value(frame, operand, 0);
    const std::int16_t flag = Value(frame, operand, 4);
    const int slotVectorIndex = slot + 1;  // Slot index 0 is reserved for the overlap ancestry chain.
    if (slot < 0 || slotVectorIndex >= static_cast<int>(me->Slots.size()))
        throw SimulationException(SimulationError::SlotNumberOutOfRange);
    XObject* stackObject = world.ObjectByStackObject(me, frame.StackObject);
    if (stackObject == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    const std::int16_t key = me->Slots[static_cast<std::size_t>(slotVectorIndex)];
    if (key == 0) return PrimitiveResult::False;
    XObject* target = world.ObjectByStackObject(me, key);
    if (target == nullptr)
        throw Base::InvalidOperationException("Slot " + std::to_string(slot) + " of object " + std::to_string(me->Id) +
                                              " holds manager key " + std::to_string(key) +
                                              ", which is not on the lot.");
    if (ISimulationHost* host = world.Host) {
        if (!host->CanDropOnto(target, Place, stackObject, flag)) return PrimitiveResult::False;
        host->DropOnto(target, Place, stackObject, flag);
        return PrimitiveResult::True;
    }

    if (!world.CanPlaceRelativeObject(target, Place, stackObject, flag)) return PrimitiveResult::False;
    if (flag + 1 > std::numeric_limits<std::int16_t>::max())
        throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    world.PlaceObject(target, Place, context.Stack, stackObject, static_cast<std::int16_t>(flag + 1));
    return PrimitiveResult::True;
}

std::int16_t DropOntoPrimitive::Value(StackFrame& frame, Base::ByteSpan operand, int at) {
    const auto selector = static_cast<std::int16_t>(operand[at] | operand[at + 1] << 8);
    const auto value = static_cast<std::int16_t>(operand[at + 2] | operand[at + 3] << 8);
    if (selector == 0) return value;
    if (value < 0 || value >= static_cast<int>(frame.Parameters.size()))
        throw SimulationException(SimulationError::StackNumberOutOfRange);
    return frame.Parameters[static_cast<std::size_t>(value)];
}

}  // namespace SimsEngine::Simulation
