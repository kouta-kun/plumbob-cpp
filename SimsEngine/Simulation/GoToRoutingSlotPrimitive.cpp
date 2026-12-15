#include "SimsEngine/Simulation/GoToRoutingSlotPrimitive.hpp"

#include "SimsEngine/Simulation/RouteExecutor.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult GoToRoutingSlotPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    if (frame.Waiting()) return Route(world, me, frame, nullptr, context.Stack);
    XObject* stackObject = context.StackObject();
    if (stackObject == nullptr)
        throw SimulationException(SimulationError::ObjectForRoutingDoesNotExistOrIsOutOfBounds);
    ISimulationHost* host = world.Host;
    if (host != nullptr ? !host->RoutingEnabled() : !world.RoutingEnabled) return PrimitiveResult::False;

    const auto index = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const auto mode = static_cast<std::int16_t>(operand[2] | operand[3] << 8);
    std::shared_ptr<RoutingSlotRequest> slot;
    switch (mode) {
        case 0: slot = StackSlot(stackObject, ParameterValue(context, index)); break;
        case 1: slot = StackSlot(stackObject, index); break;
        case 2: slot = host == nullptr ? LotSlot(world, index) : LotSlot(*host, me, index); break;
        default: throw SimulationException(SimulationError::InvalidRoutingSlotSpecified);
    }

    slot->Flags &= ~RouteFlag;
    if ((operand[4] & 1) == 0) slot->Flags |= RouteFlag;
    if (ISimulationHost* routeHost = world.Host) return routeHost->Route(me, frame, slot);
    return RouteExecutor::Start(world, me, frame, stackObject, slot, context.Stack);
}

PrimitiveResult GoToRoutingSlotPrimitive::Route(SimulationWorld& world, XObject* me, StackFrame& frame,
                                                const std::shared_ptr<RoutingSlotRequest>& slot, TreeStack* stack) {
    if (ISimulationHost* host = world.Host) return host->Route(me, frame, slot);
    return RouteExecutor::Continue(world, me, frame, stack);
}

std::int16_t GoToRoutingSlotPrimitive::ParameterValue(const TreeContext& context, std::int16_t index) {
    const std::vector<std::int16_t>& parameters = context.Frame->Parameters;
    if (index >= 0 && index < static_cast<int>(parameters.size())) return parameters[static_cast<std::size_t>(index)];
    throw SimulationException(SimulationError::StackNumberOutOfRange);
}

std::shared_ptr<RoutingSlotRequest> GoToRoutingSlotPrimitive::StackSlot(XObject* stackObject, int index) {
    if (index >= 0 && index < static_cast<int>(stackObject->RoutingSlots.size()))
        return stackObject->RoutingSlots[static_cast<std::size_t>(index)];
    throw SimulationException(SimulationError::InvalidRoutingSlotSpecified);
}

std::shared_ptr<RoutingSlotRequest> GoToRoutingSlotPrimitive::LotSlot(ISimulationHost& host, XObject* me, int index) {
    if (index >= 0 && index < host.LotRoutingSlotCount(me)) return host.LotRoutingSlotAt(me, index);
    throw SimulationException(SimulationError::InvalidRoutingSlotSpecified);
}

std::shared_ptr<RoutingSlotRequest> GoToRoutingSlotPrimitive::LotSlot(SimulationWorld& world, int index) {
    if (index >= 0 && index < static_cast<int>(world.LotRoutingSlots.size()))
        return world.LotRoutingSlots[static_cast<std::size_t>(index)];
    throw SimulationException(SimulationError::InvalidRoutingSlotSpecified);
}

}  // namespace SimsEngine::Simulation
