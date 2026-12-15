#include "SimsEngine/Simulation/TreeRunner.hpp"

#include <algorithm>
#include <limits>

#include "SimsEngine/Simulation/InteractionLifecycle.hpp"
#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/PersonInteractionStack.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/Simulation/AlterBudgetPrimitive.hpp"
#include "SimsEngine/Simulation/AnimateSimPrimitive.hpp"
#include "SimsEngine/Simulation/BreakpointPrimitive.hpp"
#include "SimsEngine/Simulation/BurnPrimitive.hpp"
#include "SimsEngine/Simulation/ChangeActionStringPrimitive.hpp"
#include "SimsEngine/Simulation/ChangeSuitAccessoryPrimitive.hpp"
#include "SimsEngine/Simulation/CreateObjectInstancePrimitive.hpp"
#include "SimsEngine/Simulation/DialogPrimitive.hpp"
#include "SimsEngine/Simulation/DropOntoPrimitive.hpp"
#include "SimsEngine/Simulation/DropPrimitive.hpp"
#include "SimsEngine/Simulation/ExpressionPrimitive.hpp"
#include "SimsEngine/Simulation/Find5WorstMotivesPrimitive.hpp"
#include "SimsEngine/Simulation/FindBestInteractionPrimitive.hpp"
#include "SimsEngine/Simulation/FindBestObjectForFunctionPrimitive.hpp"
#include "SimsEngine/Simulation/FindLocationForPrimitive.hpp"
#include "SimsEngine/Simulation/GenericSimsCallPrimitive.hpp"
#include "SimsEngine/Simulation/GetDirectionToPrimitive.hpp"
#include "SimsEngine/Simulation/GetDistanceToPrimitive.hpp"
#include "SimsEngine/Simulation/GosubFoundActionPrimitive.hpp"
#include "SimsEngine/Simulation/GoToRelativePositionPrimitive.hpp"
#include "SimsEngine/Simulation/GoToRoutingSlotPrimitive.hpp"
#include "SimsEngine/Simulation/GrabPrimitive.hpp"
#include "SimsEngine/Simulation/IdleForInputPrimitive.hpp"
#include "SimsEngine/Simulation/LookTowardsPrimitive.hpp"
#include "SimsEngine/Simulation/MakeNewCharacterPrimitive.hpp"
#include "SimsEngine/Simulation/ManageInventoryPrimitive.hpp"
#include "SimsEngine/Simulation/NotifyStackObjectOutOfRoomPrimitive.hpp"
#include "SimsEngine/Simulation/OldRelationshipPrimitive.hpp"
#include "SimsEngine/Simulation/PlaySoundEventPrimitive.hpp"
#include "SimsEngine/Simulation/PushInteractionPrimitive.hpp"
#include "SimsEngine/Simulation/RandomNumberPrimitive.hpp"
#include "SimsEngine/Simulation/ReachPutPrimitive.hpp"
#include "SimsEngine/Simulation/RefreshPrimitive.hpp"
#include "SimsEngine/Simulation/RelationshipPrimitive.hpp"
#include "SimsEngine/Simulation/RemoveObjectInstancePrimitive.hpp"
#include "SimsEngine/Simulation/RunFunctionalTreePrimitive.hpp"
#include "SimsEngine/Simulation/RunTreeByNamePrimitive.hpp"
#include "SimsEngine/Simulation/SetBalloonHeadlinePrimitive.hpp"
#include "SimsEngine/Simulation/SetMotiveChangePrimitive.hpp"
#include "SimsEngine/Simulation/SetToNextPrimitive.hpp"
#include "SimsEngine/Simulation/ShowStringPrimitive.hpp"
#include "SimsEngine/Simulation/SleepPrimitive.hpp"
#include "SimsEngine/Simulation/SnapshotPrimitive.hpp"
#include "SimsEngine/Simulation/SpecialEffectPrimitive.hpp"
#include "SimsEngine/Simulation/StopAllSoundsPrimitive.hpp"
#include "SimsEngine/Simulation/TestObjectTypePrimitive.hpp"
#include "SimsEngine/Simulation/TestSimInteractingWithPrimitive.hpp"
#include "SimsEngine/Simulation/TutorialPrimitive.hpp"
#include "SimsEngine/Simulation/UiEffectPrimitive.hpp"

namespace SimsEngine::Simulation {

const Base::HashSet<std::uint16_t> TreeRunner::PersonPrimitives = [] {
    Base::HashSet<std::uint16_t> set;
    for (const std::uint16_t opcode : {3, 6, 0x11, 0x16, 0x1b, 0x1d, 0x1e, 0x25, 0x2c, 0x2d, 0x2f}) set.Add(opcode);
    return set;
}();

const std::array<std::pair<bool, bool>, 4> TreeRunner::RunToReturnStates = {
    {{false, false}, {true, false}, {false, true}, {true, true}}};

std::shared_ptr<const Formats::Bhav> TreeRunner::RootTable::Find(std::int16_t treeId) const {
    if (treeId == id_) return tree_;
    return rest_ ? rest_->Find(treeId) : nullptr;
}

std::shared_ptr<const std::vector<std::int16_t>> TreeRunner::RootTable::Constants(std::uint16_t id, bool) const {
    return rest_ ? rest_->Constants(id) : nullptr;
}

std::shared_ptr<TreeStack> TreeRunner::CreateTransientStack(SimulationWorld& world, XObject* owner) {
    auto runner = std::make_shared<Runner>(world, owner);
    runner->DefaultParameters = &owner->Temporaries;
    runner->StepLimit = world.TreeStepLimit();
    return runner;
}

bool TreeRunner::Run(const TreeContext& context, const std::shared_ptr<const Formats::Bhav>& tree, int start,
                     const std::shared_ptr<const ITreeTable>& table, std::int16_t id) {
    const std::array<std::int16_t, 1> parameters{static_cast<std::int16_t>(start)};
    return RunWithParameters(*context.World, context.Me, std::make_shared<RootTable>(tree, id, table), id,
                             context.Frame->StackObject, parameters);
}

bool TreeRunner::RunWithParameters(SimulationWorld& world, XObject* me, const std::shared_ptr<const ITreeTable>& table,
                                   std::int16_t id, std::int16_t stackObject,
                                   std::span<const std::int16_t> parameters) {
    // The C# finally block.
    struct Restore {
        SimulationWorld& World;
        bool SelfRemovalEndsRun;
        bool ActionStringRecordWriteEnabled;
        ~Restore() {
            World.SelfRemovalEndsRun = SelfRemovalEndsRun;
            World.ActionStringRecordWriteEnabled = ActionStringRecordWriteEnabled;
        }
    } restore{world, world.SelfRemovalEndsRun, world.ActionStringRecordWriteEnabled};
    world.SelfRemovalEndsRun = false;
    world.ActionStringRecordWriteEnabled = false;
    Runner runner(world, me);
    runner.DefaultParameters = &me->Temporaries;
    runner.StepLimit = world.TreeStepLimit();
    return runner.RunToReturn(table, parameters, false, id, stackObject);
}

std::shared_ptr<TreeStack> TreeRunner::StartObjectTree(SimulationWorld& world, XObject* owner,
                                                       const std::shared_ptr<const ITreeTable>& table,
                                                       std::int16_t id, std::int16_t stackObject,
                                                       std::int16_t codeOwner,
                                                       std::span<const std::int16_t> parameters) {
    if (!table) throw Base::ArgumentNullException("table");
    auto runner = std::make_shared<Runner>(world, owner);
    runner->DefaultParameters = &owner->Temporaries;
    runner->StepLimit = world.TreeStepLimit();
    auto marker = std::make_shared<StackFrame>(0, std::vector<std::int16_t>{}, std::vector<std::int16_t>{});
    marker->TreeId = -1;
    marker->SetWaiting(true);
    runner->RestoreFrame(std::move(marker));
    if (!runner->Push(table, parameters, false, id, codeOwner)) return nullptr;
    runner->Top()->StackObject = stackObject;
    return runner;
}

void TreeRunner::SaveFrames(XObject* owner, const TreeStack& stack) {
    auto& saved = owner->SavedStack;
    std::size_t count = 0;
    int size = 0;
    for (const auto& frame : stack.Frames) {
        auto tree = frame->TreeId == -1 ? std::uint16_t{0xFFFF} : static_cast<std::uint16_t>(frame->TreeId);
        if (frame->TreeBreakpoint) tree |= 0x8000;
        if (frame->Instruction < std::numeric_limits<std::int16_t>::min() ||
            frame->Instruction > std::numeric_limits<std::int16_t>::max())
            throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
        const auto node = static_cast<std::int16_t>(frame->Instruction);
        const bool matches = count < saved.size() && saved[count].StackObject == frame->StackObject &&
                             saved[count].Tree == tree && saved[count].Node == node &&
                             saved[count].Value0x08 == frame->WaitState &&
                             saved[count].CodeOwner == frame->CodeOwner &&
                             saved[count].Parameters == frame->Parameters && saved[count].Locals == frame->Locals;
        if (!matches) {
            Formats::ObjectStackFrame record{frame->StackObject, tree,           node,           frame->Parameters,
                                             frame->Locals,      frame->WaitState, frame->CodeOwner};
            if (count < saved.size())
                saved[count] = std::move(record);
            else
                saved.push_back(std::move(record));
        }
        count++;
        size += ((static_cast<int>(frame->Parameters.size()) + 3 + static_cast<int>(frame->Locals.size())) & ~3) * 2 +
                0x10;
    }
    if (saved.size() > count) saved.erase(saved.begin() + static_cast<std::ptrdiff_t>(count), saved.end());
    owner->SavedStackSize = size;
}

bool TreeRunner::RunRestoredObjectStack(SimulationWorld& world, XObject* owner) {
    const auto* found = world.SavedExecutionStacks.Find(owner->Id);
    if (!found)
        throw Base::InvalidOperationException("Object " + std::to_string(owner->Id) +
                                              " has no restored execution stack.");
    // The run can remove the entry from the map.
    const auto stack = *found;

    stack->StepLimit = std::max(stack->StepLimit, world.TreeStepLimit());
    stack->DefaultParameters = &owner->Temporaries;
    const bool stageDialogSounds = !world.Host && world.PlaySoundEvent && world.HasVisibleBlockingDialog();
    if (stageDialogSounds) {
        world.DeferringDialogSoundOwner = owner;
        world.BlockedOnVisibleDialogThisSlice = false;
        world.TransientSliceSounds.clear();
    }
    const auto finishStaging = [&] {
        if (!stageDialogSounds) return;
        world.DeferringDialogSoundOwner = nullptr;
        if (!world.TransientSliceSounds.empty()) {
            if (world.BlockedOnVisibleDialogThisSlice) {
                world.DeferredDialogSounds.TryAdd(owner->Id, {});
                auto& list = *world.DeferredDialogSounds.Find(owner->Id);
                list.insert(list.end(), world.TransientSliceSounds.begin(), world.TransientSliceSounds.end());
            } else if (const auto play = world.PlaySoundEvent) {
                for (const auto& cue : world.TransientSliceSounds) play(cue.Name, cue.OwnerId, cue.Pan, cue.Zoom);
            }
            world.TransientSliceSounds.clear();
        }
        world.BlockedOnVisibleDialogThisSlice = false;
    };
    bool stopped = false;
    try {
        stopped = stack->Run();
    } catch (...) {
        finishStaging();
        throw;
    }
    finishStaging();
    SaveFrames(owner, *stack);
    if (stack->Frames.empty()) world.SavedExecutionStacks.Remove(owner->Id);
    return stopped;
}

std::shared_ptr<TreeStack> TreeRunner::RestoreSavedStack(
    SimulationWorld& world, XObject* owner,
    const std::function<std::shared_ptr<const ITreeTable>(std::int16_t)>& resolveCodeOwner) {
    auto runner = std::make_shared<Runner>(world, owner);
    for (const auto& saved : owner->SavedStack) {
        const bool noTree = saved.Tree == 0xFFFF;
        const auto treeId = noTree ? std::int16_t{-1} : static_cast<std::int16_t>(saved.Tree & 0x7fff);
        const bool breakpoint = !noTree && (saved.Tree & 0x8000) != 0;
        auto table = noTree ? nullptr : resolveCodeOwner(saved.CodeOwner);
        auto tree = table ? table->Find(treeId) : nullptr;
        auto frame = std::make_shared<StackFrame>(saved.StackObject, saved.Parameters, saved.Locals);
        frame->Tree = std::move(tree);
        frame->TreeId = treeId;
        frame->TreeBreakpoint = breakpoint;
        frame->Instruction = saved.Node;
        frame->WaitState = noTree && saved.Value0x08 == 0 ? 1 : saved.Value0x08;
        frame->CodeOwner = saved.CodeOwner;
        frame->Table = std::move(table);
        runner->RestoreFrame(std::move(frame));
    }
    return runner;
}

int TreeRunner::Runner::EffectiveDepth() const {
    const auto own = static_cast<int>(Frames.size());
    const auto* active = world_->SavedExecutionStacks.Find(me_->Id);
    return active && active->get() != this ? static_cast<int>((*active)->Frames.size()) + own : own;
}

TreeStack::RunToReturnState TreeRunner::Runner::BeginRunToReturn() {
    const auto saved = RunToReturnStates[(world_->SelfRemovalEndsRun ? 1 : 0) |
                                         (world_->ActionStringRecordWriteEnabled ? 2 : 0)];
    world_->SelfRemovalEndsRun = false;
    world_->ActionStringRecordWriteEnabled = false;
    return saved;
}

void TreeRunner::Runner::EndRunToReturn(RunToReturnState state) {
    if (!state) return;
    world_->SelfRemovalEndsRun = state->first;
    world_->ActionStringRecordWriteEnabled = state->second;
}

void TreeRunner::Runner::Called(StackFrame& caller, std::int16_t treeId, const std::vector<std::int16_t>* parameters) {
    if (!world_->CaptureExecutionTrace) return;
    std::optional<std::vector<std::int16_t>> copy;
    if (parameters) copy = *parameters;
    world_->TreeCallTrace.push_back({me_->Id, caller.TreeId, caller.Instruction, treeId, std::move(copy)});
}

bool TreeRunner::Runner::TryInterceptSubroutine(StackFrame& caller, std::int16_t treeId,
                                                const std::vector<std::int16_t>* parameters, bool& result) {
    const auto opcode = static_cast<std::uint16_t>(treeId);
    world_->NotePlacementMutation();
    if (opcode >= 256 && opcode < 4096 && world_->GlobalSubroutineInterceptor) {
        std::optional<std::vector<std::int16_t>> copy;
        if (parameters) copy = *parameters;
        const auto overridden = world_->GlobalSubroutineInterceptor(opcode, me_, caller.StackObject,
                                                                    copy ? &*copy : nullptr);
        if (overridden) {
            result = *overridden;
            return true;
        }
    }
    result = false;
    return false;
}

namespace {

std::string HexString(const std::array<std::uint8_t, 8>& bytes) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(bytes.size() * 2);
    for (const auto value : bytes) {
        text += digits[value >> 4];
        text += digits[value & 0xf];
    }
    return text;
}

}  // namespace

PrimitiveResult TreeRunner::Runner::RunPrimitive(StackFrame& frame, const Formats::BhavInstruction& instruction) {
    if (world_->CaptureExecutionTrace) {
        world_->ExecutionTrace.push_back(
            {me_->Id, frame.TreeId, frame.Instruction, instruction.Opcode, HexString(instruction.Operand),
             frame.StackObject,
             dynamic_cast<XPerson*>(me_) ? me_->Temporaries : std::vector<std::int16_t>{}, frame.Parameters,
             frame.Locals});
    }
    PrimitiveResult result;
    world_->NotePlacementMutation();
    try {
        result = Dispatch(TreeContext{world_, me_, &frame, this}, instruction);
    } catch (...) {
        world_->FaultExecutionLocation = world_->CurrentExecutionLocation();
        throw;
    }
    if (world_->CaptureExecutionTrace) {
        world_->PrimitiveResultTrace.push_back(
            {me_->Id, frame.TreeId, frame.Instruction, instruction.Opcode, result, frame.Parameters, frame.CodeOwner});
    }
    return result;
}

void TreeRunner::Runner::Popped(StackFrame& frame) {
    auto* person = dynamic_cast<XPerson*>(me_);
    if (!person) return;
    std::erase_if(person->NativeRouteParents,
                  [&frame](const RouteState& route) { return route.OwnerFrame.get() == &frame; });
    if (person->NativeRoute && person->NativeRoute->OwnerFrame.get() == &frame) {
        if (!person->NativeRouteParents.empty()) {
            person->NativeRoute = std::move(person->NativeRouteParents.back());
            person->NativeRouteParents.pop_back();
        } else {
            person->NativeRoute.reset();
        }
    }
    const int currentDepth = EffectiveDepth();
    PersonInteractionStack::Release(person, currentDepth);
    if (person->PendingActionRequests.empty()) return;
    const auto request = person->PendingActionRequests.back();
    if (currentDepth != request.Priority - 1 && currentDepth >= request.Priority) return;

    person->PendingActionRequests.pop_back();
    if (currentDepth == request.Priority - 1) {
        for (const auto& surviving : person->PendingActionRequests)
            if (surviving.Flag) person->SetCurrentActionSecondaryReference(surviving.Target);
    }
    if (person->PendingActionRequests.empty())
        world_->ApplyStartedInteractionAction(person, ActionQueueSlot::EmptyRecord());
}

PrimitiveResult TreeRunner::Dispatch(const TreeContext& context, const Formats::BhavInstruction& instruction) {
    const Base::ByteSpan operand(instruction.Operand);
    context.World->SetExecutionLocation(context.Me, context.Frame->TreeId, context.Frame->Instruction,
                                        instruction.Opcode, instruction.Operand, context.Frame->StackObject,
                                        context.StackObject());
    switch (instruction.Opcode) {
        case InteractionLifecycle::AcquireLaneOpcode:
        case InteractionLifecycle::ReleaseLaneOpcode:
        case InteractionLifecycle::SetAttachmentOpcode:
        case InteractionLifecycle::InterruptRequestedOpcode:
            return InteractionLifecycle::Execute(context, instruction);
        case 0: return SleepPrimitive::Execute(context, operand);
        case 1: return GenericSimsCallPrimitive::Execute(context, operand);
        case 2: return ExpressionPrimitive::Execute(context, operand) ? PrimitiveResult::True : PrimitiveResult::False;
        case 4: return GrabPrimitive::Execute(context, operand);
        case 5: return DropPrimitive::Execute(context, operand);
        case 7: return RefreshPrimitive::Execute(context, operand);
        case 8: return RandomNumberPrimitive::Execute(context, operand);
        case 9: return BurnPrimitive::Execute(context, operand);
        case 0xa: return TutorialPrimitive::Execute(context, operand);
        case 0xb: return GetDistanceToPrimitive::Execute(context, operand);
        case 0xc: return GetDirectionToPrimitive::Execute(context, operand);
        case 0xd: return PushInteractionPrimitive::Execute(context, operand);
        case 0xe: return FindBestObjectForFunctionPrimitive::Execute(context, operand);
        case 0xf: return BreakpointPrimitive::Execute(context, operand);
        case 0x10: return FindLocationForPrimitive::Execute(context, operand);
        case 0x12: return RemoveObjectInstancePrimitive::Execute(context, operand);
        case 0x13: return MakeNewCharacterPrimitive::Execute(context, operand);
        case 0x14: return RunFunctionalTreePrimitive::Execute(context, operand);
        case 0x15: return ShowStringPrimitive::Execute(context, operand);
        case 0x17: return PlaySoundEventPrimitive::Execute(context, operand);
        case 0x18: return OldRelationshipPrimitive::Execute(context, operand);
        case 0x19: return AlterBudgetPrimitive::Execute(context, operand);
        case 0x1a: return RelationshipPrimitive::Execute(context, operand);
        case 0x1c: return RunTreeByNamePrimitive::Execute(context, operand);
        case 0x1f: return SetToNextPrimitive::Execute(context, operand);
        case 0x20: return TestObjectTypePrimitive::Execute(context, operand);
        case 0x21: return Find5WorstMotivesPrimitive::Execute(context, operand);
        case 0x22: return UiEffectPrimitive::Execute(context, operand);
        case 0x23: return SpecialEffectPrimitive::Execute(context, operand);
        case 0x24: return DialogPrimitive::Execute(context, operand);
        case 0x29: return SetBalloonHeadlinePrimitive::Execute(context, operand);
        case 0x2a: return CreateObjectInstancePrimitive::Execute(context, operand);
        case 0x2b: return DropOntoPrimitive::Execute(context, operand);
        case 0x2e: return SnapshotPrimitive::Execute(context, operand);
        case 0x30: return StopAllSoundsPrimitive::Execute(context, operand);
        case 0x31: return NotifyStackObjectOutOfRoomPrimitive::Execute(context, operand);
        case 0x32: return ChangeActionStringPrimitive::Execute(context, operand);
        case 0x33: return ManageInventoryPrimitive::Execute(context, operand);
        default: break;
    }
    if (dynamic_cast<XPerson*>(context.Me) && PersonPrimitives.Contains(instruction.Opcode))
        return PersonDispatch(context, instruction);
    throw SimulationException(SimulationError::IllegalPrimitiveCode);
}

PrimitiveResult TreeRunner::PersonDispatch(const TreeContext& context, const Formats::BhavInstruction& instruction) {
    const Base::ByteSpan operand(instruction.Operand);
    switch (instruction.Opcode) {
        case 3: return FindBestInteractionPrimitive::Execute(context, operand);
        case 6: return ChangeSuitAccessoryPrimitive::Execute(context, operand);
        case 0x11: return IdleForInputPrimitive::Execute(context, operand);
        case 0x16: return LookTowardsPrimitive::Execute(context, operand);
        case 0x1b: return GoToRelativePositionPrimitive::Execute(context, operand);
        case 0x1d: return SetMotiveChangePrimitive::Execute(context, operand);
        case 0x1e: return GosubFoundActionPrimitive::Execute(context);
        case 0x25: return TestSimInteractingWithPrimitive::Execute(context, operand);
        case 0x2c: return AnimateSimPrimitive::Execute(context, operand);
        case 0x2d: return GoToRoutingSlotPrimitive::Execute(context, operand);
        default: return ReachPutPrimitive::Execute(context, operand);
    }
}

}  // namespace SimsEngine::Simulation
