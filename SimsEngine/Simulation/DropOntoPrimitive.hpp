#pragma once

#include "SimsEngine/Simulation/ObjectPosition.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class DropOntoPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static const ObjectPosition Place;
    static std::int16_t Value(StackFrame& frame, Base::ByteSpan operand, int at);
};

}  // namespace SimsEngine::Simulation
