#include "SimsEngine/Simulation/TestSimInteractingWithPrimitive.hpp"

#include <algorithm>
#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult TestSimInteractingWithPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const std::int16_t stackObject = context.Frame->StackObject;
    XPerson* me = Person(context);
    const std::vector<XObject*> list =
        operand[0] == OtherPersonMode ? OtherPerson(context, operand) : me->InteractingObjects;
    const bool result = std::any_of(list.begin(), list.end(), [stackObject](const XObject* interacting) {
        return interacting->StackObjectKey() == stackObject;
    });
    if (context.World->CaptureExecutionTrace) {
        std::vector<std::int16_t> ids;
        for (const XObject* item : list) ids.push_back(item->Id);
        std::vector<std::int16_t> keys;
        for (const XObject* item : list) keys.push_back(item->StackObjectKey());
        context.World->InteractionTestTrace.push_back(SimulationInteractionTestTrace{
            me->Id, context.Frame->TreeId, context.Frame->Instruction, operand[0], stackObject, std::move(ids),
            std::move(keys), result});
    }
    return result ? PrimitiveResult::True : PrimitiveResult::False;
}

std::vector<XObject*> TestSimInteractingWithPrimitive::OtherPerson(const TreeContext& context, Base::ByteSpan operand) {
    const std::int16_t id = Variables::Get(context, static_cast<DataOwner>(operand[1]),
                                           static_cast<std::int16_t>(operand[2] | operand[3] << 8));
    XObject* found = context.World->ObjectTableEntry(id);
    if (found == nullptr) found = context.World->ObjectByStackObject(context.Me, id);
    auto* person = dynamic_cast<XPerson*>(found);
    if (person == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    return person->InteractingObjects;
}

XPerson* TestSimInteractingWithPrimitive::Person(const TreeContext& context) {
    if (auto* person = dynamic_cast<XPerson*>(context.Me)) return person;
    throw Base::InvalidOperationException("Object " + std::to_string(context.Me->Id) +
                                          " is not a person; FUN_0045cd1f runs for persons only.");
}

}  // namespace SimsEngine::Simulation
