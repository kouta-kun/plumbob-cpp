#pragma once

#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class RandomNumberPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);
    static PrimitiveResult Execute(const TreeContext& context, DataOwner resultOwner, std::int16_t resultData, DataOwner rangeOwner,
                                   std::int16_t rangeData);
};

}  // namespace SimsEngine::Simulation
