#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class NotifyStackObjectOutOfRoomPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::int16_t Sleep = 0;
    static constexpr std::int16_t IdleForInput = 0x11;
};

}  // namespace SimsEngine::Simulation
