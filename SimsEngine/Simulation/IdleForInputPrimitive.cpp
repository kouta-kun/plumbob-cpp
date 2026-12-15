#include "SimsEngine/Simulation/IdleForInputPrimitive.hpp"

#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Simulation/InteractionTestEvaluator.hpp"
#include "SimsEngine/Simulation/PersonInteractionStack.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult IdleForInputPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    StackFrame& frame = *context.Frame;
    XPerson* me = Person(context);
    const bool idle = ShouldInterrupt(world, me);

    const auto index = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    const auto flag = static_cast<std::int16_t>(operand[2] | operand[3] << 8);
    if (index < 0 || index >= static_cast<int>(frame.Parameters.size()))
        throw SimulationException(SimulationError::StackNumberOutOfRange);
    const auto parameter = static_cast<std::size_t>(index);

    if (!idle) {
        if (frame.Parameters[parameter] != 0) {
            frame.Parameters[parameter]--;
            return PrimitiveResult::Stop;
        }
        me->SetInputFlags(static_cast<std::uint8_t>(me->InputFlags() & static_cast<std::uint8_t>(~XPerson::IdleForInputFlag)));
        return PrimitiveResult::True;
    }

    me->SetInputFlags(static_cast<std::uint8_t>(me->InputFlags() | XPerson::IdleForInputFlag));
    if (flag == 0 || !QueueHasAction(me, frame)) return PrimitiveResult::True;

    std::shared_ptr<ActionQueueSlot> action;
    if (!SimulationWorld::TryDequeueInteractionAction(me, action)) return PrimitiveResult::Stop;
    XObject* target = action->Owner;
    TreeStack* stack = context.Stack;
    std::shared_ptr<TreeStack> savedStack;
    if (stack == nullptr) {
        savedStack = world.SavedExecutionStacks.GetValueOrDefault(me->Id);
        stack = savedStack.get();
    }
    if (stack != nullptr) {
        const std::shared_ptr<const ITreeTable> scope =
            target != nullptr && target->TypeRecord != nullptr ? target->TypeRecord->BehaviorScope : nullptr;
        if (target == nullptr || (target->Flags & 0x40u) != 0 || world.ObjectById(target->Id) != target ||
            scope == nullptr) {
            TraceQueuedStart(world, me, target, *action, false, false, false);
            return PrimitiveResult::Stop;
        }
        InteractionTestEvaluator::Evaluate(world, me, {action}, false);
        const bool passed = (action->Flags & InteractionTestEvaluator::Passed) != 0;
        if (!passed || action->ActionTree == 0) {
            TraceQueuedStart(world, me, target, *action, true, false, false);
            world.RunFunctionToCompletion(target, 4, me->StackObjectKey());
            return PrimitiveResult::Stop;
        }
        const std::int16_t codeOwner = world.ResolveCodeOwner(target, scope);
        const bool pushed =
            PersonInteractionStack::Push(me, target, *stack, scope, static_cast<std::int16_t>(action->ActionTree),
                                         target->StackObjectKey(), action->Parameters, false, codeOwner);
        TraceQueuedStart(world, me, target, *action, true, true, pushed);
        if (!pushed) {
            world.RunFunctionToCompletion(target, 4, me->StackObjectKey());
            return PrimitiveResult::Stop;
        }
        me->PendingActionRequests.push_back(PersonActionRequest{target, stack->EffectiveDepth(), false});
        world.ApplyStartedInteractionAction(me, action);
        frame.Parameters[parameter] = 0;
        frame.WaitState = 1;
        stack->Frames.at(stack->Frames.size() - 1)->StackObject = target->StackObjectKey();
        return PrimitiveResult::Again;
    }

    if (world.Host != nullptr) {
        target = world.Host->StartQueuedAction(me, action);
        if (target == nullptr || (target->Flags & 0x40u) != 0 || world.ObjectById(target->Id) != target)
            return PrimitiveResult::Stop;
        context.World->ApplyStartedInteractionAction(me, action);
        frame.Parameters[parameter] = 0;
        frame.WaitState = 1;
        frame.StackObject = target->Id;
        return PrimitiveResult::Again;
    }

    return PrimitiveResult::Stop;
}

bool IdleForInputPrimitive::ShouldInterrupt(SimulationWorld& world, XPerson* me) {
    if ((*me)[PersonData::NonInterruptible] != 0) return false;
    const bool queueInterrupts = me->ActionQueueEnd != me->ActionQueueCurrent && QueueInterrupts(me);
    if (queueInterrupts) return true;
    if (world.StateClass(world.EffectiveStateValue(me)) != 1 || (*me)[PersonData::PersonType] >= 2) return false;
    if (me->IdleFloat7A8() >= Floor && me->IdleFloat7B0() >= Floor) {
        if (me->IdleFloat7A0() >= Floor) return false;
        if ((*me)[PersonData::Gender] > 1) return false;
    }
    return true;
}

bool IdleForInputPrimitive::QueueInterrupts(XPerson* me) {
    const auto& slot = me->ActionQueue[static_cast<std::size_t>(me->ActionQueueCurrent & QueueMask)];
    return (*me)[PersonData::Priority] < slot->Threshold || (slot->Flags & BusyFlag) != 0;
}

bool IdleForInputPrimitive::QueueHasAction(XPerson* me, StackFrame& frame) {
    if (me->ActionQueueEnd == me->ActionQueueCurrent) return false;
    return frame.WaitState != 1 ||
           (me->ActionQueue[static_cast<std::size_t>(me->ActionQueueCurrent & QueueMask)]->Flags & BusyFlag) != 0;
}

XPerson* IdleForInputPrimitive::Person(const TreeContext& context) {
    if (auto* person = dynamic_cast<XPerson*>(context.Me)) return person;
    throw Base::InvalidOperationException("Object " + std::to_string(context.Me->Id) +
                                          " is not a person; FUN_0045cd1f runs for persons only.");
}

void IdleForInputPrimitive::TraceQueuedStart(SimulationWorld& world, XPerson* person, XObject* target,
                                             const ActionQueueSlot& action, bool targetScopeFound, bool passed,
                                             bool pushed) {
    const std::shared_ptr<const Formats::InteractionTable> table = world.EffectiveInteractions(target);
    const Formats::Interaction* interaction = nullptr;
    if (table != nullptr) {
        for (const Formats::Interaction& entry : table->Interactions()) {
            if (entry.TtaIndex == action.RawDword10) {
                interaction = &entry;
                break;
            }
        }
    }
    const std::int16_t selectionWord = person->SelectionWord5CC();
    const std::int16_t age = (*person)[PersonData::PersonAge];
    const std::int16_t gender = (*person)[PersonData::Gender];
    const int stateClass = world.StateClass(world.EffectiveStateValue(person));
    world.QueuedInteractionStartTrace.push_back(Simulation::QueuedInteractionStartTrace{
        person->Id, target != nullptr ? std::optional<std::int16_t>(target->Id) : std::nullopt,
        static_cast<std::int16_t>(action.ActionTree), targetScopeFound, passed, pushed,
        interaction != nullptr ? interaction->GuardTree : static_cast<std::uint16_t>(0), selectionWord, age, gender,
        stateClass, target != nullptr ? (*target)[ObjectData::Flags] : static_cast<std::int16_t>(0)});
}

}  // namespace SimsEngine::Simulation
