#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class SetBalloonHeadlinePrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr int PriorityTwoTable = 4;
    static constexpr int TypeBalloonTable = 7;
    static constexpr std::uint8_t LabelTable = 1;
    static constexpr std::int16_t LabelIndex = 3;
    static constexpr std::int16_t Permanent = -1;
    static constexpr std::int16_t ClearIdleWaitTicks = -2;
    static bool TryGetHostlessTypeSelectorKey(SimulationWorld& world, XObject* me, StackFrame& frame, std::int16_t word0,
                                              std::uint8_t selector, int& typeKey);
    static bool MasterTypeKey(SimulationWorld& world, const TypeRecord* type, int& typeKey);
    static int MasterTypeKey(SimulationWorld& world, int typeKey);
    static bool ShowTypeBalloon(const TreeContext& context, ISimulationHost& host, XObject* owner, std::int16_t word0, std::uint8_t selector);
    static bool ShowAlternative(ISimulationHost& host, XObject* owner, XObject* entry);
};

}  // namespace SimsEngine::Simulation
