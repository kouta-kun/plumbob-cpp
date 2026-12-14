#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class RunTreeByNamePrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr int ModeStackObject = 1;
    static constexpr int ModePush = 2;
    static std::optional<std::string> StringTableEntry(StackFrame& frame, SimulationWorld& world, XObject* stackObject,
                                                       XObject* me, std::int16_t table, int stringScopeFlag, int index);
};

}  // namespace SimsEngine::Simulation
