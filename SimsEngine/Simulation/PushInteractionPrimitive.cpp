#include "SimsEngine/Simulation/PushInteractionPrimitive.hpp"

#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Simulation/InteractionTestEvaluator.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult PushInteractionPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    const std::uint8_t interactionId = operand[0];
    const std::uint8_t flags = operand[3];

    XObject* owner = me->ObjectTableEntry(OwnerIndex(frame, operand[1], flags));
    if (owner == nullptr) throw SimulationException(SimulationError::CouldNotFindObjectReference);
    const std::shared_ptr<const Formats::InteractionTable> interactions = world.EffectiveInteractions(owner);
    if (interactions == nullptr) throw SimulationException(SimulationError::TreeTableNotFound);
    const Formats::Interaction* interaction = nullptr;
    for (const Formats::Interaction& candidate : interactions->Interactions()) {
        if (candidate.TtaIndex == interactionId) {
            interaction = &candidate;
            break;
        }
    }
    if (interaction == nullptr)
        throw SimulationException(SimulationError::ReferenceToTreeTableEntryThatDoesNotExist);

    XObject* stackObject = me->ObjectTableEntry(frame.StackObject);
    if (stackObject == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    auto* person = dynamic_cast<XPerson*>(stackObject);
    if (person == nullptr || stackObject->Definition.at(DefinitionTypeField) != XPerson::PersonType)
        throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);

    const int priority = Priority(me, operand[2]);
    XObject* secondary = nullptr;
    if ((flags & SecondaryFlag) != 0) {
        if (operand[4] >= frame.Locals.size()) throw SimulationException(SimulationError::LocalOutOfRange);
        secondary = me->ObjectTableEntry(frame.Locals[operand[4]]);
    }

    const int recordFlags = ((flags & 4) != 0 ? RecordFlagTwo : 0) | ((flags & 8) != 0 ? RecordFlagSixtyFour : 0);
    if ((interaction->Flags & 4) == 0)
        return world.EnqueueInteractionAction(person, owner, *interaction, interactionId, priority, secondary,
                                              (flags & SecondaryFlag) != 0, recordFlags)
                   ? PrimitiveResult::True
                   : PrimitiveResult::False;

    const auto immediate = std::make_shared<ActionQueueSlot>();
    immediate->Person = person;
    immediate->Owner = owner;
    immediate->Secondary = (flags & SecondaryFlag) != 0 ? secondary : owner;
    immediate->SetInteractionId(interactionId);
    immediate->ActionTree = interaction->ActionTree;
    immediate->Threshold = priority;
    immediate->Flags = (interaction->Flags & 0x100) != 0 ? 1 : 0;
    InteractionTestEvaluator::Evaluate(world, person, {immediate}, false);
    if ((immediate->Flags & InteractionTestEvaluator::Passed) == 0) return PrimitiveResult::False;
    if (world.ImmediateInteractionRunning) return PrimitiveResult::False;

    const std::shared_ptr<const ITreeTable> scope =
        owner->TypeRecord != nullptr ? owner->TypeRecord->BehaviorScope : nullptr;
    if (scope == nullptr)
        throw Base::InvalidOperationException("Object " + std::to_string(owner->Id) +
                                              ": Run Immediately interaction has no behavior scope.");

    // The C# finally block.
    struct Restore {
        SimulationWorld& World;
        XPerson* Person;
        std::int16_t PreviousPriority;
        std::shared_ptr<ActionQueueSlot> PreviousImmediate;
        XPerson* PreviousImmediatePerson;
        ~Restore() {
            Person->SetActivePriority(PreviousPriority);
            World.ImmediateInteractionRunning = false;
            World.ActiveImmediateAction = std::move(PreviousImmediate);
            World.ActiveImmediatePerson = PreviousImmediatePerson;
        }
    };
    const std::int16_t previousPriority = person->ActivePriority();
    const std::shared_ptr<ActionQueueSlot> previousImmediate = world.ActiveImmediateAction;
    XPerson* previousImmediatePerson = world.ActiveImmediatePerson;
    world.ImmediateInteractionRunning = true;
    world.ActiveImmediateAction = immediate;
    world.ActiveImmediatePerson = person;
    person->SetActivePriority(static_cast<std::int16_t>(priority));
    const Restore restore{world, person, previousPriority, previousImmediate, previousImmediatePerson};
    TreeRunner::RunWithParameters(world, person, scope, static_cast<std::int16_t>(interaction->ActionTree),
                                  owner->StackObjectKey(), immediate->Parameters);
    return PrimitiveResult::True;
}

std::int16_t PushInteractionPrimitive::OwnerIndex(StackFrame& frame, std::uint8_t index, std::uint8_t flags) {
    if ((flags & LocalsFlag) != 0) {
        if (index >= frame.Locals.size()) throw SimulationException(SimulationError::LocalOutOfRange);
        return frame.Locals[index];
    }
    if (index >= frame.Parameters.size()) throw SimulationException(SimulationError::StackNumberOutOfRange);
    return frame.Parameters[index];
}

int PushInteractionPrimitive::Priority(XObject* me, std::uint8_t mode) {
    switch (mode) {
        case InheritedPriorityMode: {
            auto* executing = dynamic_cast<XPerson*>(me);
            return executing != nullptr && executing->Definition.at(DefinitionTypeField) == XPerson::PersonType
                       ? executing->ActivePriority()
                       : 1;
        }
        case 1: return 100;
        case 2: return 2;
        case 3: return 50;
        default: throw SimulationException(SimulationError::UnrecognizedPriorityValue);
    }
}

}  // namespace SimsEngine::Simulation
