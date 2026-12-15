#include "SimsEngine/Simulation/RunFunctionalTreePrimitive.hpp"

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/PersonInteractionStack.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

const std::array<std::int16_t, 15> RunFunctionalTreePrimitive::FunctionNumbers = {
    0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0, 0x1b, 0x0e, 0x1c, 0x10, 0x11, 0x1d};

PrimitiveResult RunFunctionalTreePrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    XObject* stackObject = world.ObjectByStackObject(me, frame.StackObject);
    if (stackObject == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    const auto selector = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    if (selector < 0 || selector > 14) return PrimitiveResult::False;
    std::int16_t function = 0;
    if (selector == LookupSelector) {
        auto* person = dynamic_cast<XPerson*>(context.Me);
        if (person == nullptr || (*person)[PersonData::Gender] > 1) return PrimitiveResult::False;
        function = 0x1a;
    } else {
        function = FunctionNumbers[static_cast<std::size_t>(selector)];
    }
    const std::int16_t treeId = SimulationWorld::FunctionTreeId(stackObject, function);
    if (treeId == 0) return PrimitiveResult::False;
    TreeStack* stack = context.Stack;
    if (stack == nullptr) throw Base::InvalidOperationException("Run Functional Tree needs the tree stack it runs on.");
    const std::shared_ptr<const ITreeTable> table =
        stackObject->TypeRecord != nullptr ? stackObject->TypeRecord->BehaviorScope : nullptr;
    if (table == nullptr) return PrimitiveResult::False;
    const std::int16_t codeOwner = world.ResolveCodeOwner(stackObject, table);
    auto* pushedPerson = dynamic_cast<XPerson*>(me);
    const bool pushed =
        pushedPerson != nullptr
            ? PersonInteractionStack::Push(pushedPerson, stackObject, *stack, table, treeId,
                                           stackObject->StackObjectKey(), (operand[2] & 1) != 0, codeOwner)
            : stack->PushFor(table, stackObject->StackObjectKey(), treeId, codeOwner);
    if (!pushed) return PrimitiveResult::False;
    return PrimitiveResult::Again;
}

}  // namespace SimsEngine::Simulation
