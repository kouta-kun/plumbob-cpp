#include "SimsEngine/Simulation/GetDirectionToPrimitive.hpp"

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult GetDirectionToPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const Variable output = Variables::Reference(
        context, static_cast<DataOwner>(static_cast<std::int16_t>(operand[2] | operand[3] << 8)),
        static_cast<std::int16_t>(operand[0] | operand[1] << 8));
    const bool byVariable = (operand[4] & 1) != 0;
    const std::int16_t targetId =
        byVariable ? Variables::Get(context, static_cast<DataOwner>(operand[5]),
                                    static_cast<std::int16_t>(operand[6] | operand[7] << 8))
                   : Variables::Get(context, DataOwner::My, ObjectIdData);
    XObject* self = context.World->ObjectTableEntry(targetId);
    if (self == nullptr) self = context.World->ObjectByStackObject(context.Me, targetId);
    if (self == nullptr) self = context.World->ObjectById(targetId);
    if (self == nullptr) throw SimulationException(SimulationError::CouldNotFindObjectReference);
    XObject* stackObject = context.World->ObjectByStackObject(context.Me, context.Frame->StackObject);
    if (stackObject == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    const std::int16_t direction = DirectionBetween(self->Position, stackObject->Position);
    const auto stored = static_cast<std::int16_t>(direction + 8);
    if (!output.IsShort()) throw SimulationException(SimulationError::ExpressionAttemptingToWriteInAReadOnlyArea);
    output.SetShort(static_cast<std::int16_t>(stored % 8));
    return PrimitiveResult::True;
}

// Returns 0=-Y, 2=+X, 4=+Y, 6=-X; identical positions yield 3 per Sims.exe.
std::int16_t GetDirectionToPrimitive::DirectionBetween(ObjectPosition self, ObjectPosition other) {
    const int dx = other.X - self.X;
    const int dy = other.Y - self.Y;
    const int absoluteX = dx < 0 ? -dx : dx;
    const int absoluteY = dy < 0 ? -dy : dy;
    int result = 0;
    if (absoluteX * 2 < absoluteY)
        result = 4;
    else
        result = absoluteX <= absoluteY * 2 ? 3 : 2;
    if (dx < 0) result = result == 2 ? 6 : result == 3 ? 5 : result;
    if (dy < 0) result = result == 3 ? 1 : result == 4 ? 0 : result == 5 ? 7 : result;
    return static_cast<std::int16_t>(result);
}

}  // namespace SimsEngine::Simulation
