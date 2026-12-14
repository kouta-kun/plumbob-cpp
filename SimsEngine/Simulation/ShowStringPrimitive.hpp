#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class ShowStringPrimitive {
public:
    static constexpr int UiMessage = 0xeb;
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr int SemiGlobalTreeIdStart = 8192;
    static std::optional<std::string> StringTableEntry(StackFrame& frame, SimulationWorld& world, XObject* stackObject,
                                                       XObject* me, std::int16_t table, int index);
};

}  // namespace SimsEngine::Simulation
