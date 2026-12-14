#pragma once

#include "SimsEngine/Simulation/FindLocationParams.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class FindLocationForPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static FindLocationParams SearchParameters(int x, int y, int height, std::int16_t direction, std::uint8_t flags,
                                               bool randomizeCenter = false, bool hasTarget = false);
};

}  // namespace SimsEngine::Simulation
