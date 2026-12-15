#include "SimsEngine/Simulation/TestObjectTypePrimitive.hpp"

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult TestObjectTypePrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const int type = operand[0] | operand[1] << 8 | operand[2] << 16 | operand[3] << 24;
    const auto data = static_cast<std::int16_t>(operand[4] | operand[5] << 8);
    const auto owner = static_cast<DataOwner>(operand[6]);
    const std::int16_t id = Variables::Get(context, owner, data);
    XObject* item = context.World->ObjectByStackObject(context.Me, id);
    if (item == nullptr) item = context.World->ObjectById(id);
    if (item == nullptr) throw SimulationException(SimulationError::CouldNotFindObjectReference);
    const auto entry = item->TypeRecord;
    if (entry == nullptr) return PrimitiveResult::False;
    if (entry->Key == type) return PrimitiveResult::True;
    return entry->AlternativeTypeKey == type ? PrimitiveResult::True : PrimitiveResult::False;
}

}  // namespace SimsEngine::Simulation
