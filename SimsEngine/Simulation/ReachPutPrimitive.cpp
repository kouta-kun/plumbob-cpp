#include "SimsEngine/Simulation/ReachPutPrimitive.hpp"

#include <memory>
#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult ReachPutPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    StackFrame& frame = *context.Frame;
    XPerson* me = Person(context);
    const std::unique_ptr<IReachOps> host = Surface(context);
    switch (frame.WaitState) {
        case PhaseStart:
            return Start(context, me, *host, operand);
        case PhaseReaching:
            return Reaching(context, me, *host, operand);
        case PhaseActed:
            return Finish(me, *host, true);
        case PhaseRefused:
            return Finish(me, *host, false);
        default:
            return PrimitiveResult::Yield;
    }
}

PrimitiveResult ReachPutPrimitive::Start(const TreeContext& context, XPerson* me, IReachOps& host,
                                         Base::ByteSpan operand) {
    const std::optional<ReachTarget> reach = Resolve(context, operand);
    if (!reach) return PrimitiveResult::False;
    if (host.StartReachAnimation(me, reach->Scale)) {
        me->ReachAnimationActive = true;
        context.Frame->WaitState = PhaseReaching;
        return PrimitiveResult::Stop;
    }
    return Flag(operand) == 0 ? PrimitiveResult::True : PrimitiveResult::False;
}

PrimitiveResult ReachPutPrimitive::Reaching(const TreeContext& context, XPerson* me, IReachOps& host,
                                            Base::ByteSpan operand) {
    bool reached = false;
    int code = 0;
    while (host.NextAvatarEvent(me, code)) {
        if (code == 0) reached = true;
    }
    if (host.ReachAnimationDone(me)) reached = true;
    if (!reached) return PrimitiveResult::Stop;

    const std::optional<ReachTarget> reach = Resolve(context, operand);
    if (!reach) return Flag(operand) == 0 ? PrimitiveResult::True : PrimitiveResult::False;
    StackFrame& frame = *context.Frame;
    if (Flag(operand) == 0) {
        frame.WaitState = PhaseActed;
        return PrimitiveResult::Stop;
    }

    const std::int16_t mode = Mode(operand);
    if (mode == ModeGrab) {
        if (reach->Target == nullptr || !host.CanGrab(reach->Target, me->Position, me, 0)) {
            frame.WaitState = PhaseRefused;
            return PrimitiveResult::Stop;
        }
        host.Grab(reach->Target, me->Position, me, 0);
        RunNamedTree(context, reach->Target, "CT - Grab");
    } else if (mode == ModePut) {
        if (reach->Target == nullptr || reach->Held == nullptr ||
            !host.CanPlace(reach->Target, reach->Held->Position, reach->Held, reach->Value)) {
            frame.WaitState = PhaseRefused;
            return PrimitiveResult::Stop;
        }
        host.Place(reach->Target, reach->Held->Position, reach->Held, reach->Value);
        RunNamedTree(context, reach->Target, "CT - Put");
    } else {
        return PrimitiveResult::Stop;
    }
    frame.WaitState = PhaseActed;
    return PrimitiveResult::Stop;
}

PrimitiveResult ReachPutPrimitive::Finish(XPerson* me, IReachOps& host, bool answer) {
    if (!host.ReachAnimationDone(me)) return PrimitiveResult::Stop;
    host.FinishReach(me);
    me->ReachAnimationActive = false;
    return answer ? PrimitiveResult::True : PrimitiveResult::False;
}

std::optional<ReachPutPrimitive::ReachTarget> ReachPutPrimitive::Resolve(const TreeContext& context,
                                                                         Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    const std::unique_ptr<IReachOps> host = Surface(context);
    switch (Mode(operand)) {
        case ModeNeither:
            return ReachTarget{nullptr, nullptr, 0, NeitherScale};
        case ModeGrab: {
            XObject* stackObject = world.ObjectByStackObject(me, frame.StackObject);
            if (stackObject == nullptr) return std::nullopt;
            const HolderValue held = host->GrabHolder(stackObject);
            if (held.Holder == nullptr) return ReachTarget{stackObject, nullptr, held.Value, 0.0f};
            if (held.Value < 0 || held.Value >= host->SlotCount(held.Holder)) return std::nullopt;
            return ReachTarget{stackObject, held.Holder, held.Value,
                               host->SlotPosition(held.Holder, held.Value) * PositionScale};
        }
        case ModePut: {
            XObject* stackObject = world.ObjectByStackObject(me, frame.StackObject);
            if (stackObject == nullptr) return std::nullopt;
            XObject* slot = me->Slots.size() > 1 ? world.ObjectByStackObject(me, me->Slots[1]) : nullptr;
            const auto index = static_cast<std::int16_t>(operand[4] | operand[5] << 8);
            if (index < 0 || index >= static_cast<int>(frame.Parameters.size()))
                throw SimulationException(SimulationError::StackNumberOutOfRange);
            const std::int16_t value = frame.Parameters[static_cast<std::size_t>(index)];
            if (value < 0 || value >= host->SlotCount(stackObject)) return std::nullopt;
            return ReachTarget{slot, stackObject, value, host->SlotPosition(stackObject, value) * PositionScale};
        }
        default:
            return std::nullopt;
    }
}

void ReachPutPrimitive::RunNamedTree(const TreeContext& context, XObject* target, const std::string& name) {
    TreeStack* stack = context.Stack;
    if (stack == nullptr) return;
    const std::shared_ptr<const ITreeTable> table =
        target->TypeRecord != nullptr ? target->TypeRecord->BehaviorScope : nullptr;
    const auto* scope = dynamic_cast<const Content::BehaviorScope*>(table.get());
    if (scope == nullptr) return;
    const std::int16_t treeId = scope->FindNamedTree(name);
    if (treeId == 0) return;

    struct Restore {
        SimulationWorld& World;
        bool Saved;
        ~Restore() { World.SelfRemovalEndsRun = Saved; }
    };
    const Restore restore{*context.World, context.World->SelfRemovalEndsRun};
    context.World->SelfRemovalEndsRun = false;
    stack->RunToReturn(table, {}, true, treeId, target->StackObjectKey());
}

std::unique_ptr<IReachOps> ReachPutPrimitive::Surface(const TreeContext& context) {
    if (ISimulationHost* host = context.World->Host) return std::make_unique<HostReachOps>(*host);
    return std::make_unique<ReachOps>(*context.World, context.Stack);
}

std::int16_t ReachPutPrimitive::Mode(Base::ByteSpan operand) {
    return static_cast<std::int16_t>(operand[0] | operand[1] << 8);
}

std::int16_t ReachPutPrimitive::Flag(Base::ByteSpan operand) {
    return static_cast<std::int16_t>(operand[2] | operand[3] << 8);
}

XPerson* ReachPutPrimitive::Person(const TreeContext& context) {
    if (auto* person = dynamic_cast<XPerson*>(context.Me)) return person;
    throw Base::InvalidOperationException("Object " + std::to_string(context.Me->Id) +
                                          " is not a person; FUN_0045cd1f runs for persons only.");
}

}  // namespace SimsEngine::Simulation
