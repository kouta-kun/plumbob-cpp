#include "SimsEngine/Simulation/SetMotiveChangePrimitive.hpp"

#include <string>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

const float SetMotiveChangePrimitive::RateScale = Base::BinaryPrimitives::Int32BitsToSingle(0x3a11a2b4);

PrimitiveResult SetMotiveChangePrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    XPerson* person = Person(context);
    const std::uint8_t flags = operand[3];
    if ((flags & 1) != 0) {
        person->MotiveChanges.clear();
        return PrimitiveResult::True;
    }

    const std::uint8_t motive = operand[2];
    if (motive < 5 || (motive > 9 && (motive < 14 || motive > 15)))
        throw SimulationException(SimulationError::MotiveNumberOutOfRange);
    const std::int16_t rate = Variables::Get(context, static_cast<DataOwner>(operand[0]), Data(operand, 4));
    const std::int16_t target = Variables::Get(context, static_cast<DataOwner>(operand[1]), Data(operand, 6));
    person->MotiveChanges.push_back(MotiveChange{static_cast<Motive>(motive), static_cast<float>(rate) * RateScale,
                                                 static_cast<float>(target)});
    return PrimitiveResult::True;
}

std::int16_t SetMotiveChangePrimitive::Data(Base::ByteSpan operand, int at) {
    return static_cast<std::int16_t>(operand[at] | operand[at + 1] << 8);
}

XPerson* SetMotiveChangePrimitive::Person(const TreeContext& context) {
    if (auto* person = dynamic_cast<XPerson*>(context.Me)) return person;
    throw Base::InvalidOperationException("Object " + std::to_string(context.Me->Id) +
                                          " is not a person; FUN_0045cd1f runs for persons only.");
}

}  // namespace SimsEngine::Simulation
