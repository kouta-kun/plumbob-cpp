#include "SimsEngine/Simulation/InteractionLifecycle.hpp"

#include <algorithm>
#include <cstdio>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/Behavior.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/Variables.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

namespace {

std::string Hex4(std::uint16_t value) {
    char text[8];
    std::snprintf(text, sizeof text, "%04X", value);
    return text;
}

struct RinkTarget {
    XPerson* Actor = nullptr;
    XObject* Rink = nullptr;
    explicit operator bool() const { return Actor && Rink; }
};

RinkTarget Target(const TreeContext& context) {
    return {dynamic_cast<XPerson*>(context.Me), context.StackObject()};
}

}  // namespace

PrimitiveResult InteractionLifecycle::Execute(const TreeContext& context, const Formats::BhavInstruction& instruction) {
    const auto* scope = dynamic_cast<const Content::BehaviorScope*>(context.Frame->Table.get());
    if (!scope || !HasRinkCapability(*scope->Private))
        throw SimulationException(SimulationError::IllegalPrimitiveCode,
                                  "Native interaction opcode 0x" + Hex4(instruction.Opcode) + " requires NLCF rink.v1.");
    const auto mask = ReadCapabilityMask(*scope->Private);
    std::uint8_t bit;
    switch (instruction.Opcode) {
        case AcquireLaneOpcode: bit = AcquireBit; break;
        case ReleaseLaneOpcode: bit = ReleaseBit; break;
        case SetAttachmentOpcode: bit = AttachmentBit; break;
        case InterruptRequestedOpcode: bit = InterruptBit; break;
        default:
            throw SimulationException(SimulationError::IllegalPrimitiveCode,
                                      "Unsupported native interaction opcode 0x" + Hex4(instruction.Opcode) + ".");
    }
    if ((mask & bit) == 0)
        throw SimulationException(SimulationError::IllegalPrimitiveCode,
                                  "NLCF rink.v1 does not enable operation 0x" + Hex4(instruction.Opcode) + ".");
    const Base::ByteSpan operand(instruction.Operand);
    switch (instruction.Opcode) {
        case AcquireLaneOpcode: return Acquire(context, operand);
        case ReleaseLaneOpcode: return Release(context, operand);
        case SetAttachmentOpcode: return SetAttachment(context, operand);
        default: return InterruptRequested(context, operand);
    }
}

bool InteractionLifecycle::HasRinkCapability(const Formats::IffFile& file) {
    return file.Find(Formats::ResourceType::NativeLifecycleCapability, 0) != nullptr;
}

std::uint8_t InteractionLifecycle::ReadCapabilityMask(const Formats::IffFile& file) {
    const auto* chunk = file.Find(Formats::ResourceType::NativeLifecycleCapability, 0);
    if (!chunk) throw SimulationException(SimulationError::IllegalPrimitiveCode, "Missing NLCF capability resource.");
    const auto owned = chunk->Data();
    const auto data = owned.Span();
    if (data.size() != 8 || data[0] != 'S' || data[1] != '1' || data[2] != 'L' || data[3] != 'C' ||
        data[4] != SupportedVersion || data[6] != 0 || data[7] != 0)
        throw SimulationException(SimulationError::IllegalPrimitiveCode,
                                  "Unsupported or malformed NLCF capability version.");
    if ((data[5] & ~15) != 0)
        throw SimulationException(SimulationError::IllegalPrimitiveCode, "NLCF contains unknown operation bits.");
    return data[5];
}

PrimitiveResult InteractionLifecycle::Acquire(const TreeContext& context, Base::ByteSpan operand) {
    ValidateZeroPadding(operand, 2, "acquire_interaction_lane");
    const int laneCount = operand[0];
    const int local = operand[1];
    if (laneCount < 1 || laneCount > 8 || local >= static_cast<int>(context.Frame->Locals.size()))
        throw BadOperand("acquire_interaction_lane", "lane count must be 1..8 and local must exist");
    const auto found = Target(context);
    if (!found) return PrimitiveResult::False;
    const auto& action = found.Actor->CurrentActionRecord;
    if (found.Actor->ActiveActionCancelRequested) {
        context.World->InteractionLifecycle.FinalizeAction(found.Actor, action ? action->Sequence : 0);
        return PrimitiveResult::False;
    }
    if (!action || !action->Owner || action->Owner != found.Rink) return PrimitiveResult::False;
    int lane = -1;
    const auto result =
        context.World->InteractionLifecycle.Acquire(found.Rink, found.Actor, action->Sequence, laneCount, lane);
    if (result == PrimitiveResult::True) context.Frame->Locals[local] = static_cast<std::int16_t>(lane);
    return result;
}

PrimitiveResult InteractionLifecycle::Release(const TreeContext& context, Base::ByteSpan operand) {
    ValidateZeroPadding(operand, 0, "release_interaction_lane");
    const auto found = Target(context);
    if (!found) return PrimitiveResult::False;
    const auto& action = found.Actor->CurrentActionRecord;
    if (!action || !action->Owner) return PrimitiveResult::False;
    context.World->InteractionLifecycle.Release(found.Rink, found.Actor, action->Sequence);
    return PrimitiveResult::True;
}

PrimitiveResult InteractionLifecycle::SetAttachment(const TreeContext& context, Base::ByteSpan operand) {
    ValidateZeroPadding(operand, 2, "set_interaction_attachment");
    if (operand[0] != 1 || operand[1] > 1)
        throw BadOperand("set_interaction_attachment", "attachment kind 1 and boolean state 0/1 are required");
    const auto found = Target(context);
    if (!found) return PrimitiveResult::False;
    const auto& action = found.Actor->CurrentActionRecord;
    if (!action || !action->Owner ||
        !context.World->InteractionLifecycle.OwnsAction(found.Rink, found.Actor, action->Sequence))
        return PrimitiveResult::False;
    SetAttachment(found.Actor, operand[1] != 0);
    return PrimitiveResult::True;
}

PrimitiveResult InteractionLifecycle::InterruptRequested(const TreeContext& context, Base::ByteSpan operand) {
    ValidateZeroPadding(operand, 0, "interaction_interrupt_requested");
    const auto found = Target(context);
    if (!found) return PrimitiveResult::True;
    const auto& action = found.Actor->CurrentActionRecord;
    if (!action || !action->Owner || action->Owner != found.Rink) return PrimitiveResult::True;
    return context.World->InteractionLifecycle.InterruptRequested(found.Actor, action->Sequence)
               ? PrimitiveResult::True
               : PrimitiveResult::False;
}

void InteractionLifecycle::ValidateZeroPadding(Base::ByteSpan operand, int used, const std::string& operation) {
    if (operand.size() != 8 || std::ranges::any_of(operand.subspan(used), [](auto value) { return value != 0; }))
        throw BadOperand(operation, "operand must be eight bytes with zeroed reserved bytes");
}

SimulationException InteractionLifecycle::BadOperand(const std::string& operation, const std::string& detail) {
    return SimulationException(SimulationError::IllegalPrimitiveCode,
                               "Invalid " + operation + " operand: " + detail + ".");
}

PrimitiveResult InteractionLifecycle::Acquire(XObject* rink, XPerson* actor, int actionSequence, int laneCount,
                                              int& lane) {
    lane = -1;
    std::shared_ptr<RinkState> state;
    if (const auto* found = rinks_.Find(rink->Id)) state = *found;
    if (!state || state->Rink != rink) {
        state = std::make_shared<RinkState>();
        state->Rink = rink;
        state->LaneCount = laneCount;
        rinks_.Set(rink->Id, state);
    }
    if (state->LaneCount != laneCount)
        throw Base::InvalidOperationException("Rink " + std::to_string(rink->Id) +
                                              " lane count changed while its lifecycle state is live.");

    if (const auto* current = state->Leases.Find(actor->Id);
        current && current->Actor == actor && current->ActionSequence == actionSequence) {
        lane = current->Lane;
        return PrimitiveResult::True;
    }

    const auto matches = [&](const std::shared_ptr<Waiter>& item) {
        return item->Actor == actor && item->ActionSequence == actionSequence;
    };
    auto found = std::ranges::find_if(state->Waiters, matches);
    std::shared_ptr<Waiter> waiter;
    if (found != state->Waiters.end()) {
        waiter = *found;
    } else {
        waiter = std::make_shared<Waiter>(Waiter{actor, actionSequence});
        state->Waiters.push_back(waiter);
    }
    if (state->Waiters.front() != waiter || static_cast<int>(state->UsedLanes.Count()) == state->LaneCount) return PrimitiveResult::Stop;

    state->Waiters.pop_front();
    lane = 0;
    while (lane < state->LaneCount && state->UsedLanes.Contains(lane)) lane++;
    state->UsedLanes.Add(lane);
    state->Leases.Set(actor->Id, Lease{actor, actionSequence, lane});
    return PrimitiveResult::True;
}

void InteractionLifecycle::Release(XObject* rink, XPerson* actor, int actionSequence) {
    const auto* found = rinks_.Find(rink->Id);
    if (!found || (*found)->Rink != rink) return;
    const auto state = *found;
    if (const auto* lease = state->Leases.Find(actor->Id);
        lease && lease->Actor == actor && lease->ActionSequence == actionSequence) {
        const int lane = lease->Lane;
        state->Leases.Remove(actor->Id);
        state->UsedLanes.Remove(lane);
        actor->InteractionAttachments.Remove(SkateAttachment);
    }
    RemoveWaiter(*state, actor, actionSequence);
    Prune(state);
}

bool InteractionLifecycle::OwnsAction(XObject* rink, XPerson* actor, int actionSequence) const {
    const auto* state = rinks_.Find(rink->Id);
    if (!state || (*state)->Rink != rink) return false;
    const auto* lease = (*state)->Leases.Find(actor->Id);
    return lease && lease->Actor == actor && lease->ActionSequence == actionSequence;
}

int InteractionLifecycle::LeaseCount(XObject* rink) const {
    const auto* state = rinks_.Find(rink->Id);
    return state && (*state)->Rink == rink ? (*state)->Leases.Count() : 0;
}

int InteractionLifecycle::WaiterCount(XObject* rink) const {
    const auto* state = rinks_.Find(rink->Id);
    return state && (*state)->Rink == rink ? static_cast<int>((*state)->Waiters.size()) : 0;
}

void InteractionLifecycle::SetAttachment(XPerson* actor, bool visible) {
    if (visible)
        actor->InteractionAttachments.Add(SkateAttachment);
    else
        actor->InteractionAttachments.Remove(SkateAttachment);
}

bool InteractionLifecycle::InterruptRequested(XPerson* actor, int actionSequence) const {
    return actor->ActiveActionCancelRequested || ExitRequested(actor, actionSequence);
}

bool InteractionLifecycle::ExitRequested(XPerson* actor, int actionSequence) const {
    return exitRequests_.contains({actor->Id, actionSequence});
}

bool InteractionLifecycle::TryRequestGracefulExit(XPerson* actor, int actionSequence) {
    bool leased = false;
    for (const auto& [id, state] : rinks_) {
        const auto* lease = state->Leases.Find(actor->Id);
        leased = leased || (lease && lease->Actor == actor && lease->ActionSequence == actionSequence);
    }
    if (!leased) return false;
    exitRequests_.insert({actor->Id, actionSequence});
    return true;
}

void InteractionLifecycle::FinalizeAction(XPerson* actor, int actionSequence) {
    std::vector<std::shared_ptr<RinkState>> states;
    for (const auto& [id, state] : rinks_) states.push_back(state);
    for (const auto& state : states) Release(state->Rink, actor, actionSequence);
    exitRequests_.erase({actor->Id, actionSequence});
}

void InteractionLifecycle::CancelWaiter(XObject* rink, XPerson* actor, int actionSequence) {
    const auto* found = rinks_.Find(rink->Id);
    if (!found || (*found)->Rink != rink) return;
    const auto state = *found;
    RemoveWaiter(*state, actor, actionSequence);
    Prune(state);
}

void InteractionLifecycle::FinalizeActor(XPerson* actor) {
    std::vector<std::shared_ptr<RinkState>> states;
    for (const auto& [id, state] : rinks_) states.push_back(state);
    for (const auto& state : states) {
        std::vector<int> leases;
        for (const auto& [id, lease] : state->Leases)
            if (lease.Actor == actor) leases.push_back(lease.ActionSequence);
        for (const int sequence : leases) Release(state->Rink, actor, sequence);
        std::vector<int> waiting;
        for (const auto& waiter : state->Waiters)
            if (waiter->Actor == actor) waiting.push_back(waiter->ActionSequence);
        for (const int sequence : waiting) RemoveWaiter(*state, actor, sequence);
        Prune(state);
    }
    actor->InteractionAttachments.Remove(SkateAttachment);
    std::erase_if(exitRequests_, [actor](const auto& item) { return item.first == actor->Id; });
}

void InteractionLifecycle::FinalizeRink(XObject* rink) {
    const auto* found = rinks_.Find(rink->Id);
    if (!found || (*found)->Rink != rink) return;
    for (const auto& [id, lease] : (*found)->Leases) lease.Actor->InteractionAttachments.Remove(SkateAttachment);
    rinks_.Remove(rink->Id);
}

void InteractionLifecycle::RemoveWaiter(RinkState& state, XPerson* actor, int actionSequence) {
    std::erase_if(state.Waiters, [&](const auto& item) {
        return item->Actor == actor && item->ActionSequence == actionSequence;
    });
}

void InteractionLifecycle::Prune(const std::shared_ptr<RinkState>& state) {
    if (state->Leases.Count() != 0 || !state->Waiters.empty()) return;
    const auto* current = rinks_.Find(state->Rink->Id);
    if (current && *current == state) rinks_.Remove(state->Rink->Id);
}

}  // namespace SimsEngine::Simulation
