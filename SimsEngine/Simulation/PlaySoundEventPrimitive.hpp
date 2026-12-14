#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class PlaySoundEventPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr int BankOne = 0;
    static constexpr int BankTwo = 1;
    static constexpr std::uint8_t AnyOwnerFlags = 0xFF;
    static constexpr std::uint8_t StackObjectOwnerMask = 2;
    static constexpr int FlagsField = 4;
};

}  // namespace SimsEngine::Simulation
