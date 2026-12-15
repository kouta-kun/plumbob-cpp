#include "SimsEngine/Simulation/RandomNumberPrimitive.hpp"

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult RandomNumberPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const auto resultData = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const auto resultOwner = static_cast<DataOwner>(operand[2]);
    const auto rangeData = static_cast<std::int16_t>(operand[4] | operand[5] << 8);
    const auto rangeOwner = static_cast<DataOwner>(operand[6]);
    return Execute(context, resultOwner, resultData, rangeOwner, rangeData);
}

PrimitiveResult RandomNumberPrimitive::Execute(const TreeContext& context, DataOwner resultOwner, std::int16_t resultData,
                                               DataOwner rangeOwner, std::int16_t rangeData) {
    const Variable result = Variables::Reference(context, resultOwner, resultData);
    const std::int16_t range = Variables::Get(context, rangeOwner, rangeData);
    if (range == 0) throw SimulationException(SimulationError::RandomNumberRangeEvaluatedToZero);
    if (!result.IsShort() && !result.IsFloat())
        throw SimulationException(SimulationError::ExpressionAttemptingToWriteInAReadOnlyArea);
    const std::uint32_t value =
        context.World->NextRandom() % static_cast<std::uint32_t>(static_cast<std::int32_t>(range));
    if (result.IsShort())
        result.SetShort(static_cast<std::int16_t>(value));
    else
        result.SetFloat(static_cast<float>(static_cast<std::int32_t>(value)));
    return PrimitiveResult::True;
}

}  // namespace SimsEngine::Simulation
