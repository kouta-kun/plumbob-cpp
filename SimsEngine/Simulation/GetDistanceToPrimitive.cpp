#include "Base/FloatClass.hpp"
#include "SimsEngine/Simulation/GetDistanceToPrimitive.hpp"

#include <cmath>

#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult GetDistanceToPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const auto index = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    if (index < 0 || index >= TemporaryCount) throw SimulationException(SimulationError::TemporaryReferenceOutOfRange);
    const bool byVariable = (operand[2] & 1) != 0;
    const std::int16_t targetId =
        byVariable ? Variables::Get(context, static_cast<DataOwner>(operand[3]),
                                    static_cast<std::int16_t>(operand[4] | operand[5] << 8))
                   : Variables::Get(context, DataOwner::My, ObjectIdData);
    XObject* target = context.World->ObjectTableEntry(targetId);
    if (target == nullptr) target = context.World->ObjectByStackObject(context.Me, targetId);
    if (target == nullptr) throw SimulationException(SimulationError::CouldNotFindObjectReference);
    XObject* stackObject = context.World->ObjectByStackObject(context.Me, context.Frame->StackObject);
    if (stackObject == nullptr) throw SimulationException(SimulationError::CouldNotFindObjectReference);
    context.Me->Temporaries.at(static_cast<std::size_t>(index)) = Ftol16(DistanceBetween(target, stackObject));
    return PrimitiveResult::True;
}

double GetDistanceToPrimitive::DistanceBetween(XObject* self, XObject* other) {
    if (other->Definition.at(9) == 7) return 0;
    const int dx = self->Position.X - other->Position.X;
    const int dy = self->Position.Y - other->Position.Y;
    const int dz = LotGeometry::ElevationDelta(self->Position.Height, other->Position.Height) * 20;
    const int planar = dx * dx + dy * dy;
    return std::sqrt(static_cast<double>(dz) * dz + planar * static_cast<double>(1.0f / 256.0f));
}

std::int16_t GetDistanceToPrimitive::Ftol16(double value) {
    return Base::IsNaN(value) || value >= 9223372036854775808.0 || value < -9223372036854775808.0
               ? static_cast<std::int16_t>(0)
               : static_cast<std::int16_t>(static_cast<std::int64_t>(value));
}

}  // namespace SimsEngine::Simulation
