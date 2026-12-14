#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class TutorialPrimitive {
public:
    static constexpr int TutorialNotice = 0x107;
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::uint8_t ClaimMode = 0;
    static constexpr std::uint8_t ReleaseMode = 1;
    static void SetOwner(SimulationWorld& world, XObject* owner);
};

}  // namespace SimsEngine::Simulation
