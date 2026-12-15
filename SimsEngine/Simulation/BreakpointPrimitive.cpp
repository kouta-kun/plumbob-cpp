#include "SimsEngine/Simulation/BreakpointPrimitive.hpp"

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult BreakpointPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const auto data = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const auto owner = static_cast<DataOwner>(static_cast<std::int16_t>(operand[2] | operand[3] << 8));
    if (Variables::Get(context, owner, data) != 0) throw SimulationException(SimulationError::TreeBreakEncountered);
    return PrimitiveResult::True;
}

}  // namespace SimsEngine::Simulation
