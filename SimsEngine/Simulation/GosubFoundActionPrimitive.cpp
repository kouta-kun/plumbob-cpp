#include "SimsEngine/Simulation/GosubFoundActionPrimitive.hpp"

#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Simulation/PersonInteractionStack.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult GosubFoundActionPrimitive::Execute(const TreeContext& context) {
    SimulationWorld& world = *context.World;
    StackFrame& frame = *context.Frame;
    XPerson* me = Person(context);

    const std::int16_t stackObject = frame.StackObject;
    if (stackObject == 0) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    XObject* target = me->ObjectTableEntry(stackObject);
    if (target == nullptr) return PrimitiveResult::False;
    if (target->TypeRecord == nullptr || target->TypeRecord->Interactions == nullptr) return PrimitiveResult::False;
    std::vector<FoundAction> table;
    for (const auto& interaction : target->TypeRecord->Interactions->Interactions())
        table.push_back(FoundAction::FromTtab(interaction));

    const std::int16_t key = (*me)[ObjectData::TreeTableEntry];
    const std::optional<FoundAction> found = FindKey(table, key);
    if (!found) throw SimulationException(SimulationError::ReferenceToTreeTableEntryThatDoesNotExist);
    TreeStack* stack = context.Stack;
    if (stack == nullptr)
        throw Base::InvalidOperationException("Gosub Found Action must run on the person's native execution stack.");
    const std::shared_ptr<const ITreeTable> scope =
        target->TypeRecord != nullptr ? target->TypeRecord->BehaviorScope : nullptr;
    if (scope == nullptr) {
        world.FoundActionPushFailures.push_back(FoundActionPushFailure{me->Id, target->Id, key, found->Action,
                                                                       "target has no hydrated behavior scope"});
        return PrimitiveResult::Yield;
    }
    const std::array<std::int16_t, 4> parameters{0, 0, 0, 0};
    const std::int16_t codeOwner = world.ResolveCodeOwner(target, scope);
    if (!PersonInteractionStack::Push(me, target, *stack, scope, found->Action, target->StackObjectKey(), parameters,
                                      false, codeOwner)) {
        world.FoundActionPushFailures.push_back(FoundActionPushFailure{
            me->Id, target->Id, key, found->Action, "target behavior scope has no enterable action tree"});
        return PrimitiveResult::Yield;
    }
    me->PendingActionRequests.push_back(PersonActionRequest{target, stack->EffectiveDepth(), false});

    world.StartFoundAction(me, target, key, FoundActionPriority);
    return PrimitiveResult::Again;
}

std::optional<FoundAction> GosubFoundActionPrimitive::FindKey(const std::vector<FoundAction>& table, std::int16_t key) {
    for (const FoundAction& entry : table) {
        if (entry.Key == key) return entry;
    }
    return std::nullopt;
}

XPerson* GosubFoundActionPrimitive::Person(const TreeContext& context) {
    if (auto* person = dynamic_cast<XPerson*>(context.Me)) return person;
    throw Base::InvalidOperationException("Object " + std::to_string(context.Me->Id) +
                                          " is not a person; FUN_0045cd1f runs for persons only.");
}

}  // namespace SimsEngine::Simulation
