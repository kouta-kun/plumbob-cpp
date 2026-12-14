#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class PushInteractionPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr int DefinitionTypeField = 9;
    static constexpr int InheritedPriorityMode = 0;
    static constexpr int SecondaryFlag = 1;
    static constexpr int LocalsFlag = 2;
    static constexpr int RecordFlagTwo = 0x2;
    static constexpr int RecordFlagSixtyFour = 0x40;
    static std::int16_t OwnerIndex(StackFrame& frame, std::uint8_t index, std::uint8_t flags);
    static int Priority(XObject* me, std::uint8_t mode);
};

}  // namespace SimsEngine::Simulation
