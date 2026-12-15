#include "SimsEngine/Simulation/AnimateSimPrimitive.hpp"

#include <string>
#include <string_view>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Simulation/IdleForInputPrimitive.hpp"
#include "SimsEngine/Simulation/PersonAgeCategory.hpp"
#include "SimsEngine/Simulation/RouteExecutor.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult AnimateSimPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    XPerson* person = Person(context);
    if (person->AnimatorControlState < 0 || person->AnimatorControlState > 3) return PrimitiveResult::Stop;
    if (operand.size() < 8)
        throw Base::ArgumentException("Animate Sim requires its eight-byte operand. (Parameter 'operand')");
    std::int16_t id = Base::BinaryPrimitives::ReadInt16LittleEndian(operand);
    const std::uint8_t localEventIndex = operand[2];
    const std::uint8_t source = operand[4];
    const std::uint8_t flags = operand[5];
    const auto expectedEvents = static_cast<std::int8_t>(operand[6]);
    int mode = (flags & 1) | ((flags >> 3) & 2);

    const bool idFromParameter = (flags & AnimationIdFromParameter) != 0;
    if (idFromParameter) {
        if (id < 0 || id >= static_cast<int>(context.Frame->Parameters.size()))
            throw SimulationException(SimulationError::StackNumberOutOfRange);
        id = context.Frame->Parameters[static_cast<std::size_t>(id)];
    }
    const bool clearCarryWhenPrimaryStarts = mode == 3;
    if (mode == 3) mode = 0;
    if (mode == 2 && id == 0) {
        person->CarryAnimationPlayback = nullptr;
        person->CarryPracticeMode = 0;
        person->CarryPracticeCachedState = -1;
        return PrimitiveResult::True;
    }
    if (mode == 1 && id == 0) {
        person->BackgroundAnimationPlayback = nullptr;
        return PrimitiveResult::True;
    }
    const auto sittingControlState = [person] {
        switch ((*person)[PersonData::Sitting]) {
            case 0: return 3;
            case 1: return 1;
            case 2: return 2;
            default: return person->AnimatorControlState;
        }
    };
    if (id == 0) {
        context.World->StopCurrentAnimation(person);
        person->PrimaryAnimationWaiting = false;
        person->PrimaryAnimationEventsRun = 0;
        person->PrimaryAnimationBackwards = false;
        (*person)[PersonData::UnusedAndDoNotUse] = 0;
        person->ReachAnimationActive = false;
        person->AnimatorControlState = sittingControlState();
        return PrimitiveResult::True;
    }

    const bool backwards = (flags & PlayBackwardsFlag) != 0;
    std::optional<int> targetGuid;
    std::optional<std::uint16_t> tableId;
    if (mode == 2) {
        const auto carryClip =
            ResolveClip(context, person, source, id, idFromParameter, flags, targetGuid, tableId);
        if (carryClip == nullptr) {
            RecordMissingAnimation(context, person, source, id, static_cast<std::uint8_t>(mode), targetGuid, tableId);
            RunMissingAnimationTree(context, person);
            if (person->CarryAnimationPlayback != nullptr) {
                person->CarryPracticeMode = 6;
                person->CarryPracticeCachedState = -1;
            }
            return PrimitiveResult::True;
        }
        person->CarryAnimationPlayback = std::make_shared<AvatarAnimationPlayback>(carryClip, backwards, true,
                                                                                  person->AnimatorMilliseconds);
        person->CarryPracticeMode = 6;
        person->CarryPracticeCachedState = -1;
        return PrimitiveResult::True;
    }

    if (mode == 1) {
        const auto backgroundClip =
            ResolveClip(context, person, source, id, idFromParameter, flags, targetGuid, tableId);
        if (backgroundClip == nullptr) {
            RecordMissingAnimation(context, person, source, id, static_cast<std::uint8_t>(mode), targetGuid, tableId);
            RunMissingAnimationTree(context, person);
            return PrimitiveResult::True;
        }
        person->BackgroundAnimationPlayback = std::make_shared<AvatarAnimationPlayback>(backgroundClip, backwards, true,
                                                                                       person->AnimatorMilliseconds);
        return PrimitiveResult::True;
    }
    std::shared_ptr<AvatarAnimationPlayback> playback = person->AnimationPlayback;
    // Gate on PrimaryAnimationWaiting rather than playback == null so externally cleared primary
    // animations do not restart mid-wait, while non-waiting playback is replaced.
    if (!person->PrimaryAnimationWaiting) {
        auto primaryClip = ResolveClip(context, person, source, id, idFromParameter, flags, targetGuid, tableId);
        if (primaryClip == nullptr) {
            RecordMissingAnimation(context, person, source, id, static_cast<std::uint8_t>(mode), targetGuid, tableId);
            RunMissingAnimationTree(context, person);
            primaryClip = RouteExecutor::ResolveWalkAnimation(*context.World, person, 0x25);
            if (primaryClip == nullptr) {
                context.World->StopCurrentAnimation(person);
                person->PendingAnimationEvents.clear();
                person->AnimatorCurrentSkill = -1;
                person->AnimatorControlState = 0;
                person->AnimatorPracticeScaleEnabled = (flags & 0x40) != 0;
                if (clearCarryWhenPrimaryStarts) ClearCarryForPrimaryStart(person);
                person->PrimaryAnimationWaiting = true;
                person->PrimaryAnimationEventsRun = 0;
                person->PrimaryAnimationBackwards = backwards;
                playback = nullptr;
            } else {
                if (clearCarryWhenPrimaryStarts) ClearCarryForPrimaryStart(person);
                const auto fallbackPlayback = std::make_shared<AvatarAnimationPlayback>(primaryClip, false, false,
                                                                                        person->AnimatorMilliseconds);
                fallbackPlayback->Interruptible = (flags & HurryFlag) != 0;
                context.World->BeginPrimaryAnimation(person, fallbackPlayback);
                person->AnimatorPracticeScaleEnabled = (flags & 0x40) != 0;
                person->AnimatorControlState = 0;
                person->PrimaryAnimationWaiting = true;
                person->PrimaryAnimationEventsRun = 0;
                person->PrimaryAnimationBackwards = backwards;
                return PrimitiveResult::Stop;
            }
        } else {
            if (clearCarryWhenPrimaryStarts) ClearCarryForPrimaryStart(person);
            const auto primaryPlayback = std::make_shared<AvatarAnimationPlayback>(primaryClip, backwards, false,
                                                                                   person->AnimatorMilliseconds);
            primaryPlayback->Interruptible = (flags & HurryFlag) != 0;
            context.World->BeginPrimaryAnimation(person, primaryPlayback);
            person->AnimatorPracticeScaleEnabled = (flags & 0x40) != 0;
            person->AnimatorControlState = 0;
            person->PrimaryAnimationWaiting = true;
            person->PrimaryAnimationEventsRun = 0;
            person->PrimaryAnimationBackwards = primaryPlayback->Backwards;
            return PrimitiveResult::Stop;
        }
    }

    std::int16_t value = 0;
    if (person->TryDequeueAnimationEvent(value)) {
        if (playback != nullptr) {
            if (!playback->TryConsumeExpectedEvent(value, expectedEvents, value, person->PrimaryAnimationBackwards))
                return PrimitiveResult::Stop;
            person->PrimaryAnimationEventsRun = playback->EventsRun;
        } else if (!TryConsumeNullPlaybackExpectedEvent(person, value, expectedEvents, value)) {
            return PrimitiveResult::Stop;
        }
        WriteEventResult(context, flags, localEventIndex, value);
        return PrimitiveResult::False;
    }
    if (playback == nullptr || playback->EndReached ||
        (playback->Interruptible && IdleForInputPrimitive::ShouldInterrupt(*context.World, person))) {
        std::optional<std::int16_t> missingEvent;
        if (playback != nullptr) {
            missingEvent = playback->TakeMissingExpectedEvent(expectedEvents, person->PrimaryAnimationBackwards);
            person->PrimaryAnimationEventsRun = playback->EventsRun;
        } else {
            missingEvent = TakeNullPlaybackMissingExpectedEvent(person, expectedEvents);
        }
        if (missingEvent) {
            WriteEventResult(context, flags, localEventIndex, *missingEvent);
            return PrimitiveResult::False;
        }
        person->PrimaryAnimationWaiting = false;
        person->PrimaryAnimationEventsRun = 0;
        person->PrimaryAnimationBackwards = false;
        person->AnimatorControlState = sittingControlState();
        context.World->UpdateBackgroundPractice(person);
        person->ReachAnimationActive = false;
        (*person)[PersonData::UnusedAndDoNotUse] = 0;
        return PrimitiveResult::True;
    }
    return PrimitiveResult::Stop;
}

void AnimateSimPrimitive::WriteEventResult(const TreeContext& context, std::uint8_t flags,
                                           std::uint8_t localEventIndex, std::int16_t value) {
    if ((flags & StoreEventInLocal) != 0) {
        if (localEventIndex >= context.Frame->Locals.size())
            throw Base::InvalidOperationException("Animate Sim local index " + std::to_string(localEventIndex) +
                                                  " is outside the frame's " +
                                                  std::to_string(context.Frame->Locals.size()) + " locals.");
        context.Frame->Locals[localEventIndex] = value;
    } else {
        if (context.Frame->Parameters.empty())
            throw Base::InvalidOperationException(
                "Animate Sim writes the next XEVT to parameter 0, but the frame has no parameters.");
        context.Frame->Parameters[0] = value;
    }
}

bool AnimateSimPrimitive::TryConsumeNullPlaybackExpectedEvent(XPerson* person, std::int16_t value,
                                                              std::int8_t expectedCount, std::int16_t& expectedValue) {
    expectedValue = value;
    if (value >= 100) return true;
    const int expected = person->PrimaryAnimationBackwards
                             ? expectedCount - person->PrimaryAnimationEventsRun - 1
                             : person->PrimaryAnimationEventsRun;
    if (expected < 0 || expected >= expectedCount || value != expected) return false;
    expectedValue = static_cast<std::int16_t>(expected);
    person->PrimaryAnimationEventsRun++;
    return true;
}

std::optional<std::int16_t> AnimateSimPrimitive::TakeNullPlaybackMissingExpectedEvent(XPerson* person,
                                                                                      std::int8_t expectedCount) {
    if (person->PrimaryAnimationEventsRun >= expectedCount) return std::nullopt;
    const int expected = person->PrimaryAnimationBackwards
                             ? expectedCount - person->PrimaryAnimationEventsRun - 1
                             : person->PrimaryAnimationEventsRun;
    person->PrimaryAnimationEventsRun++;
    return static_cast<std::int16_t>(expected);
}

void AnimateSimPrimitive::ClearCarryForPrimaryStart(XPerson* person) {
    person->CarryAnimationPlayback = nullptr;
    person->CarryPracticeCachedState = -1;
    person->ReachAnimationActive = true;
}

void AnimateSimPrimitive::RecordMissingAnimation(const TreeContext& context, XPerson* person, std::uint8_t source,
                                                 std::int16_t id, std::uint8_t mode, std::optional<int> targetGuid,
                                                 std::optional<std::uint16_t> tableId) {
    if (!context.World->CaptureExecutionTrace) return;
    context.World->MissingAnimationTrace.push_back(SimulationMissingAnimationTrace{
        person->Id, context.Frame->TreeId, context.Frame->Instruction, source, id, mode, targetGuid, tableId});
}

std::shared_ptr<const AvatarAnimationClip> AnimateSimPrimitive::ResolveClip(
    const TreeContext& context, XPerson* person, std::uint8_t source, std::int16_t id, bool idFromParameter,
    std::uint8_t flags, std::optional<int>& targetGuid, std::optional<std::uint16_t>& resolvedTableId) {
    targetGuid = std::nullopt;
    resolvedTableId = std::nullopt;
    const bool isPet = person->AnimatorBodyStringMode >= 2 || ((*person)[PersonData::Gender] & 6) != 0;
    const bool child = !isPet && PersonAgeCategory::IsChild((*person)[PersonData::PersonAge]);
    if (source == 0) {
        XObject* selector = nullptr;
        if (idFromParameter)
            selector = context.StackObject();
        else if (!person->InteractingObjects.empty() && person->InteractingObjects.back() != nullptr)
            selector = person->InteractingObjects.back();
        else
            selector = person;
        if (selector == nullptr) throw SimulationException(SimulationError::CouldNotFindObjectReference);
        if (selector->TypeRecord == nullptr) return nullptr;
        const int objectGuid = selector->TypeRecord->Key;
        targetGuid = objectGuid;
        if (id < 0) return nullptr;

        bool targetChild = child;
        const bool actionOwnerMatches =
            (person->CurrentActionRecord != nullptr ? person->CurrentActionRecord->Owner : nullptr) == selector;
        if ((flags & 0x11) == 0 && actionOwnerMatches) {
            if (auto* secondary = dynamic_cast<XPerson*>(person->GenericSimsCall02ObjectA54))
                targetChild = secondary->AnimatorBodyStringMode < 2 && ((*secondary)[PersonData::Gender] & 6) == 0 &&
                              PersonAgeCategory::IsChild((*secondary)[PersonData::PersonAge]);
        }
        const std::uint16_t tableId = child ? (targetChild ? 130 : 132) : (targetChild ? 131 : 129);
        resolvedTableId = tableId;
        const auto* objectClip =
            context.World->ObjectAvatarAnimationTable.Find(ObjectAnimationKey{objectGuid, tableId, id});
        if (objectClip == nullptr) {
            auto* petSelector = dynamic_cast<XPerson*>(selector);
            if (petSelector != nullptr && (petSelector->AnimatorBodyStringMode >= 2 ||
                                           ((*petSelector)[PersonData::Gender] & 6) != 0)) {
                const int templateGuid = petSelector->AnimatorBodyStringMode == 2 ||
                                                 petSelector->AnimatorBodyStringMode == 3 ||
                                                 ((*petSelector)[PersonData::Gender] & 2) != 0
                                             ? static_cast<int>(0x4A70DF92u)
                                             : static_cast<int>(0x7BEA0977u);
                objectClip = context.World->ObjectAvatarAnimationTable.Find(
                    ObjectAnimationKey{templateGuid, tableId, id});
                if (objectClip != nullptr) return SanitizePetClip(*context.World, person, isPet, *objectClip);
            }
            return nullptr;
        }
        return SanitizePetClip(*context.World, person, isPet, *objectClip);
    }
    if (id < 0) return nullptr;
    const auto* globalClip = context.World->AvatarAnimationTable.Find(AvatarAnimationKey{source, child, id});
    return globalClip != nullptr ? SanitizePetClip(*context.World, person, isPet, *globalClip) : nullptr;
}

std::shared_ptr<const AvatarAnimationClip> AnimateSimPrimitive::SanitizePetClip(
    SimulationWorld& world, XPerson* person, bool isPet, const std::shared_ptr<const AvatarAnimationClip>& clip) {
    if (!isPet || clip == nullptr) return clip;
    const std::string_view prefix = std::string_view(clip->Name).substr(0, 4);
    if (Base::EqualsOrdinalIgnoreCase(prefix, "a2o-") || Base::EqualsOrdinalIgnoreCase(prefix, "c2o-"))
        return RouteExecutor::ResolveWalkAnimation(world, person, 3);
    return clip;
}

void AnimateSimPrimitive::RunMissingAnimationTree(const TreeContext& context, XPerson* person) {
    TreeStack* stack = context.Stack;
    if (stack == nullptr) return;
    const std::shared_ptr<const ITreeTable> table =
        person->TypeRecord != nullptr ? person->TypeRecord->BehaviorScope : nullptr;
    const auto* scope = dynamic_cast<const Content::BehaviorScope*>(table.get());
    if (scope == nullptr) return;
    const std::int16_t treeId = scope->FindNamedTree("missing_animation_tree");
    if (treeId == 0) return;

    struct Restore {
        SimulationWorld& World;
        bool Saved;
        ~Restore() { World.SelfRemovalEndsRun = Saved; }
    };
    const Restore restore{*context.World, context.World->SelfRemovalEndsRun};
    context.World->SelfRemovalEndsRun = false;
    stack->RunToReturn(table, {}, true, treeId, person->Id);
}

XPerson* AnimateSimPrimitive::Person(const TreeContext& context) {
    if (auto* person = dynamic_cast<XPerson*>(context.Me)) return person;
    throw Base::InvalidOperationException("Object " + std::to_string(context.Me->Id) +
                                          " is not a person; FUN_0045cd1f dispatches Animate Sim only for persons.");
}

}  // namespace SimsEngine::Simulation
