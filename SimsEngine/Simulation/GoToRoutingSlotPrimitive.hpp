#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class GoToRoutingSlotPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::uint32_t RouteFlag = 0x4000;
    static PrimitiveResult Route(SimulationWorld& world, XObject* me, StackFrame& frame, const std::shared_ptr<RoutingSlotRequest>& slot,
                                 TreeStack* stack);
    static std::int16_t ParameterValue(const TreeContext& context, std::int16_t index);
    static std::shared_ptr<RoutingSlotRequest> StackSlot(XObject* stackObject, int index);
    static std::shared_ptr<RoutingSlotRequest> LotSlot(ISimulationHost& host, XObject* me, int index);
    static std::shared_ptr<RoutingSlotRequest> LotSlot(SimulationWorld& world, int index);
};

}  // namespace SimsEngine::Simulation
