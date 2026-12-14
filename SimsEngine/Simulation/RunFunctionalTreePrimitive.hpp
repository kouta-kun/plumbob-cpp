#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class RunFunctionalTreePrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static const std::array<std::int16_t, 15> FunctionNumbers;
    static constexpr int LookupSelector = 8;
};

}  // namespace SimsEngine::Simulation
