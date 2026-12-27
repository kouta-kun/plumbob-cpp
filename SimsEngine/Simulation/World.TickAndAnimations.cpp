#include "Base/FloatClass.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"

#include <algorithm>
#include <charconv>
#include <climits>
#include <cmath>
#include <limits>

#include "Base/Numerics.hpp"
#include "SimsEngine/Character/AvatarDirection.hpp"
#include "SimsEngine/Character/Pose.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/Behavior.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/InteractionMenus.hpp"
#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/RouteExecutor.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

using Character::AvatarDirection;
using Character::Pose;

namespace {

constexpr float Pi = 3.14159274f;  // MathF.PI

// `StandardRootMotionSamples is { Count: > 1 }`
bool HasRootMotion(const std::shared_ptr<const AvatarAnimationClip>& clip) {
    if (!clip) return false;
    const auto samples = clip->StandardRootMotionSamples();
    return samples && samples->size() > 1;
}

float Squared(float value) { return std::pow(value, 2.0f); }

float WrapHeading(float headingError) {
    while (headingError >= 4.0f) headingError -= 8.0f;
    while (headingError < -4.0f) headingError += 8.0f;
    return headingError;
}

std::string ToHexString(std::span<const std::uint8_t> bytes) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string text;
    for (const auto byte : bytes) {
        text += digits[byte >> 4];
        text += digits[byte & 15];
    }
    return text;
}

const char* ScopeName(Content::TreeScope scope) {
    switch (scope) {
        case Content::TreeScope::Primitive: return "Primitive";
        case Content::TreeScope::Global: return "Global";
        case Content::TreeScope::Private: return "Private";
        default: return "SemiGlobal";
    }
}

const Formats::Interaction* FindInteraction(const std::shared_ptr<const Formats::InteractionTable>& table,
                                            int ttaIndex) {
    if (!table) return nullptr;
    for (const auto& entry : table->Interactions())
        if (entry.TtaIndex == ttaIndex) return &entry;
    return nullptr;
}

ThreadFrameError DescribeFrame(SimulationWorld& world, XObject* item, const StackFrame& frame) {
    const auto& tree = frame.Tree;
    const Formats::BhavInstruction* instruction = nullptr;
    if (tree && frame.Instruction >= 0 && frame.Instruction < static_cast<int>(tree->Instructions().size()))
        instruction = &tree->Instructions()[frame.Instruction];
    const auto* behaviorScope = dynamic_cast<const Content::BehaviorScope*>(frame.Table.get());
    std::optional<std::string> treeLabel;
    if (behaviorScope) {
        if (const auto file = behaviorScope->FileFor(frame.TreeId)) {
            if (const auto* chunk = file->Find(Formats::ResourceType::Bhav, static_cast<std::uint16_t>(frame.TreeId)))
                treeLabel = chunk->Label.str();
        }
    }
    auto* stackObject = world.ObjectByStackObject(item, frame.StackObject);
    ThreadFrameError result;
    result.Tree = frame.TreeId;
    result.Instruction = frame.Instruction;
    result.StackObject = frame.StackObject;
    result.Parameters = frame.Parameters;
    result.Locals = frame.Locals;
    result.CodeOwner = frame.CodeOwner;
    result.TreeLabel = treeLabel;
    if (behaviorScope) {
        result.TableObjectKey = behaviorScope->ObjectKey;
        result.ResourceScope = ScopeName(Content::BehaviorScope::ScopeOf(frame.TreeId));
    }
    if (instruction) {
        result.Opcode = instruction->Opcode;
        result.TrueTarget = instruction->TrueTarget;
        result.FalseTarget = instruction->FalseTarget;
        result.Operand = ToHexString(instruction->Operand);
    }
    if (stackObject) {
        result.ResolvedStackObjectId = stackObject->Id;
        if (stackObject->TypeRecord) result.ResolvedStackObjectTypeKey = stackObject->TypeRecord->Key;
    }
    result.ResolvedStackObjectIsPerson = dynamic_cast<XPerson*>(stackObject) != nullptr;
    return result;
}

// int.TryParse with NumberStyles.Integer: white space around an optionally signed number, 0 on failure.
int ParseCue(const std::string& text) {
    const auto isSpace = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    std::size_t start = 0;
    std::size_t end = text.size();
    while (start < end && isSpace(text[start])) start++;
    while (end > start && (isSpace(text[end - 1]) || text[end - 1] == '\0')) end--;
    if (start < end && text[start] == '+') {
        start++;
        if (start < end && text[start] == '-') return 0;
    }
    int value = 0;
    const auto* last = text.data() + end;
    const auto parsed = std::from_chars(text.data() + start, last, value);
    return parsed.ec == std::errc() && parsed.ptr == last ? value : 0;
}

}  // namespace

int SimulationWorld::AdvanceSimulationTick(const SimulationClockControl& control, std::int16_t clockState28,
                                           int clockTickCounter) {
    OffLotTransit.EnsureBaseline(*this);
    const int prevTicks = Clock.Ticks;

    const auto tickClockObject = [this](XObject* item, int tickCounter) -> bool {
        try {
            if (OffLotTransit.ShouldHoldObjectTick(item)) {
                if (auto* heldPerson = dynamic_cast<XPerson*>(item);
                    heldPerson && !OffLotTransit.IsHiddenVehiclePassenger(heldPerson->Id))
                    TickAvatarAnimations(heldPerson);
                return true;
            }
            if (item->TypeRecord && item->TypeRecord->Key == 0x3F79F92C && ActivePersonIndex(0) == -1) return true;
            auto* person = dynamic_cast<XPerson*>(item);
            const bool outfitTransition = person && person->NativeOutfitTransitionActive;
            const bool completed = outfitTransition || !SavedExecutionStacks.ContainsKey(item->Id) ||
                                   TreeRunner::RunRestoredObjectStack(*this, item);
            if (person) UpdateAnimatorBodyScale(person, tickCounter);
            if (completed) FinishObjectSimulation(item);
            if (completed && person) TickAvatarAnimations(person);
            if (completed && person) ApplyPersonPostUpdate(person, tickCounter);
            return completed;
        } catch (const Base::Exception& error) {
            if (!dynamic_cast<const SimulationException*>(&error) && !dynamic_cast<const TreeRunException*>(&error)) {
                FaultTickingObject = item->Id;
                FaultExecutionLocation = CurrentExecutionLocation();
                throw;
            }
            const auto* found = SavedExecutionStacks.Find(item->Id);
            const auto activeStack = found ? *found : nullptr;
            const auto* failing = activeStack ? activeStack->Top() : nullptr;
            const auto failingTree = failing ? failing->Tree : nullptr;
            const std::string operand =
                failingTree && failing->Instruction >= 0 &&
                        failing->Instruction < static_cast<int>(failingTree->Instructions().size())
                    ? ToHexString(failingTree->Instructions()[failing->Instruction].Operand)
                    : std::string();
            std::vector<ThreadFrameError> frames;
            if (activeStack)
                for (const auto& frame : activeStack->Frames) frames.push_back(DescribeFrame(*this, item, *frame));
            const auto text = [failing](auto member) {
                return failing ? std::to_string(failing->*member) : std::string();
            };
            ThreadError threadError;
            threadError.ObjectId = item->Id;
            threadError.Message = std::string(error.what()) + " (tree " + text(&StackFrame::TreeId) +
                                  ", instruction " + text(&StackFrame::Instruction) + ", stack " +
                                  text(&StackFrame::StackObject) + ", operand " + operand + ")";
            auto* erroredPerson = dynamic_cast<XPerson*>(item);
            if (erroredPerson) threadError.ActorTemporaries = erroredPerson->Temporaries;
            threadError.Frames = std::move(frames);
            ThreadErrors.push_back(std::move(threadError));
            NotifyPersonObjectReferenceRecipients(item);
            SavedExecutionStacks.Remove(item->Id);
            if (erroredPerson) {
                ResetPersonForChangedCode(erroredPerson);
            } else if (FunctionTreeId(item, 3) != 0) {
                ResetObjectForChangedCode(item);
            } else if ((item->Flags & DyingObjectFlag) != 0) {
                BeginObjectRemoval(item, 1);
                item->SavedStack.clear();
                item->SavedStackSize = 0;
            } else {
                ResetObjectAfterScriptError(item, activeStack.get());
            }
            if (item->ClockManagerIndex > 0) ClockManager.SetWaitTicksAt(item->ClockManagerIndex, -1);
            return false;
        } catch (...) {
            FaultTickingObject = item->Id;
            FaultExecutionLocation = CurrentExecutionLocation();
            throw;
        }
    };

    const int callbacks = AdvanceSimulationTick(control, clockState28, clockTickCounter, tickClockObject);
    ContinueDirectPositionRoutes();
    if (!control.GlobalTimeHold() && Clock.Ticks != prevTicks) OffLotTransit.StepAfterTick(*this);
    return callbacks;
}

void SimulationWorld::TickAvatarAnimations(XPerson* person) {
    person->AnimatorMilliseconds = person->AnimatorMilliseconds + 42;
    if (person->LastAnimationPlayback &&
        std::fabs(person->LastAnimationPlayback->PracticeWeight) <= LastPracticePruneWeightThreshold)
        person->LastAnimationPlayback = nullptr;
    if (person->AnimationPlayback && person->AnimationPlayback->RouteDriven && !person->NativeRoute)
        StopCurrentAnimation(person);
    UpdateCarryPractice(person);
    UpdateBackgroundPractice(person);
    UpdateAnimatorWalkingScale(person);
    if (!AnimatorOutOfBounds(person) && !person->NativeOutfitTransitionActive) {
        const bool firstFollowTick = person->NativeRoute && person->NativeRoute->BeginFollowPendingTick;
        if (firstFollowTick) person->NativeRoute->BeginFollowPendingTick = false;
        const bool routeHeadingClamped = !firstFollowTick && UpdateAnimatorRootDirection(*this, person);
        RouteExecutor::TryBeginRouteTurnRoot(*this, person);
        ApplyAnimatorRouteEntryGate(person, routeHeadingClamped);
        RouteExecutor::TickRouteTurnRootInterpolation(*this, person);
        if (person->AnimatorPoolTile && person->AnimatorRouteTransitionState == 0)
            person->AnimatorRouteTransitionState = 1;
        switch (person->AnimatorControlState) {
            case 0:
                if (person->AnimatorPracticeScaleEnabled && person->AnimationPlayback) {
                    const auto& primaryPractice = person->AnimationPlayback;
                    const float practiceScale = person->AnimatorWalkingScale;
                    primaryPractice->SetPracticeScale(primaryPractice->PracticeScale < 0.0f ? -practiceScale
                                                                                            : practiceScale);
                }
                break;
            case 1:
                if (person->AnimationPlayback && (*person)[PersonData::FreezeForIdleHotDate] == 0) {
                    StopCurrentAnimation(person);
                    person->BackgroundPracticePersonState = -1;
                    UpdateBackgroundPractice(person);
                }
                person->AnimatorGaitEntryState = 0;
                person->AnimatorPoolTransitionState = 0;
                break;
            case 2:
                if (person->AnimationPlayback) {
                    StopCurrentAnimation(person);
                    person->BackgroundPracticePersonState = -1;
                    UpdateBackgroundPractice(person);
                }
                person->AnimatorGaitEntryState = 0;
                person->AnimatorPoolTransitionState = 0;
                break;
            case 4:
            case 12:
                person->AnimatorGaitEntryState = 0;
                if (!person->AnimatorPoolTile) person->AnimatorPoolTransitionState = 0;
                break;
            case 8:
                person->AnimatorGaitEntryState = 1;
                person->AnimatorPoolTransitionState = 1;
                break;
            default:
                break;
        }
        if (person->AnimatorControlState == 6 || person->AnimatorControlState == 7 ||
            person->AnimatorControlState == 11) {
            person->AnimatorGaitEntryState = 0;
            person->AnimatorPoolTransitionState = 0;
        }
        if (person->AnimatorControlState != 5 && person->NativeRoute &&
            person->NativeRoute->MotionAnimationIndex >= 11 && person->NativeRoute->MotionAnimationIndex <= 18) {
            person->AnimatorPoolTransitionState = 1;
        }
        TickRouteLocomotionFade(person);
        TickRouteFollowTransition(person);
        TickPoolSwimExit(person);
        TickDeferredEndFollow(person);
        RouteExecutor::TickStandingStartRootInterpolation(*this, person);
        {
            const auto* stack = SavedExecutionStacks.Find(person->Id);
            RouteExecutor::TickRouteRootMovement(*this, person, stack ? stack->get() : nullptr);
        }
        TickAnchorRootPinning(person);
        if (!AvatarAnimationRootOnly && person->NativeRoute && person->NativeRoute->AnimatorFollowState == -1 &&
            person->AnimatorControlState != 4 && person->AnimatorControlState != 5 && person->AnimationPlayback &&
            person->AnimationPlayback->RouteDriven && person->AnimationPlayback->Loop &&
            person->AnimationPlayback->Clip->DurationMilliseconds > 0.0f &&
            person->AnimationPlayback->Clip->FrameCount > 0) {
            const auto arrivalPlayback = person->AnimationPlayback;
            const float scale = std::fabs(arrivalPlayback->PracticeScale);
            const auto frameCount = static_cast<float>(arrivalPlayback->Clip->FrameCount);
            const float nextFrame = std::fmod(
                arrivalPlayback->Frame +
                    frameCount * (42.0f * scale / arrivalPlayback->Clip->DurationMilliseconds),
                frameCount);
            arrivalPlayback->AdvanceRouteFrame(nextFrame, true);
        }
    }
    if (AvatarAnimationRootOnly) return;
    const auto tick = [this, person](const std::shared_ptr<AvatarAnimationPlayback>& playback) {
        const bool isLast = playback == person->LastAnimationPlayback;
        playback->Tick(!isLast, person->AnimatorMilliseconds);
        if (isLast) {
            playback->EventQueue.clear();
            playback->SoundEventQueue.clear();
            return;
        }
        person->PendingAnimationEvents.insert(person->PendingAnimationEvents.end(), playback->EventQueue.begin(),
                                              playback->EventQueue.end());
        playback->EventQueue.clear();
        for (const auto& sound : playback->SoundEventQueue) {
            if (ApplyAnimationTimeProperty(person, *playback, sound)) continue;
            if (sound.PackId.empty() && (sound.Resource == "anchor" || sound.Resource == "discontinuity")) continue;
            if (AnimationSound) AnimationSound(person->Id, sound);
        }
        playback->SoundEventQueue.clear();
    };
    for (const auto& playback : person->GetAnimationPracticeApplicationOrder()) tick(playback);
    if (const auto& fadedLast = person->LastAnimationPlayback;
        fadedLast && !fadedLast->IsPracticeWeightFadeActive() &&
        std::fabs(fadedLast->PracticeWeight) <= LastPracticePruneWeightThreshold) {
        person->LastAnimationPlayback = nullptr;
    }
    TickHeadPosture(person);
}

void SimulationWorld::TickAnchorRootPinning(XPerson* person) {
    const int control = person->AnimatorControlState;
    if (!AnchorBoneWorldResolver || !person->AnimationPlayback || !person->NativeRoute ||
        person->NativeRoute->AnimatorFollowState != 1 ||
        (control != 6 && control != 8 && control != 9 && control != 10)) {
        person->AnimatorAnchorInitialized = false;
        return;
    }
    if (!person->AnimatorAnchorBone || person->AnimatorAnchorBone->empty() || !person->AnimatorRootX ||
        !person->AnimatorRootY || !Base::IsFinite(*person->AnimatorRootX) ||
        !Base::IsFinite(*person->AnimatorRootY)) {
        person->AnimatorAnchorInitialized = false;
        return;
    }
    const float rx = *person->AnimatorRootX;
    const float ry = *person->AnimatorRootY;
    const auto boneAvatarPos = AnchorBoneWorldResolver(person, *person->AnimatorAnchorBone);
    if (!boneAvatarPos) return;
    // 0058dc76.c:101-103 zeroes avatar-local X/Y and transforms (0, 0, bz) by the avatar world transform
    // (LotFacingAngle rotation + body scale + root translation in VitaBoy units).
    constexpr float scale = 16.0f / 3.0f;
    const float rootDirection = AvatarDirection::RootDirection(
        person->AnimatorRootDirection, (*person)[ObjectData::Direction], person->AnimatorDisplacementDirection);
    const float angle = AvatarDirection::LotFacingAngle(rootDirection);
    const float bodyScale = Base::IsFinite(person->AnimatorBodyScale) && person->AnimatorBodyScale > 0.0f
                                ? person->AnimatorBodyScale
                                : 1.0f;
    // Vector3.Transform((0, 0, bz), Matrix4x4.CreateRotationY(angle)) * bodyScale + (ry, 0, rx) / scale
    const float bz = boneAvatarPos->Z;
    const Base::Vector3 curPos{bz * std::sin(angle) * bodyScale + ry / scale, 0.0f * bodyScale,
                               bz * std::cos(angle) * bodyScale + rx / scale};
    if (!person->AnimatorAnchorInitialized) {
        person->AnimatorAnchorWorldPosition = curPos;
        person->AnimatorAnchorInitialized = true;
        return;
    }
    const float dx = scale * (person->AnimatorAnchorWorldPosition.Z - curPos.Z);
    const float dy = scale * (person->AnimatorAnchorWorldPosition.X - curPos.X);
    const float distSq = dx * dx + dy * dy;
    if (distSq > 0.01f && distSq <= 10000.0f) {
        person->AnimatorRootX = rx + dx;
        person->AnimatorRootY = ry + dy;
    }
}

bool SimulationWorld::ApplyAnimationTimeProperty(XPerson* person, AvatarAnimationPlayback& playback,
                                                 const AvatarAnimationSoundEvent& prop) {
    if (!prop.PackId.empty()) return false;
    const int intValue = ParseCue(prop.Cue);
    if (prop.Resource == "interruptable" || prop.Resource == "interruptible") {
        playback.Interruptible = intValue != 0;
    } else if (prop.Resource == "lefthand") {
        (*person)[PersonData::HandGestureLeft] = static_cast<std::int16_t>(intValue);
    } else if (prop.Resource == "righthand") {
        (*person)[PersonData::HandGestureRight] = static_cast<std::int16_t>(intValue);
    } else if (prop.Resource == "censor") {
        (*person)[PersonData::CensorshipFlags] = static_cast<std::int16_t>(intValue);
    } else if (prop.Resource == "dress") {
        person->DressAccessory(prop.Cue);
    } else if (prop.Resource == "undress") {
        person->UndressAccessory(prop.Cue);
    } else if (prop.Resource == "discontinuity") {
        if (person->LastAnimationPlayback) {
            person->LastAnimationPlayback = nullptr;
            person->AnimatorDiscontinuityPending = true;
        }
    } else if (prop.Resource == "anchor") {
        if (&playback != person->AnimationPlayback.get()) return false;
        const auto& boneName = prop.BoneName;
        if (intValue == 0) {
            playback.AnchorBone = std::nullopt;
            if (person->AnimatorAnchorBone == boneName) {
                person->AnimatorAnchorBone = std::nullopt;
                person->AnimatorAnchorInitialized = false;
            }
        } else {
            playback.AnchorBone = boneName;
            if (person->AnimatorAnchorBone != boneName) {
                person->AnimatorAnchorBone = boneName;
                person->AnimatorAnchorInitialized = false;
            }
        }
    } else {
        return false;
    }
    return true;
}

void SimulationWorld::TickHeadPosture(XPerson* person) {
    auto& data = *person;
    if (data[PersonData::HeadSeekTimeout] > 0) {
        data[PersonData::HeadSeekTimeout]--;
        if (data[PersonData::HeadSeekTimeout] == 0) data[PersonData::HeadSeekState] = 8;
    }

    const bool seeking = (data[PersonData::HeadSeekState] & 1) != 0;
    bool hitLimit = false;
    person->AnimatorHeadAdjustment =
        Pose::AdvanceHeadAdjustment(person->AnimatorHeadAdjustment, person->AnimatorHeadBaselineDirection,
                                    person->AnimatorHeadTargetDirection, seeking, hitLimit);
    if (hitLimit) {
        switch (data[PersonData::HeadSeekLimitAction]) {
            case 0: data[PersonData::HeadSeekState] = 5; break;
            case 1: data[PersonData::HeadSeekState] = 4; break;
            default: break;
        }
    }

    const auto& available = person->AnimatorHeadSeekRegistrationsAvailable;
    if ((available && !*available) || (!available && !HeadSeekGeometryResolver) ||
        (data[PersonData::HeadSeekState] & 1) == 0)
        return;

    XObject* target = nullptr;
    if (data[PersonData::HeadSeekObject] != 0) {
        target = ObjectByStackObject(person, data[PersonData::HeadSeekObject]);
        if (!target || target->Position.Height != person->Position.Height) {
            data[PersonData::HeadSeekObject] = 0;
            data[PersonData::HeadSeekState] = 0x10;
        }
    }

    if (!HeadSeekGeometryResolver) return;
    if (const auto geometry = HeadSeekGeometryResolver(person, target ? target : person)) {
        if (target) person->AnimatorHeadTargetPoint = geometry->Target;
        person->AnimatorHeadBaselineDirection =
            Pose::HeadDirection(geometry->Actor, geometry->HeadFake, person->AnimatorHeadBaselineDirection);
        person->AnimatorHeadTargetDirection = Pose::HeadDirection(geometry->Actor, person->AnimatorHeadTargetPoint,
                                                                  person->AnimatorHeadTargetDirection);
    }
}

// Matches Sims.exe FUN_00586ed8.
void SimulationWorld::StopCurrentAnimation(XPerson* person) {
    if (const auto current = person->AnimationPlayback) {
        current->EventQueue.clear();
        current->SoundEventQueue.clear();
        if (current->PracticeWeight > LastPracticePruneWeightThreshold) {
            current->RouteDriven = false;
            current->AllowUnblendedOverride = false;
            current->PracticePriority = current->PracticePriority + 1;
            current->FadePracticeWeight(person->AnimatorMilliseconds,
                                        person->AnimatorMilliseconds + StopPracticeFadeDurationMilliseconds,
                                        current->PracticeWeight, 0.0f);
            person->LastAnimationPlayback = current;
        } else {
            person->LastAnimationPlayback = nullptr;
        }
    }
    person->AnimationPlayback = nullptr;
    person->AnimatorAnchorBone = std::nullopt;
    person->AnimatorAnchorInitialized = false;
    person->AnimatorAnchorWorldPosition = {};
    person->AnimatorCurrentSkill = -1;
}

// Matches Sims.exe FUN_005926e6.
void SimulationWorld::BeginPrimaryAnimation(XPerson* person, const std::shared_ptr<AvatarAnimationPlayback>& next) {
    StopCurrentAnimation(person);
    const auto& background = person->BackgroundAnimationPlayback;
    if (person->AnimatorDiscontinuityPending) {
        person->AnimatorDiscontinuityPending = false;
        person->LastAnimationPlayback = nullptr;
        next->PracticePriority += 5;
    } else if (!person->LastAnimationPlayback && background &&
               background->PracticeWeight > LastPracticePruneWeightThreshold) {
        auto fadingBackground = std::make_shared<AvatarAnimationPlayback>(
            background->Clip, background->Backwards, background->Loop, person->AnimatorMilliseconds);
        fadingBackground->PracticeWeight = background->PracticeWeight;
        fadingBackground->PracticePriority = next->PracticePriority + 1;
        fadingBackground->AllowUnblendedOverride = false;
        fadingBackground->SetFrame(background->Frame);
        fadingBackground->SetPracticeScale(background->PracticeScale);
        fadingBackground->FadePracticeWeight(person->AnimatorMilliseconds,
                                             person->AnimatorMilliseconds + StopPracticeFadeDurationMilliseconds,
                                             background->PracticeWeight, 0.0f);
        person->LastAnimationPlayback = fadingBackground;
    }
    person->PendingAnimationEvents.clear();
    person->AnimatorCurrentSkill = -1;
    person->AnimationPlayback = next;
}

void SimulationWorld::StopReachAnimation(XPerson* person) {
    StopCurrentAnimation(person);
    person->ReachAnimationActive = false;
    person->PrimaryAnimationWaiting = false;
    person->PrimaryAnimationEventsRun = 0;
    person->PrimaryAnimationBackwards = false;
    person->PendingAnimationEvents.clear();
    switch ((*person)[PersonData::Sitting]) {
        case 0: person->AnimatorControlState = 3; break;
        case 1: person->AnimatorControlState = 1; break;
        case 2: person->AnimatorControlState = 2; break;
        default: break;
    }
}

bool SimulationWorld::UpdateAnimatorRootDirection(SimulationWorld& world, XPerson* person) {
    const int control = person->AnimatorControlState;
    if (control != 3 && control != 9 && control != 10) return false;
    if (!person->NativeRoute || person->NativeRoute->MotionTargetX == INT_MIN ||
        person->NativeRoute->MotionTargetY == INT_MIN)
        return false;
    auto route = *person->NativeRoute;
    if (route.LocomotionFadeEndMils != 0) {
        if (!RouteExecutor::HasExplicitArrivalHeading(route) && person->AnimatorRootDirection) {
            const float activeDir = *person->AnimatorRootDirection;
            const auto settleTarget = static_cast<float>(AvatarDirection::ToObjectDirection(activeDir));
            person->AnimatorRootDirection = AvatarDirection::Approach(activeDir, settleTarget, 0.2f);
            (*person)[ObjectData::Direction] =
                AvatarDirection::ToObjectDirection(*person->AnimatorRootDirection);
        }
        return false;
    }

    const float rootX = person->AnimatorRootX.value_or(route.MotionX);
    const float rootY = person->AnimatorRootY.value_or(route.MotionY);
    if (!Base::IsFinite(rootX) || !Base::IsFinite(rootY)) return false;
    const auto lookahead = RouteExecutor::ResolveRouteLookahead(world, person, route, rootX, rootY);
    if (lookahead.AdvancedCursor) {
        route = lookahead.Route;
        person->NativeRoute = route;
    }
    const float deltaX = lookahead.TargetX - rootX;
    const float deltaY = lookahead.TargetY - rootY;
    const float distanceSquared = deltaX * deltaX + deltaY * deltaY;
    if (distanceSquared <= 1e-6f && !route.MotionTargetIsDestination) return false;

    const float current =
        person->AnimatorRootDirection.value_or(static_cast<float>((*person)[ObjectData::Direction]));
    const float targetDirection =
        distanceSquared <= 1e-6f && route.MotionTargetIsDestination
            ? (RouteExecutor::HasExplicitArrivalHeading(route)
                   ? RouteExecutor::ArrivalHeading(route)
                   : static_cast<float>(AvatarDirection::ToObjectDirection(current)))
            : AvatarDirection::Toward(deltaX, deltaY);
    if ((control == 9 || control == 10) && route.AnimatorFollowState == 1 &&
        person->AnimatorRouteTransitionState == 0 && distanceSquared > 0.25f) {
        const float headingError = WrapHeading(targetDirection - current);
        float largeTurnThreshold = person->AnimatorBodyStringMode > 1 ? 0.57f : 2.0f;
        if (person->AnimatorWalkingScale < 1.0f && person->AnimatorWalkingScale > 0.0f)
            largeTurnThreshold /= person->AnimatorWalkingScale;
        if (std::fabs(headingError) >= largeTurnThreshold) {
            const auto turnSkill = RouteExecutor::BodyTurnSkillForHeadingError(headingError).Skill;
            if (HasRootMotion(RouteExecutor::ResolveWalkAnimation(world, person, turnSkill))) {
                person->AnimatorControlState = 3;
                person->AnimatorGaitEntryState = 0;
                return false;
            }
        }
    }

    float step = person->AnimatorBodyStringMode > 1 ? 0.056f : 0.2f;
    if (person->AnimatorWalkingScale < 1.0f && person->AnimatorWalkingScale > 0.0f)
        step /= person->AnimatorWalkingScale;
    bool clamped = false;
    person->AnimatorRootDirection = AvatarDirection::Approach(current, targetDirection, step, clamped);
    (*person)[ObjectData::Direction] = AvatarDirection::ToObjectDirection(*person->AnimatorRootDirection);
    return clamped;
}

void SimulationWorld::ApplyAnimatorRouteEntryGate(XPerson* person, bool routeHeadingClamped) {
    if ((person->AnimatorControlState != 3 && person->AnimatorControlState != 9) || !person->NativeRoute ||
        person->NativeRoute->MotionTargetX == INT_MIN || person->NativeRoute->MotionTargetY == INT_MIN)
        return;
    auto route = *person->NativeRoute;

    const int walkStyle = (*person)[ObjectData::WalkStyle];
    const bool running = walkStyle == 1;
    const int currentSkill = person->AnimatorCurrentSkill;
    const float rootX = person->AnimatorRootX.value_or(route.MotionX);
    const float rootY = person->AnimatorRootY.value_or(route.MotionY);
    if (route.TransitionTargetX || route.AnimatorFollowState == -1 || route.AnimatorFollowState == 2 ||
        RouteExecutor::IsRoutePreferenceArrival(person, route, rootX, rootY))
        return;
    const auto targetX = static_cast<float>(route.MotionTargetX);
    const auto targetY = static_cast<float>(route.MotionTargetY);
    const float remainingDistance = Base::IsFinite(rootX) && Base::IsFinite(rootY)
                                        ? std::sqrt(Squared(targetX - rootX) + Squared(targetY - rootY))
                                        : 0.0f;
    const bool finalSegment = !route.MotionPath || route.MotionPath->size() <= 1 || route.MotionTargetIsDestination;
    if (finalSegment) {
        const bool canEnterGait =
            (person->AnimatorRouteTransitionState == 0 || person->AnimatorPoolTile) &&
            (remainingDistance >= (running ? 4.5f : 3.0f) ||
             !HasRootMotion(RouteExecutor::ResolveWalkAnimation(*this, person, 15)));
        if (canEnterGait) person->AnimatorControlState = running ? 10 : 9;
    } else if (!(person->AnimationPlayback && !person->AnimationPlayback->Interruptible &&
                 !person->AnimationPlayback->EndReached)) {
        person->AnimatorControlState = running ? 10 : 9;
    }

    bool entersGait = person->AnimatorLocomotionFadeGate != 0 || person->AnimatorGaitEntryState != 0 ||
                      currentSkill == 20 || currentSkill == 21 ||
                      (person->AnimatorPoolTile && person->AnimatorPoolTransitionState != 0);
    if (!entersGait && !person->AnimatorPoolTile) {
        const auto thresholdSkill = RouteExecutor::ResolveWalkAnimation(*this, person, running ? 22 : 19);
        const float threshold = (thresholdSkill ? thresholdSkill->StandardDistance : 0.0f) * (16.0f / 3.0f);
        const auto lookahead = RouteExecutor::ResolveRouteLookahead(*this, person, route, rootX, rootY);
        const float offsetSquared = Squared(lookahead.TargetX - rootX) + Squared(lookahead.TargetY - rootY);
        entersGait = routeHeadingClamped || offsetSquared <= threshold * threshold;
    }

    if (!entersGait) {
        const std::int16_t startSkill = running ? 22 : 19;
        const auto startClip = RouteExecutor::ResolveWalkAnimation(*this, person, startSkill);
        if (route.MotionAnimationIndex >= 0 || HasRootMotion(startClip)) {
            person->AnimatorProjectedRootStepX = 0.0f;
            person->AnimatorProjectedRootStepY = 0.0f;
            person->AnimatorControlState = running ? 11 : 6;
            if (route.MotionAnimationIndex < 0 && HasRootMotion(startClip)) {
                person->AnimatorGaitEntryState = 0;
                person->AnimatorPoolTransitionState = 0;
                const float originX = Base::IsFinite(rootX) ? rootX : static_cast<float>(person->Position.X);
                const float originY = Base::IsFinite(rootY) ? rootY : static_cast<float>(person->Position.Y);
                route.MotionAnimationIndex = startSkill;
                route.MotionFrame = 0.0f;
                route.MotionPracticeFrame = 0.0f;
                if (startClip->StandardDistance > 0.0f) {
                    const float angle = (person->AnimatorRootDirection.value_or(
                                             static_cast<float>((*person)[ObjectData::Direction])) +
                                         6.0f) *
                                        (Pi / 4.0f);
                    const float startDistance = startClip->StandardDistance * (16.0f / 3.0f);
                    route.StartRootOriginX = originX;
                    route.StartRootOriginY = originY;
                    route.StartRootTargetX = originX + std::cos(angle) * startDistance;
                    route.StartRootTargetY = originY + std::sin(angle) * startDistance;
                }
                person->NativeRoute = route;
                RouteExecutor::ShowWalkSkill(
                    *this, person, startClip, 0.0f,
                    static_cast<int>(startClip->StandardRootMotionSamples()->size()));
            }
            return;
        }
    }

    person->AnimatorGaitEntryState = 1;
    if (person->AnimatorPoolTile) person->AnimatorPoolTransitionState = 1;
    if (person->AnimatorControlState == 10 && !running) person->AnimatorControlState = 9;
    const int gaitSkill = person->AnimatorControlState == 9 ? 20 : person->AnimatorControlState == 10 ? 21 : 0;
    if (gaitSkill == 0 || currentSkill == gaitSkill) return;

    person->AnimatorProjectedRootStepX = 0.0f;
    person->AnimatorProjectedRootStepY = 0.0f;

    const auto clip = RouteExecutor::ResolveWalkAnimation(*this, person, gaitSkill);
    if (!HasRootMotion(clip)) return;
    route.MotionAnimationIndex = static_cast<std::int16_t>(gaitSkill);
    route.MotionFrame = 0.0f;
    route.MotionPracticeFrame = 0.0f;
    person->NativeRoute = route;
    RouteExecutor::ShowWalkSkill(*this, person, clip, 0.0f,
                                 static_cast<int>(clip->StandardRootMotionSamples()->size()));
}

bool SimulationWorld::AnimatorOutOfBounds(XPerson* person) {
    const auto* map = LotRoomMaps.Find(person->Position.Height);
    if (!map) return false;
    const int tileX = person->Position.X >> 4;
    const int tileY = person->Position.Y >> 4;
    return tileX < 1 || tileY < 1 || tileX >= (*map)->Width - 1 || tileY >= (*map)->Height - 1;
}

void SimulationWorld::TickRouteLocomotionFade(XPerson* person) {
    if (!person->NativeRoute || person->NativeRoute->MotionTargetX == INT_MIN ||
        person->NativeRoute->MotionTargetY == INT_MIN || !person->AnimationPlayback ||
        !person->AnimationPlayback->RouteDriven) {
        person->AnimatorLocomotionFadeGate = 0;
        return;
    }
    auto route = *person->NativeRoute;
    const auto playback = person->AnimationPlayback;

    if (route.MotionPath && route.MotionPath->size() > 1 && !route.MotionTargetIsDestination) return;
    const int control = person->AnimatorControlState;
    if (control != 3 && control != 9 && control != 10) return;
    if ((*person)[ObjectData::RoutePreference] != 0) return;

    const auto targetX = static_cast<float>(route.MotionTargetX);
    const auto targetY = static_cast<float>(route.MotionTargetY);
    if (route.LocomotionFadeEndMils > 0) {
        const float expiryRootX = person->AnimatorRootX.value_or(route.MotionX);
        const float expiryRootY = person->AnimatorRootY.value_or(route.MotionY);
        const float distanceToTarget =
            Base::IsFinite(expiryRootX) && Base::IsFinite(expiryRootY)
                ? std::sqrt(Squared(targetX - expiryRootX) + Squared(targetY - expiryRootY))
                : std::numeric_limits<float>::infinity();
        if ((*person)[ObjectData::WalkStyle] != 1 && distanceToTarget < 2.0f &&
            person->AnimatorMilliseconds < route.LocomotionFadeEndMils)
            return;

        route.LocomotionFadeEndMils = -1;
        person->NativeRoute = route;
        person->AnimatorLocomotionFadeGate = 0;
        person->AnimatorPoolTransitionState = 0;
    }

    if (route.LocomotionFadeEndMils < 0) {
        person->AnimatorRootX = targetX;
        person->AnimatorRootY = targetY;
        if (route.LookTowardsFollow) person->AnimatorRootDirection = static_cast<float>(route.ArrivalFacing);
        person->AnimatorControlState = 3;
        StopCurrentAnimation(person);
        auto arrived = route;
        arrived.AnimatorFollowState = -1;
        arrived.MotionAnimationIndex = -1;
        arrived.LocomotionFadeEndMils = 0;
        arrived.MotionX = targetX;
        arrived.MotionY = targetY;
        person->NativeRoute = arrived;
        person->AnimatorLocomotionFadeGate = 0;
        person->AnimatorPoolTransitionState = 0;
        return;
    }

    const auto& clip = playback->Clip;
    if (!LocomotionStrideResolver || clip->FrameCount <= 0 || clip->DurationMilliseconds <= 0.0f ||
        person->AnimatorWalkingScale <= 0.0f)
        return;

    const float rootX = person->AnimatorRootX.value_or(route.MotionX);
    const float rootY = person->AnimatorRootY.value_or(route.MotionY);
    if (!Base::IsFinite(rootX) || !Base::IsFinite(rootY)) return;
    const float distance = std::sqrt(Squared(targetX - rootX) + Squared(targetY - rootY));

    std::optional<Character::LocomotionFadeResult> fade;
    const auto markerClip = RouteExecutor::ResolveWalkAnimation(*this, person, 0x14);
    std::optional<LocomotionStride> strides;
    if (markerClip && markerClip->LocomotionMarkerOne && !markerClip->LocomotionMarkerOne->Bone.empty() &&
        markerClip->LocomotionMarkerTwo && !markerClip->LocomotionMarkerTwo->Bone.empty())
        strides = LocomotionStrideResolver(person, markerClip->Name);
    if (strides) {
        const auto& markerOne = *markerClip->LocomotionMarkerOne;
        const auto& markerTwo = *markerClip->LocomotionMarkerTwo;
        const float phase = playback->Frame / static_cast<float>(clip->FrameCount);
        float stride = Pose::LocomotionStrideAtPhase(phase, markerOne.NormalizedTime, markerTwo.NormalizedTime,
                                                     strides->MarkerOneStride, strides->MarkerTwoStride);
        if (!person->AnimatorPoolTile && (*person)[ObjectData::WalkStyle] == 1)
            stride *= person->AnimatorWalkingScale;

        fade = Pose::LocomotionFade(distance, stride, phase, markerOne.NormalizedTime, markerTwo.NormalizedTime,
                                    clip->DurationMilliseconds, person->AnimatorWalkingScale);
        if (!fade && stride <= 0.0f && route.MotionTargetIsDestination && distance <= 1e-3f)
            fade = Character::LocomotionFadeResult{0.2f, 100};
    } else if (route.MotionTargetIsDestination && distance <= 1e-3f) {
        fade = Character::LocomotionFadeResult{0.2f, 100};
    }

    if (!fade) return;

    person->AnimatorRouteTransitionState = 1;
    person->AnimatorPoolTransitionState = 1;
    const int endMils = person->AnimatorMilliseconds + fade->DurationMilliseconds;
    playback->FadePracticeWeight(person->AnimatorMilliseconds, endMils, playback->PracticeWeight,
                                 fade->TargetWeight);
    route.LocomotionFadeEndMils = endMils;
    person->NativeRoute = route;
    person->AnimatorLocomotionFadeGate = 1;
}

void SimulationWorld::TickRouteFollowTransition(XPerson* person) {
    if (!person->NativeRoute || person->NativeRoute->AnimatorFollowState != -1) return;
    auto& route = *person->NativeRoute;
    const float rootX = person->AnimatorRootX.value_or(route.MotionX);
    const float rootY = person->AnimatorRootY.value_or(route.MotionY);
    if (route.TransitionTargetX && route.TransitionTargetY) {
        if (std::fabs(rootX - *route.TransitionTargetX) > 0.000001f ||
            std::fabs(rootY - *route.TransitionTargetY) > 0.000001f)
            return;
        route.AnimatorFollowState = 2;
        route.TransitionTargetX = std::nullopt;
        route.TransitionTargetY = std::nullopt;
        return;
    }
    if (route.MotionAnimationIndex != -1) return;
    if (!Base::IsFinite(rootX) || !Base::IsFinite(rootY) || std::fabs(rootX - route.MotionX) > 0.000001f ||
        std::fabs(rootY - route.MotionY) > 0.000001f)
        return;

    if (RouteExecutor::HasExplicitArrivalHeading(route) && route.MotionTargetIsDestination) {
        const float headingError = WrapHeading(
            RouteExecutor::ArrivalHeading(route) -
            person->AnimatorRootDirection.value_or(static_cast<float>((*person)[ObjectData::Direction])));
        if (std::fabs(headingError) > 0.000001f) return;
    }
    route.AnimatorFollowState = 2;
}

void SimulationWorld::TickDeferredEndFollow(XPerson* person) {
    if (!person->NativeRoute || !person->NativeRoute->EndFollowPending ||
        person->NativeRoute->AnimatorFollowState != 1 ||
        (person->AnimationPlayback && !person->AnimationPlayback->Interruptible &&
         !person->AnimationPlayback->EndReached))
        return;
    const auto route = *person->NativeRoute;

    bool poolSwimExitStarted = false;
    std::optional<float> poolSwimExitRootX;
    std::optional<float> poolSwimExitRootY;
    std::optional<float> poolSwimExitDirection;
    if (person->AnimatorPoolTile) {
        person->AnimatorRouteTransitionState = 3;
        if (person->AnimatorPoolTransitionState == 0) {
            person->AnimatorControlState = 3;
        } else {
            poolSwimExitStarted = true;
            poolSwimExitRootX = person->AnimatorRootX.value_or(route.MotionX);
            poolSwimExitRootY = person->AnimatorRootY.value_or(route.MotionY);
            poolSwimExitDirection =
                person->AnimatorRootDirection.value_or(static_cast<float>((*person)[ObjectData::Direction]));
            StartPoolSwimExitPractice(person);
        }
    }

    auto updated = route;
    updated.AnimatorFollowState = poolSwimExitStarted ? 1 : 3;
    updated.EndFollowPending = !poolSwimExitStarted;
    updated.PoolSwimExitPending = poolSwimExitStarted;
    updated.PoolSwimExitRootX = poolSwimExitRootX;
    updated.PoolSwimExitRootY = poolSwimExitRootY;
    updated.PoolSwimExitDirection = poolSwimExitDirection;
    person->NativeRoute = updated;
}

void SimulationWorld::StartPoolSwimExitPractice(XPerson* person) {
    person->AnimatorControlState = 7;
    const auto swimExit = RouteExecutor::ResolveWalkAnimation(*this, person, 0x13);
    if (swimExit) {
        auto next = std::make_shared<AvatarAnimationPlayback>(swimExit, true, false, person->AnimatorMilliseconds);
        next->Interruptible = true;
        next->PoolSwimExit = true;
        BeginPrimaryAnimation(person, next);
    }
    person->AnimatorCurrentSkill = 0x13;
}

void SimulationWorld::TickPoolSwimExit(XPerson* person) {
    if (!person->NativeRoute || !person->NativeRoute->PoolSwimExitPending) return;
    auto route = *person->NativeRoute;
    if (person->AnimatorControlState == 7 &&
        (!person->AnimationPlayback || person->AnimationPlayback->EndReached)) {
        const float rootX = route.PoolSwimExitRootX ? *route.PoolSwimExitRootX
                                                    : person->AnimatorRootX.value_or(route.MotionX);
        const float rootY = route.PoolSwimExitRootY ? *route.PoolSwimExitRootY
                                                    : person->AnimatorRootY.value_or(route.MotionY);
        const float direction =
            route.PoolSwimExitDirection
                ? *route.PoolSwimExitDirection
                : person->AnimatorRootDirection.value_or(static_cast<float>((*person)[ObjectData::Direction]));
        person->AnimatorRootX = rootX;
        person->AnimatorRootY = rootY;
        person->AnimatorRootDirection = direction;
        (*person)[ObjectData::Direction] = AvatarDirection::ToObjectDirection(direction);
        person->AnimatorStateTailField198 = 1;
        StopCurrentAnimation(person);
        person->AnimatorControlState = 3;
        route.MotionX = rootX;
        route.MotionY = rootY;
        route.AnimatorFollowState = person->AnimatorRouteTransitionState == 1   ? -1
                                    : person->AnimatorRouteTransitionState == 2 ? 2
                                                                                : 3;
        route.PoolSwimExitPending = false;
        person->NativeRoute = route;
        return;
    }
    if (person->AnimatorRouteTransitionState != 3) return;
    if (person->AnimationPlayback && person->AnimationPlayback->PoolSwimExit &&
        person->AnimationPlayback->EndReached) {
        StopCurrentAnimation(person);
        person->AnimatorControlState = 3;
        route.AnimatorFollowState = 3;
        route.PoolSwimExitPending = false;
        person->NativeRoute = route;
        return;
    }
    if (person->AnimatorControlState != 7) return;

    person->AnimatorControlState = 3;
    route.AnimatorFollowState = 3;
    route.PoolSwimExitPending = person->AnimationPlayback && person->AnimationPlayback->PoolSwimExit;
    person->NativeRoute = route;
}

void SimulationWorld::UpdateAnimatorWalkingScale(XPerson* person) {
    float scaleSelector = 1.0f;
    if ((*person)[ObjectData::WalkStyle] == 1) {
        if (person->AnimatorControlState == 0)
            scaleSelector = 8.0f;
        else if (person->AnimatorControlState >= 4 && person->AnimatorControlState <= 9)
            scaleSelector = person->AnimatorBodyStringMode <= 1 ? 8.0f : 0.0f;
    }
    const float target = 1.2f + scaleSelector * (scaleSelector < 0.5f ? 0.2f : 0.4f);
    constexpr float step = 0.2f;
    float current = person->AnimatorWalkingScale;
    if (current >= target - step && current <= target + step)
        current = target;
    else if (target > current)
        current += step;
    else
        current = target;
    person->AnimatorWalkingScale = current;
    if (person->NativeRoute) person->NativeRoute->MotionPlaybackScale = current;
}

void SimulationWorld::UpdateCarryPractice(XPerson* person) {
    if (person->CarryPracticeMode == 6) return;

    int desiredState = -1;
    if (!person->ReachAnimationActive) {
        person->CarryPracticeMode =
            !person->FootprintSlots.empty() && person->FootprintSlots[0]->OccupantObjectId != 0 ? 1 : 0;
        if (person->CarryPracticeMode > 0 && person->CarryPracticeMode < 6) desiredState = 0;
    }

    if (desiredState == person->CarryPracticeCachedState) return;

    person->CarryAnimationPlayback = nullptr;
    if (desiredState == 0) {
        const auto clip = RouteExecutor::ResolveWalkAnimation(*this, person, 0x26);
        if (clip)
            person->CarryAnimationPlayback =
                std::make_shared<AvatarAnimationPlayback>(clip, false, true, person->AnimatorMilliseconds);
    }
    person->CarryPracticeCachedState = desiredState;
}

void SimulationWorld::UpdateBackgroundPractice(XPerson* person) {
    const auto state = (*person)[PersonData::Sitting];
    const bool changed = state != person->BackgroundPracticePersonState ||
                         person->AnimatorPoolTile != person->BackgroundPracticePoolTile;
    // Human animator body string modes (0 and 1) preserve active practice, while pet modes (2 through 5)
    // trigger a refresh.
    const auto updateForPersonState = [person] {
        const int bodyStringMode = person->AnimatorBodyStringMode;
        const int value = bodyStringMode ^ 1;
        const int difference = (value >> 1) - (value & bodyStringMode);
        return (static_cast<std::uint32_t>(difference) & 0x40000000u) != 0;
    };
    if (changed) {
        person->BackgroundAnimationPlayback = nullptr;
    } else if (person->BackgroundAnimationPlayback && !updateForPersonState()) {
        return;
    }

    if ((static_cast<std::uint16_t>(person->Definition[static_cast<int>(Formats::ObjdField::VitaBoyFlags)]) &
         0x0004) != 0)
        return;

    person->BackgroundPracticePersonState = state;
    person->BackgroundPracticePoolTile = person->AnimatorPoolTile;

    const int standardIndex = state == 0 ? 3 : state == 1 ? 1 : state == 2 ? 2 : -1;
    if (standardIndex < 0) return;
    const auto clip = RouteExecutor::ResolveWalkAnimation(*this, person, standardIndex);
    if (!clip) return;
    person->BackgroundAnimationPlayback =
        std::make_shared<AvatarAnimationPlayback>(clip, false, true, person->AnimatorMilliseconds);
}

bool SimulationWorld::StartDirectPositionRoute(XPerson* person, ObjectPosition destination) {
    if (!person) throw Base::ArgumentNullException("person");
    if (person != ObjectById(person->Id)) throw Base::ArgumentException("The Sim is not in this world. (Parameter 'person')");
    if (const auto* previous = directPositionRoutes_.Find(person->Id)) {
        const auto ownerFrame = previous->Frame;
        if (RouteExecutor::CancelDirectPosition(*this, person, *ownerFrame))
            directPositionRoutes_.Remove(person->Id);
    }
    if (directPositionRoutes_.ContainsKey(person->Id) || person->NativeRoute)
        throw Base::InvalidOperationException("The Sim is already routing.");

    const auto frame = std::make_shared<StackFrame>(person->Id, std::vector<std::int16_t>{},
                                                    std::vector<std::int16_t>{});
    const auto* found = SavedExecutionStacks.Find(person->Id);
    const auto stack = found ? *found : nullptr;
    const auto result = RouteExecutor::StartDirectPosition(*this, person, *frame, destination, stack.get());
    if (result == PrimitiveResult::False) return false;
    if (frame->Waiting()) directPositionRoutes_.Add(person->Id, {frame, stack});
    return true;
}

void SimulationWorld::ContinueDirectPositionRoutes() {
    std::vector<std::pair<std::int16_t, DirectPositionRoute>> routes;
    for (const auto& [personId, route] : directPositionRoutes_) routes.emplace_back(personId, route);
    for (const auto& [personId, route] : routes) {
        auto* person = dynamic_cast<XPerson*>(ObjectById(personId));
        if (person && person->NativeOutfitTransitionActive) continue;
        if (!person || !person->NativeRoute || person->NativeRoute->OwnerFrame != route.Frame) {
            directPositionRoutes_.Remove(personId);
            continue;
        }

        const auto* stack = SavedExecutionStacks.Find(personId);
        RouteExecutor::Continue(*this, person, *route.Frame, stack ? stack->get() : nullptr);
        if (!route.Frame->Waiting()) directPositionRoutes_.Remove(personId);
    }
}

bool SimulationWorld::EnqueueInteractionAction(XPerson* person, XObject* owner,
                                               const Formats::Interaction& interaction, std::uint8_t interactionId,
                                               int priority, XObject* secondary, bool secondarySpecified,
                                               int recordFlags) {
    const auto action = std::make_shared<ActionQueueSlot>();
    action->Threshold = priority;
    action->Person = person;
    action->Owner = owner;
    action->Secondary = secondarySpecified ? secondary : owner;
    action->SetInteractionId(interactionId);
    action->ActionTree = interaction.ActionTree;
    action->Attenuation = InteractionAttenuation(person, interaction);
    action->Flags = (interaction.Flags & 0x100) != 0 ? 1 : 0;
    action->Flags |= recordFlags;
    return EnqueueInteractionAction(person, action, (recordFlags & 2) != 0);
}

std::shared_ptr<const Formats::InteractionTable> SimulationWorld::EffectiveInteractions(XObject* obj) {
    if (!obj) return nullptr;
    if (obj->TypeRecord && obj->TypeRecord->Interactions) return obj->TypeRecord->Interactions;
    constexpr auto masterId = static_cast<std::size_t>(Formats::ObjdField::MasterId);
    if (obj->Definition.size() > masterId && obj->Definition[masterId] != 0) {
        auto* resolved = InteractionMenus::Target(*this, obj);
        if (resolved->TypeRecord && resolved->TypeRecord->Interactions) return resolved->TypeRecord->Interactions;
        for (auto* member : MultiTileMembers(obj)) {
            if (member->TypeRecord && member->TypeRecord->Interactions) return member->TypeRecord->Interactions;
        }
    }
    return nullptr;
}

bool SimulationWorld::IsImmediateMenuInteraction(const ActionQueueSlot& choice) {
    const auto table = EffectiveInteractions(choice.Owner);
    const auto* interaction = FindInteraction(table, choice.RawDword10);
    return interaction && (interaction->Flags & 4) != 0;
}

bool SimulationWorld::RunImmediateMenuInteraction(XPerson* person, const std::shared_ptr<ActionQueueSlot>& choice) {
    if (ImmediateInteractionRunning || !choice->Owner || !choice->Owner->TypeRecord ||
        !choice->Owner->TypeRecord->BehaviorScope)
        return false;
    const auto scope = choice->Owner->TypeRecord->BehaviorScope;
    struct Restore {
        SimulationWorld& World;
        XPerson* Person;
        std::int16_t Priority;
        std::shared_ptr<ActionQueueSlot> Immediate;
        XPerson* ImmediatePerson;
        ~Restore() {
            Person->SetActivePriority(Priority);
            World.ImmediateInteractionRunning = false;
            World.ActiveImmediateAction = Immediate;
            World.ActiveImmediatePerson = ImmediatePerson;
        }
    } restore{*this, person, person->ActivePriority(), ActiveImmediateAction, ActiveImmediatePerson};
    ImmediateInteractionRunning = true;
    ActiveImmediateAction = choice;
    ActiveImmediatePerson = person;
    person->SetActivePriority(static_cast<std::int16_t>(choice->Threshold));
    TreeRunner::RunWithParameters(*this, person, scope, static_cast<std::int16_t>(choice->ActionTree),
                                  choice->Owner->StackObjectKey(), choice->Parameters);
    return true;
}

bool SimulationWorld::EnqueueInteractionAction(XPerson* person, const std::shared_ptr<ActionQueueSlot>& candidate,
                                               bool headContinuation) {
    const auto action = candidate->Copy();
    action->Sequence = ++actionQueueSequence_;
    if (headContinuation) {
        if ((action->Flags & 0x40) != 0) {
            const auto sourceRecord = ActiveImmediateAction && ActiveImmediatePerson == person
                                          ? ActiveImmediateAction
                                          : person->CurrentActionRecord;
            InheritActionRecordText(*action, sourceRecord.get());
        }
        return EnqueueHeadContinuation(person, action);
    }

    const int priority = action->Threshold;
    const int count = person->ActionQueueEnd - person->ActionQueueCurrent;
    if (count < 0 || count > 8) return false;

    int insertion = count;
    while (insertion > 0) {
        const auto& previous = person->ActionQueue[(person->ActionQueueCurrent + insertion - 1) & 7];
        if (previous->Threshold >= priority) break;
        insertion--;
    }

    if (insertion != count) {
        std::vector<std::shared_ptr<ActionQueueSlot>> retained;
        for (int index = 0; index < insertion; index++)
            retained.push_back(person->ActionQueue[(person->ActionQueueCurrent + index) & 7]);
        for (int index = insertion; index < count; index++)
            if (person->ActionQueue[(person->ActionQueueCurrent + index) & 7]->Owner)
                ActionQueueRemovalNotices.push_back({person->RequestKey(), index});

        person->ActionQueueCurrent = 0;
        person->ActionQueueEnd = 0;
        for (const auto& queued : retained) person->ActionQueue[person->ActionQueueEnd++] = queued;
    } else if (count == 8) {
        return false;
    }

    if ((action->Flags & 0x40) != 0 && ActiveImmediateAction && ActiveImmediatePerson == person) {
        InheritActionRecordText(*action, ActiveImmediateAction.get());
    }

    person->ActionQueue[person->ActionQueueEnd & 7] = action;
    person->ActionQueueEnd = person->ActionQueueEnd + 1;
    return true;
}

void SimulationWorld::InheritActionRecordText(ActionQueueSlot& destination, const ActionQueueSlot* source) {
    if (!source) return;
    auto text = source->ActionText;
    if (!text || text->empty()) {
        const auto table = EffectiveInteractions(source->Owner);
        if (const auto* interaction = FindInteraction(table, source->RawDword10))
            text = interaction->Name;
        else
            text = std::nullopt;
    }
    // The C# clears the flag on the source record.
    const_cast<ActionQueueSlot*>(source)->Flags &= ~0x80;
    if (text && !text->empty()) {
        destination.ActionText = text;
        destination.Flags |= 0x80;
    }
}

void SimulationWorld::StartFoundAction(XPerson* person, XObject* target, int key, int priority) {
    if (!person) throw Base::ArgumentNullException("person");
    if (!target) throw Base::ArgumentNullException("target");
    const auto table = EffectiveInteractions(target);
    const auto* interaction = FindInteraction(table, key);
    const auto action = std::make_shared<ActionQueueSlot>();
    action->RecordKind = 0;
    action->Person = person;
    action->Owner = target;
    action->Secondary = target;
    action->RawDword10 = key;
    action->Threshold = priority;
    action->ActionTree = interaction ? interaction->ActionTree : 0;
    action->Attenuation = interaction ? InteractionAttenuation(person, *interaction) : 0.0f;
    action->Flags = interaction && (interaction->Flags & 0x100) != 0 ? 1 : 0;
    action->Sequence = ++actionQueueSequence_;
    ApplyStartedInteractionAction(person, action);
}

bool SimulationWorld::EnqueueHeadContinuation(XPerson* person, const std::shared_ptr<ActionQueueSlot>& action) {
    const int count = person->ActionQueueEnd - person->ActionQueueCurrent;
    if (count < 0 || count > 8) return false;
    const int retainedCount = std::min(count, 7);
    std::vector<std::shared_ptr<ActionQueueSlot>> retained;
    for (int index = 0; index < retainedCount; index++)
        retained.push_back(person->ActionQueue[(person->ActionQueueCurrent + index) & 7]->Copy());

    for (auto& slot : person->ActionQueue) slot = ActionQueueSlot::EmptyRecord();
    person->ActionQueueCurrent = 0;
    person->ActionQueueEnd = 0;
    person->ActionQueue[person->ActionQueueEnd++] = action;
    for (const auto& queued : retained) person->ActionQueue[person->ActionQueueEnd++] = queued;
    return true;
}

bool SimulationWorld::RemoveQueuedActionsReferencing(XPerson* person, XObject* subject) {
    const int count = person->ActionQueueEnd - person->ActionQueueCurrent;
    if (count < 0 || count > 8) return false;

    std::vector<std::shared_ptr<ActionQueueSlot>> survivors;
    bool removedAny = false;
    for (int index = 0; index < count; index++) {
        const auto& action = person->ActionQueue[(person->ActionQueueCurrent + index) & 7];
        if (action->Owner == subject || action->Secondary == subject) {
            removedAny = true;
            if (action->Owner) ActionQueueRemovalNotices.push_back({person->RequestKey(), index});
        } else {
            survivors.push_back(action->Copy());
        }
    }

    if (!removedAny) return false;
    for (auto& slot : person->ActionQueue) slot = std::make_shared<ActionQueueSlot>();
    for (std::size_t index = 0; index < survivors.size(); index++) person->ActionQueue[index] = survivors[index];
    person->ActionQueueCurrent = 0;
    person->ActionQueueEnd = static_cast<int>(survivors.size());
    return true;
}

}  // namespace SimsEngine::Simulation
