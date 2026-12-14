#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class BurnPrimitive {
public:
    static constexpr int FireType = 0x24C95F99;
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);
};

}  // namespace SimsEngine::Simulation
