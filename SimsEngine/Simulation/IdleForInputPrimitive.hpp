#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class IdleForInputPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);
    static bool ShouldInterrupt(SimulationWorld& world, XPerson* me);

private:
    static constexpr int QueueMask = 7;
    static constexpr int BusyFlag = 2;
    static constexpr float Floor = -99.0f;
    static bool QueueInterrupts(XPerson* me);
    static bool QueueHasAction(XPerson* me, StackFrame& frame);
    static XPerson* Person(const TreeContext& context);
    static void TraceQueuedStart(SimulationWorld& world, XPerson* person, XObject* target, const ActionQueueSlot& action,
                                 bool targetScopeFound, bool passed, bool pushed);
};

}  // namespace SimsEngine::Simulation
