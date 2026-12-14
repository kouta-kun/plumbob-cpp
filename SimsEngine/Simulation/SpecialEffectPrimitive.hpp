#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class SpecialEffectPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::int16_t StartIndex = 11;
    static constexpr std::int16_t StartValue = 1;
    static constexpr int MillisecondsPerUnit = 1000;
    static constexpr std::uint8_t LocalValueFlag = 0x20;
    static constexpr int Starting = 1;
    static bool StartHeadless(SimulationWorld& world, XObject* me, XObject* stackObject, const SpecialEffectRequest& request,
                              const Content::BehaviorScope* scope, std::int16_t treeId);
};

}  // namespace SimsEngine::Simulation
