#include "Base/FloatClass.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Number.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/FameTuning.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"

namespace SimsEngine::Simulation {

MultiTilePlacementCursorGroup::MultiTilePlacementCursorGroup(std::int16_t leadSourceId,
                                                             const std::vector<CursorMember>& members)
    : LeadSourceId(leadSourceId) {
    for (const auto& member : members) members_.Add(member.Source->Id, member);
}

bool MultiTilePlacementCursorGroup::HasError15Gate(XObject* member) const {
    const auto* cursor = members_.Find(member->Id);
    return cursor != nullptr && cursor->Error15Gate;
}

XObject* MultiTilePlacementCursorGroup::AssociatedObjectFor(XObject* member) const {
    const auto* cursor = members_.Find(member->Id);
    return cursor != nullptr ? cursor->AssociatedObject : nullptr;
}

std::shared_ptr<MultiTilePlacementCursorGroup> MultiTilePlacementCursorGroup::Create(
    XObject* requested, const std::vector<XObject*>& sourceMembers) {
    auto* lead = requested;
    if (requested->MultiTileMasterId != 0) {
        for (auto* member : sourceMembers) {
            if (member->Id != requested->MultiTileMasterId) continue;
            lead = member;
            break;
        }
    }
    std::vector<CursorMember> members;
    members.reserve(sourceMembers.size());
    for (auto* member : sourceMembers) {
        members.push_back({member, member->MultiTileMasterId, member->MultiTileMoveAssociatedObject,
                           member->RuntimeClass == Formats::ObjectClass::MultiTileObject});
    }
    return std::shared_ptr<MultiTilePlacementCursorGroup>(new MultiTilePlacementCursorGroup(lead->Id, members));
}

SimulationDialogRecord::SimulationDialogRecord(std::string token, XObject* owner, XObject* icon, std::uint8_t kind,
                                               std::string title, std::string message, std::optional<std::string> yes,
                                               std::optional<std::string> no, std::optional<std::string> cancel,
                                               bool blocking, bool awaitsResponse)
    : Token(std::move(token)), Owner(owner), Icon(icon), Kind(kind), Title(std::move(title)),
      Message(std::move(message)), Yes(std::move(yes)), No(std::move(no)), Cancel(std::move(cancel)),
      Blocking(blocking), AwaitsResponse(awaitsResponse) {}

void AssociatedPlacementHelper::RefreshAfterMove() {
    Value80 = 0;
    Value84 = 0;
    Value88 = 0;
    FlagD9 = true;
}

GenericSimsCallRecordTarget GenericSimsCallRecordTarget::FromFameTuning(const Formats::FameTuning& tuning) {
    GenericSimsCallRecordTarget result;
    result.FameStarThresholds = tuning.FameStarThresholds;
    result.FameSkillThresholds = tuning.FameSkillThresholds;
    result.FameFriendThresholds = tuning.FameFriendThresholds;
    return result;
}

std::shared_ptr<ObjectFootprintSlot> ObjectFootprintSlot::FromDefinition(const Formats::Slot& slot) {
    if (slot.Type != 0)
        throw Base::ArgumentException("Only type-0 SLOT entries build cXObject footprint slots.");
    auto height = slot.Z;
    auto heightCode = slot.Height != 0 ? slot.Height : slot.Ground;
    switch (heightCode) {
        case 0: heightCode = height == 0.0f ? 1 : 5; break;
        case 1: height = 0.0f; break;
        case 2: height = 2.5f; break;
        case 3:
        case 8: height = 4.0f; break;
        case 4: height = 4.05f; break;
        default: break;
    }

    auto result = std::make_shared<ObjectFootprintSlot>();
    result->X = slot.X;
    result->Y = slot.Y;
    result->Height = height;
    result->HeightCode = heightCode;
    result->Standing = slot.MaxSize != 0 ? slot.MaxSize : slot.Standing;
    result->Sitting = slot.Reserved14 != 0 ? slot.Reserved14 : slot.Sitting;
    return result;
}

XObject::XObject(std::int16_t id, std::vector<std::int16_t> definition, int attributes)
    : Id(id), Definition(std::move(definition)), Attributes(static_cast<std::size_t>(attributes)) {
    if (Definition.size() != DefinitionCount) throw Base::ArgumentException("A definition has 108 fields.");
}

std::vector<std::int16_t> XObject::CreateData() {
    std::vector<std::int16_t> data(DataCount);
    data[static_cast<int>(ObjectData::Room)] = -5;
    data[static_cast<int>(ObjectData::RotationNotches)] = 2;
    return data;
}

float XObject::PortalRouteCostAt(std::int16_t routeId) const {
    const auto* cost = routeId > 0 ? PortalRouteCosts.Find(routeId) : nullptr;
    return cost != nullptr ? *cost : UnallocatedPortalRouteCost;
}

void XObject::SetPortalRouteCost(std::int16_t routeId, float cost) {
    if (routeId <= 0) throw Base::ArgumentOutOfRangeException("routeId");
    for (int index = 1; index <= routeId; index++)
        PortalRouteCosts.TryAdd(static_cast<std::int16_t>(index), UninitializedPortalRouteCost);
    PortalRouteCosts.Set(routeId, cost);
}

void XObject::ResetAllocatedPortalRouteCosts() {
    for (auto& entry : PortalRouteCosts) entry.second = UninitializedPortalRouteCost;
}

bool XObject::HasNeighborSubobjectReference(const XObject* neighbor) const {
    return std::ranges::find(neighborSubobjectReferences_, neighbor) != neighborSubobjectReferences_.end();
}

bool XObject::AddNeighborSubobjectReference(XObject* neighbor) {
    if (HasNeighborSubobjectReference(neighbor)) return false;
    neighborSubobjectReferences_.push_back(neighbor);
    return true;
}

bool XObject::RemoveNeighborSubobjectReference(XObject* neighbor) {
    const auto found = std::ranges::find(neighborSubobjectReferences_, neighbor);
    if (found == neighborSubobjectReferences_.end()) return false;
    neighborSubobjectReferences_.erase(found);
    return true;
}

bool XObject::PrepareClockSpecialUpdate() {
    if ((Flags & 0x00010000u) == 0) return false;
    Flags &= ~0x00000100u;
    return true;
}

XObject* XObject::ObjectTableEntry(std::int16_t index) const {
    const auto& entries = ObjectTableEntries();
    return index > 0 && static_cast<std::size_t>(index) <= entries.size() ? entries[index - 1] : nullptr;
}

void XObject::SetObjectTableEntry(std::int16_t index, XObject* item) {
    if (index < 1) throw Base::ArgumentOutOfRangeException("index");
    auto& entries = ObjectTableEntries();
    while (entries.size() < static_cast<std::size_t>(index)) entries.push_back(nullptr);
    entries[index - 1] = item;
}

void XObject::SetInteractionExecutorFloat(int selector, float value) {
    InteractionExecutorFloats.Set(selector, value);
    if (auto* person = dynamic_cast<XPerson*>(this);
        person != nullptr && static_cast<std::uint32_t>(selector) < person->Motives.size())
        person->Motives[selector] = value;
}

void XObject::SetInteractionExecutorWord(int offset, std::int16_t value) {
    if (offset == 0x59c)
        InteractionBehaviorSavedWord = value;
    else
        InteractionExecutorWords.Set(offset, value);
    if (auto* person = dynamic_cast<XPerson*>(this)) {
        switch (offset) {
            case 0x62c: person->PersonData[80] = value; break;
            case 0x62e: person->PersonData[81] = value; break;
            case 0x630: person->PersonData[82] = value; break;
            default: break;
        }
    }
}

int AvatarAnimationEvent::MotionFrameToMilliseconds(int frame, int motionFrameCount, float durationMilliseconds) {
    return motionFrameCount > 0 && durationMilliseconds > 0.0f
               ? static_cast<int>(frame * (durationMilliseconds / motionFrameCount))
               : frame;
}

AvatarAnimationEvent AvatarAnimationEvent::FromMotionFrame(int frame, std::int16_t value, int motionFrameCount,
                                                           float durationMilliseconds) {
    return {MotionFrameToMilliseconds(frame, motionFrameCount, durationMilliseconds), value};
}

AvatarAnimationClip::AvatarAnimationClip(std::string name, int frameCount, std::vector<AvatarAnimationEvent> events,
                                         std::optional<std::vector<AvatarAnimationSoundEvent>> soundEvents,
                                         float standardDistance, Base::Vector3 standardOffset,
                                         RootMotionSamples standardRootMotionSamples, float durationMilliseconds,
                                         std::optional<AvatarAnimationMarker> locomotionMarkerOne,
                                         std::optional<AvatarAnimationMarker> locomotionMarkerTwo,
                                         std::shared_ptr<LazyRootMotion> lazyRootMotion)
    : Name(std::move(name)), FrameCount(frameCount), Events(std::move(events)), SoundEvents(std::move(soundEvents)),
      StandardDistance(standardDistance), DurationMilliseconds(durationMilliseconds),
      LocomotionMarkerOne(std::move(locomotionMarkerOne)), LocomotionMarkerTwo(std::move(locomotionMarkerTwo)),
      lazyRootMotion_(std::move(lazyRootMotion)), standardOffset_(standardOffset),
      standardRootMotionSamples_(std::move(standardRootMotionSamples)) {}

std::int64_t AvatarAnimationPlayback::nextPracticeStartOrder_ = 0;

namespace {

int SoundEventCount(const AvatarAnimationClip& clip) {
    return clip.SoundEvents ? static_cast<int>(clip.SoundEvents->size()) : 0;
}

}  // namespace

AvatarAnimationPlayback::AvatarAnimationPlayback(std::shared_ptr<const AvatarAnimationClip> clip, bool backwards,
                                                 bool loop, std::optional<int> startedAtMils)
    : Clip(std::move(clip)), Backwards(backwards), Loop(loop), LastPracticeApplyMils(startedAtMils) {
    PracticeStartOrder = std::atomic_ref(nextPracticeStartOrder_).fetch_add(1) + 1;
    PracticeScale = backwards ? -1.0f : 1.0f;
    Frame = backwards ? static_cast<float>(Clip->FrameCount) : 0.0f;
    EndReached = !loop && Clip->FrameCount <= 0;
    nextEventIndex_ = backwards ? static_cast<int>(Clip->Events.size()) - 1 : 0;
    nextSoundEventIndex_ = backwards ? SoundEventCount(*Clip) - 1 : 0;
}

void AvatarAnimationPlayback::FadePracticeWeight(int startMils, int endMils, float startWeight, float targetWeight) {
    practiceWeightFadeActive_ = true;
    practiceWeightFadeStartMils_ = startMils;
    practiceWeightFadeEndMils_ = endMils;
    practiceWeightFadeStart_ = startWeight;
    practiceWeightFadeTarget_ = targetWeight;
}

float AvatarAnimationPlayback::EvaluatePracticeWeight(int animatorMils, float subTickAlpha) const {
    if (!practiceWeightFadeActive_ || subTickAlpha <= 0.0f) return PracticeWeight;
    const int duration = practiceWeightFadeEndMils_ - practiceWeightFadeStartMils_;
    if (duration <= 0) return practiceWeightFadeTarget_;
    const float elapsed = (animatorMils - practiceWeightFadeStartMils_) + subTickAlpha * 42.0f;
    const float amount = std::clamp(elapsed / duration, 0.0f, 1.0f);
    return practiceWeightFadeStart_ + amount * (practiceWeightFadeTarget_ - practiceWeightFadeStart_);
}

void AvatarAnimationPlayback::ApplyPracticeWeightFade(int animatorMils) {
    if (!practiceWeightFadeActive_) return;
    const int elapsed = animatorMils - practiceWeightFadeStartMils_;
    const int duration = practiceWeightFadeEndMils_ - practiceWeightFadeStartMils_;
    if (duration <= 0 || elapsed > duration) {
        practiceWeightFadeActive_ = false;
        PracticeWeight = practiceWeightFadeTarget_;
        return;
    }
    auto amount = static_cast<float>(elapsed) / duration;
    amount = std::clamp(amount, 0.0f, 1.0f);
    PracticeWeight = practiceWeightFadeStart_ + amount * (practiceWeightFadeTarget_ - practiceWeightFadeStart_);
}

void AvatarAnimationPlayback::AdvanceRouteFrame(float targetFrame, bool queueSoundEvents) {
    const auto previousFrame = Frame;
    Frame = targetFrame;
    if (!queueSoundEvents || PracticeWeight <= 0.0f || Clip->FrameCount <= 0 || Clip->DurationMilliseconds <= 0.0f ||
        SoundEventCount(*Clip) == 0 || Backwards)
        return;

    const auto& sounds = *Clip->SoundEvents;
    const float msPerFrame = Clip->DurationMilliseconds / Clip->FrameCount;
    const auto queueRouteSoundEvents = [&](float throughTime) {
        while (nextSoundEventIndex_ < static_cast<int>(sounds.size())) {
            const auto& item = sounds[nextSoundEventIndex_];
            if (item.TimeMilliseconds > throughTime) break;
            nextSoundEventIndex_++;
            if (!item.PackId.empty() || item.Resource == "footstep" || item.Resource == "sound")
                SoundEventQueue.push_back(item);
        }
    };
    if (Loop && targetFrame + 1e-4f < previousFrame) {
        queueRouteSoundEvents(Clip->DurationMilliseconds);
        nextSoundEventIndex_ = 0;
        queueRouteSoundEvents(targetFrame * msPerFrame);
    } else {
        queueRouteSoundEvents(targetFrame * msPerFrame);
    }
}

AvatarAnimationPlaybackState AvatarAnimationPlayback::SaveState() const {
    AvatarAnimationPlaybackState state;
    state.Name = Clip->Name;
    state.FrameCount = Clip->FrameCount;
    state.Events = Clip->Events;
    state.SoundEvents = Clip->SoundEvents;
    state.StandardDistance = Clip->StandardDistance;
    const auto offset = Clip->StandardOffset();
    state.StandardOffset = {offset.X, offset.Y, offset.Z};
    if (const auto samples = Clip->StandardRootMotionSamples()) {
        auto& saved = state.StandardRootMotionSamples.emplace();
        saved.reserve(samples->size());
        for (const auto& sample : *samples) saved.push_back({sample.X, sample.Y, sample.Z});
    }
    state.DurationMilliseconds = Clip->DurationMilliseconds;
    state.Backwards = Backwards;
    state.Loop = Loop;
    state.Frame = Frame;
    state.EndReached = EndReached;
    state.RouteDriven = RouteDriven;
    state.EventsRun = EventsRun;
    state.NextEventIndex = nextEventIndex_;
    state.NextSoundEventIndex = nextSoundEventIndex_;
    state.EventQueue = EventQueue;
    state.SoundEventQueue = SoundEventQueue;
    state.Interruptible = Interruptible;
    state.PoolSwimExit = PoolSwimExit;
    state.PracticeStartOrder = PracticeStartOrder;
    state.PracticeWeight = PracticeWeight;
    state.PracticeWeightFadeActive = practiceWeightFadeActive_;
    if (practiceWeightFadeActive_) {
        state.PracticeWeightFadeStartMils = practiceWeightFadeStartMils_;
        state.PracticeWeightFadeEndMils = practiceWeightFadeEndMils_;
        state.PracticeWeightFadeStart = practiceWeightFadeStart_;
        state.PracticeWeightFadeTarget = practiceWeightFadeTarget_;
    }
    state.LocomotionMarkerOne = Clip->LocomotionMarkerOne;
    state.LocomotionMarkerTwo = Clip->LocomotionMarkerTwo;
    state.LastPracticeApplyMils = LastPracticeApplyMils;
    state.PracticeScale = PracticeScale;
    state.InterpolatePose = InterpolatePose;
    state.PracticePriority = PracticePriority;
    state.AllowUnblendedOverride = AllowUnblendedOverride;
    state.AnchorBone = AnchorBone;
    return state;
}

std::shared_ptr<AvatarAnimationPlayback> AvatarAnimationPlayback::RestoreState(
    const AvatarAnimationPlaybackState& state) {
    const bool badSample = state.StandardRootMotionSamples &&
                           std::ranges::any_of(*state.StandardRootMotionSamples,
                                               [](const auto& sample) { return sample.size() != 3; });
    const int soundCount = state.SoundEvents ? static_cast<int>(state.SoundEvents->size()) : 0;
    if (state.FrameCount < 0 || state.StandardOffset.size() != 3 || badSample || state.NextEventIndex < -1 ||
        state.NextEventIndex > static_cast<int>(state.Events.size()) || state.NextSoundEventIndex < -1 ||
        state.NextSoundEventIndex > soundCount || (state.PracticeScale && !Base::IsFinite(*state.PracticeScale)) ||
        (state.PracticeWeightFadeActive &&
         (!state.PracticeWeightFadeStartMils || !state.PracticeWeightFadeEndMils || !state.PracticeWeightFadeStart ||
          !state.PracticeWeightFadeTarget)))
        throw Base::InvalidDataException("Invalid saved avatar animation state.");

    RootMotionSamples samples;
    if (state.StandardRootMotionSamples) {
        std::vector<Base::Vector3> restored;
        restored.reserve(state.StandardRootMotionSamples->size());
        for (const auto& sample : *state.StandardRootMotionSamples) restored.push_back({sample[0], sample[1], sample[2]});
        samples = std::make_shared<const std::vector<Base::Vector3>>(std::move(restored));
    }
    auto clip = std::make_shared<const AvatarAnimationClip>(
        state.Name, state.FrameCount, state.Events, state.SoundEvents, state.StandardDistance,
        Base::Vector3{state.StandardOffset[0], state.StandardOffset[1], state.StandardOffset[2]}, samples,
        state.DurationMilliseconds, state.LocomotionMarkerOne, state.LocomotionMarkerTwo);
    auto result = std::make_shared<AvatarAnimationPlayback>(std::move(clip), state.Backwards, state.Loop,
                                                            state.LastPracticeApplyMils);
    result->Frame = state.Frame;
    result->InterpolatePose = state.InterpolatePose;
    result->PracticeScale = state.PracticeScale.value_or(state.Backwards ? -1.0f : 1.0f);
    result->EndReached = state.EndReached || (!state.Loop && state.FrameCount <= 0);
    result->RouteDriven = state.RouteDriven;
    result->Interruptible = state.Interruptible;
    result->PoolSwimExit = state.PoolSwimExit;
    result->PracticeWeight = state.PracticeWeight;
    result->practiceWeightFadeActive_ = state.PracticeWeightFadeActive;
    result->practiceWeightFadeStartMils_ = state.PracticeWeightFadeStartMils.value_or(0);
    result->practiceWeightFadeEndMils_ = state.PracticeWeightFadeEndMils.value_or(0);
    result->practiceWeightFadeStart_ = state.PracticeWeightFadeStart.value_or(state.PracticeWeight);
    result->practiceWeightFadeTarget_ = state.PracticeWeightFadeTarget.value_or(state.PracticeWeight);
    result->PracticePriority = state.PracticePriority;
    result->AllowUnblendedOverride = state.AllowUnblendedOverride;
    result->AnchorBone = state.AnchorBone;
    result->EventsRun = state.EventsRun;
    result->nextEventIndex_ = state.NextEventIndex;
    result->nextSoundEventIndex_ = state.NextSoundEventIndex;
    if (state.PracticeStartOrder > 0) {
        result->PracticeStartOrder = state.PracticeStartOrder;
        AdvancePracticeOrder(state.PracticeStartOrder);
    }
    result->EventQueue.insert(result->EventQueue.end(), state.EventQueue.begin(), state.EventQueue.end());
    result->SoundEventQueue.insert(result->SoundEventQueue.end(), state.SoundEventQueue.begin(),
                                   state.SoundEventQueue.end());
    return result;
}

void AvatarAnimationPlayback::AdvancePracticeOrder(std::int64_t value) {
    std::atomic_ref next(nextPracticeStartOrder_);
    auto current = next.load();
    while (current < value) {
        if (next.compare_exchange_strong(current, value)) return;
    }
}

void AvatarAnimationPlayback::Tick(bool deliverAnimationEvents, std::optional<int> animatorMils) {
    if (animatorMils) ApplyPracticeWeightFade(*animatorMils);
    const int elapsedMils =
        animatorMils && LastPracticeApplyMils ? *animatorMils - *LastPracticeApplyMils : 42;
    if (Clip->FrameCount > 0) {
        const float poseDuration = Clip->DurationMilliseconds > 0.0f ? Clip->DurationMilliseconds
                                                                     : Clip->FrameCount * (1000.0f / 30.0f);
        const float scale = std::fabs(PracticeScale);
        const float frameInterval =
            scale > 0.0f ? poseDuration / (Clip->FrameCount * scale) : std::numeric_limits<float>::infinity();
        InterpolatePose = frameInterval + frameInterval > elapsedMils;
    } else {
        InterpolatePose = false;
    }
    if (animatorMils) LastPracticeApplyMils = *animatorMils;
    if (Clip->FrameCount <= 0) {
        if (!Loop) EndReached = true;
        return;
    }
    if (RouteDriven || EndReached) return;
    const float duration = Clip->DurationMilliseconds;
    const bool backwards = PracticeScale < 0.0f;
    const float practiceScale = std::fabs(PracticeScale);
    const float frameStep = duration > 0.0f ? Clip->FrameCount * (elapsedMils / duration) * practiceScale
                                            : 1.2f * (elapsedMils / 42.0f) * practiceScale;
    const auto previousFrame = Frame;
    Frame += backwards ? -frameStep : frameStep;
    if (!Loop) {
        Frame = std::clamp(Frame, 0.0f, static_cast<float>(Clip->FrameCount));
        EndReached = backwards ? Frame <= 0.0f : Frame >= Clip->FrameCount;
    }

    const auto queueForwardEventsThrough = [&](float throughTime) {
        while (nextSoundEventIndex_ < SoundEventCount(*Clip)) {
            const auto& item = (*Clip->SoundEvents)[nextSoundEventIndex_];
            if (item.TimeMilliseconds > throughTime) break;
            nextSoundEventIndex_++;
            SoundEventQueue.push_back(item);
        }
        while (nextEventIndex_ < static_cast<int>(Clip->Events.size())) {
            const auto& item = Clip->Events.at(static_cast<std::size_t>(nextEventIndex_));
            if (item.TimeMilliseconds > throughTime) break;
            nextEventIndex_++;
            if (deliverAnimationEvents) EventQueue.push_back(item.Value);
        }
    };
    const auto queueBackwardEventsThrough = [&](float throughTime) {
        while (nextSoundEventIndex_ >= 0) {
            if (nextSoundEventIndex_ >= SoundEventCount(*Clip))
                throw Base::ArgumentOutOfRangeException("Sound event index is out of range.");
            const auto& item = (*Clip->SoundEvents)[nextSoundEventIndex_];
            if (item.TimeMilliseconds < throughTime) break;
            nextSoundEventIndex_--;
            SoundEventQueue.push_back(item);
        }
        while (nextEventIndex_ >= 0) {
            const auto& item = Clip->Events.at(static_cast<std::size_t>(nextEventIndex_));
            if (item.TimeMilliseconds < throughTime) break;
            nextEventIndex_--;
            if (deliverAnimationEvents) EventQueue.push_back(item.Value);
        }
    };

    const float time = duration > 0.0f ? Frame * (duration / Clip->FrameCount) : Frame * (1000.0f / 30.0f);
    bool processedLoopBoundary = false;
    if (PracticeWeight > 0.0f && Loop && duration > 0.0f && frameStep > 0.0f &&
        (backwards ? Frame < 0.0f : Frame > Clip->FrameCount)) {
        float remainingMilliseconds = frameStep * (duration / Clip->FrameCount);
        float currentTime = previousFrame * (duration / Clip->FrameCount);
        if (!backwards) {
            while (remainingMilliseconds > 0.0f) {
                const float endTime = std::min(duration, currentTime + remainingMilliseconds);
                queueForwardEventsThrough(endTime);
                remainingMilliseconds -= endTime - currentTime;
                if (endTime < duration || remainingMilliseconds <= 0.0f) break;
                nextEventIndex_ = 0;
                nextSoundEventIndex_ = 0;
                currentTime = 0.0f;
            }
        } else {
            while (remainingMilliseconds > 0.0f) {
                const float startTime = std::max(0.0f, currentTime - remainingMilliseconds);
                queueBackwardEventsThrough(startTime);
                remainingMilliseconds -= currentTime - startTime;
                if (startTime > 0.0f || remainingMilliseconds <= 0.0f) break;
                nextEventIndex_ = static_cast<int>(Clip->Events.size()) - 1;
                nextSoundEventIndex_ = SoundEventCount(*Clip) - 1;
                currentTime = duration;
            }
        }
        processedLoopBoundary = true;
    } else if (PracticeWeight > 0.0f && backwards) {
        queueBackwardEventsThrough(time);
    } else if (PracticeWeight > 0.0f) {
        queueForwardEventsThrough(time);
    }

    if (Frame > Clip->FrameCount || Frame < 0) {
        if (Loop) {
            Frame = std::fmod(Frame, static_cast<float>(Clip->FrameCount));
            if (Frame < 0) Frame += Clip->FrameCount;
            if (!processedLoopBoundary) {
                nextEventIndex_ = backwards ? static_cast<int>(Clip->Events.size()) - 1 : 0;
                nextSoundEventIndex_ = backwards ? SoundEventCount(*Clip) - 1 : 0;
            }
        } else {
            EndReached = true;
        }
    }
}

std::optional<std::int16_t> AvatarAnimationPlayback::TakeMissingExpectedEvent(std::int8_t expectedCount,
                                                                              std::optional<bool> backwardsOverride) {
    if (EventsRun >= expectedCount) return std::nullopt;
    const bool backwards = backwardsOverride.value_or(Backwards);
    const int expected = backwards ? expectedCount - EventsRun - 1 : EventsRun;
    EventsRun++;
    return static_cast<std::int16_t>(expected);
}

bool AvatarAnimationPlayback::TryConsumeExpectedEvent(std::int16_t value, std::int8_t expectedCount,
                                                      std::int16_t& expectedValue,
                                                      std::optional<bool> backwardsOverride) {
    constexpr std::int16_t substituteEventThreshold = 100;
    expectedValue = value;
    if (value >= substituteEventThreshold) return true;
    const bool backwards = backwardsOverride.value_or(Backwards);
    const int expected = backwards ? expectedCount - EventsRun - 1 : EventsRun;
    if (expected < 0 || expected >= expectedCount || value != expected) return false;
    expectedValue = static_cast<std::int16_t>(expected);
    EventsRun++;
    return true;
}

XPerson::XPerson(std::int16_t id, std::vector<std::int16_t> definition, int attributes)
    : XObject(id, std::move(definition), attributes) {
    for (auto& slot : ActionQueue) slot = std::make_shared<ActionQueueSlot>();
}

std::int16_t XPerson::SelectionWord5CC() const { return (*this)[Simulation::PersonData::PersonType]; }
void XPerson::SetSelectionWord5CC(std::int16_t value) { (*this)[Simulation::PersonData::PersonType] = value; }
std::int16_t XPerson::SelectionWord606() const { return (*this)[Simulation::PersonData::FamilyNumber]; }
void XPerson::SetSelectionWord606(std::int16_t value) { (*this)[Simulation::PersonData::FamilyNumber] = value; }

bool XPerson::TryBeginObjectReferenceNotification() {
    if ((Flags & 0x00000800u) != 0) return false;
    Flags |= 0x00000800u;
    return true;
}

void XPerson::InvalidateRuntimeObjectReferences(XObject* subject) {
    if (subject->Definition[static_cast<int>(Formats::ObjdField::Type)] != PersonType) return;
    for (const auto& entry : RuntimeObjectReferences) {
        if (entry->Target != subject) continue;
        entry->State84 = 1;
        entry->Target = nullptr;
        entry->RawWord90 = 0;
    }
}

void XPerson::SetAnimatorDisplacements(float x, float y, float direction) {
    AnimatorDisplacementX = x;
    AnimatorDisplacementY = y;
    AnimatorDisplacementDirection = direction;
}

std::vector<std::shared_ptr<AvatarAnimationPlayback>> XPerson::GetAnimationPracticeApplicationOrder() const {
    struct Entry {
        std::shared_ptr<AvatarAnimationPlayback> Playback;
        int Priority;
        std::int64_t StartOrder;
    };
    std::vector<Entry> entries;
    entries.reserve(4);
    const auto add = [&entries](const std::shared_ptr<AvatarAnimationPlayback>& playback, int priority) {
        if (playback) entries.push_back({playback, priority, playback->PracticeStartOrder});
    };
    add(BackgroundAnimationPlayback, -10);
    if (AnimationPlayback) add(AnimationPlayback, AnimationPlayback->PracticePriority);
    if (LastAnimationPlayback) add(LastAnimationPlayback, LastAnimationPlayback->PracticePriority);
    add(CarryAnimationPlayback, 10);
    std::ranges::stable_sort(entries, [](const Entry& left, const Entry& right) {
        return left.Priority != right.Priority ? left.Priority < right.Priority : left.StartOrder < right.StartOrder;
    });
    std::vector<std::shared_ptr<AvatarAnimationPlayback>> result;
    result.reserve(entries.size());
    for (auto& entry : entries) result.push_back(std::move(entry.Playback));
    return result;
}

bool XPerson::TryDequeueAnimationEvent(std::int16_t& value) {
    if (!PendingAnimationEvents.empty()) {
        value = PendingAnimationEvents.front();
        PendingAnimationEvents.erase(PendingAnimationEvents.begin());
        return true;
    }
    if (AnimationPlayback && !AnimationPlayback->EventQueue.empty()) {
        value = AnimationPlayback->EventQueue.front();
        AnimationPlayback->EventQueue.erase(AnimationPlayback->EventQueue.begin());
        return true;
    }
    value = 0;
    return false;
}

void XPerson::ApplyMotiveChanges() {
    for (const auto& change : MotiveChanges) {
        const auto index = static_cast<int>(change.Motive);
        if (static_cast<std::uint32_t>(index) >= Motives.size()) continue;
        auto current = Motives[index];
        if (change.Rate >= 0.0f) {
            if (current < change.Target) {
                current += change.Rate;
                if (change.Target < current) current = change.Target;
            }
        } else if (change.Target < current) {
            current += change.Rate;
            if (current < change.Target) current = change.Target;
        }
        Motives[index] = current;
    }
}

void XPerson::DressAccessory(const std::string& appearance, const std::string& texture) {
    const std::string suit{Base::Trim(appearance)};
    const std::string suitTexture{Base::Trim(texture)};
    if (suit.empty() || Base::EqualsOrdinalIgnoreCase(suit, "NONE")) return;
    UndressAccessory(suit);
    TransientExtraParts.emplace_back(suit, suitTexture);
    if (SavedCharacter) SavedCharacter->ExtraParts.emplace_back(suit, suitTexture);
    if (PresentationCharacter) PresentationCharacter->ExtraParts.emplace_back(suit, suitTexture);
}

void XPerson::UndressAccessory(const std::string& appearance) {
    const auto key = NormalizeAccessorySuitName(appearance);
    if (key.empty()) return;
    const auto matches = [&key](const auto& part) {
        return Base::EqualsOrdinalIgnoreCase(NormalizeAccessorySuitName(part.first), key);
    };
    std::erase_if(TransientExtraParts, matches);
    if (SavedCharacter) std::erase_if(SavedCharacter->ExtraParts, matches);
    if (PresentationCharacter) std::erase_if(PresentationCharacter->ExtraParts, matches);
}

void XPerson::ClearExtraParts() {
    TransientExtraParts.clear();
    if (SavedCharacter) SavedCharacter->ExtraParts.clear();
    if (PresentationCharacter) PresentationCharacter->ExtraParts.clear();
}

std::string XPerson::NormalizeAccessorySuitName(const std::string& name) {
    auto trimmed = Base::Trim(name);
    for (const std::string_view suffix : {".cmx.bcf", ".apr", ".bcf", ".cmx"}) {
        if (trimmed.size() >= suffix.size() &&
            Base::EqualsOrdinalIgnoreCase(trimmed.substr(trimmed.size() - suffix.size()), suffix)) {
            trimmed.remove_suffix(suffix.size());
            break;
        }
    }
    return std::string{trimmed};
}

void XPerson::RestoreMotiveChanges(const std::vector<Formats::PersonValueEntry>& entries) {
    MotiveChanges.clear();
    for (const auto& entry : entries)
        MotiveChanges.push_back({static_cast<Motive>(entry.Value), entry.First, entry.Second});
}

std::vector<Formats::PersonValueEntry> XPerson::WriteMotiveChanges() const {
    std::vector<Formats::PersonValueEntry> result;
    result.reserve(MotiveChanges.size());
    for (const auto& change : MotiveChanges)
        result.push_back({static_cast<int>(change.Motive), change.Rate, change.Target});
    return result;
}

int XPerson::GenericSimsCall02GateWordA84() const { return CurrentActionRecord ? CurrentActionRecord->Sequence : 0; }

void XPerson::SetGenericSimsCall02GateWordA84(int value) {
    if (!CurrentActionRecord) CurrentActionRecord = std::make_shared<ActionQueueSlot>();
    CurrentActionRecord->Sequence = value;
}

void XPerson::RestoreActionState(const Formats::PersonState& state, SimulationWorld& world) {
    CurrentActionRecord = ActionQueueSlot::FromSaved(state.First, world);
    PreviousActionRecord = ActionQueueSlot::FromSaved(state.Second, world);
    world.RestoreActionSequence(state.First.Id);
    world.RestoreActionSequence(state.Second.Id);
    ActionQueueCurrent = ActionQueueEnd = 0;
    for (const auto& action : state.Actions) {
        world.RestoreActionSequence(action.Id);
        if (ActionQueueEnd < static_cast<int>(ActionQueue.size()))
            ActionQueue[ActionQueueEnd++] = ActionQueueSlot::FromSaved(action, world);
    }
    GenericSimsCall02ObjectA54 = CurrentActionRecord->Secondary;
    SetGenericSimsCall02GateWordA84(CurrentActionRecord->Sequence);
}

std::vector<Formats::PersonAction> XPerson::WriteActionQueue() const {
    const int count = ActionQueueEnd - ActionQueueCurrent;
    if (count < 0 || count > 8)
        throw Base::InvalidDataException("Person " + std::to_string(Id) + ": invalid action queue count " +
                                         std::to_string(count) + ".");
    std::vector<Formats::PersonAction> result;
    result.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; index++)
        result.push_back(ActionQueue[(ActionQueueCurrent + index) & 7]->ToSaved());
    return result;
}

void XPerson::RefreshFootprintBounds() {
    FootprintBounds = FootprintBoundsAt(Position);
    FootprintBoundsDirection = (*this)[ObjectData::Direction];
}

FootprintBounds XPerson::FootprintBoundsAt(ObjectPosition position) const {
    const int span = (FootprintFlags614() & 1) != 0 || (FootprintFlags634() & 1) != 0 ? 0 : 6;
    const int half = span / 2;
    const auto mask = TypeRecord ? TypeRecord->FootprintMask
                                 : static_cast<std::uint16_t>(
                                       Definition[static_cast<int>(Formats::ObjdField::FootprintMask)]);
    const auto extent = [](std::uint16_t value, int index) { return (value >> (index * 4)) & 0xf; };
    std::array<int, 4> extents{extent(mask, 0), extent(mask, 1), extent(mask, 2), extent(mask, 3)};
    const auto extension = (*this)[Simulation::PersonData::FootprintExtension];
    if (extension != 0 && ((*this)[ObjectData::Direction] & 1) == 0)
        for (int index = 0; index < 4; index++)
            extents[index] -= extent(static_cast<std::uint16_t>(extension), index);
    const int rotation = (8 - (*this)[ObjectData::Direction]) / 2;
    const auto at = [&extents](int index) { return extents.at(static_cast<std::size_t>(index)); };
    return {position.X + half - at((rotation + 1) % 4), position.Y + half - at((rotation + 2) % 4),
            position.X - half + at((rotation + 3) % 4), position.Y - half + at(rotation % 4)};
}

void XPerson::ApplyStartedActionState(const ActionQueueSlot& action, std::optional<int> replacementSequence) {
    // `action` may be the current record itself, which the assignments below replace.
    const auto started = action.Copy();
    if (CurrentActionRecord && CurrentActionRecord->Owner != nullptr) {
        PreviousActionRecord = CurrentActionRecord->Copy();
        PreviousActionRecord->Flags =
            (PreviousActionRecord->Flags & ~0x20) | (ActionFlagByte20 != 0 ? 0x20 : 0);
    }
    CurrentActionRecord = started;
    if (CurrentActionRecord->Owner != nullptr) {
        SetCurrentActionWord5D8(0);
        SetCurrentActionWord5DA(0);
        if (GenericSimsCall02GateWordA84() == 0 && replacementSequence)
            CurrentActionRecord->Sequence = *replacementSequence;
    }
    GenericSimsCall02ObjectA54 = CurrentActionRecord->Secondary;
    SetActivePriority(static_cast<std::int16_t>(started->Threshold));
    MotiveChanges.clear();
    if ((*this)[Simulation::PersonData::FootprintExtension] != 0) {
        (*this)[Simulation::PersonData::FootprintExtension] = 0;
        RefreshFootprintBounds();
    }
    (*this)[Simulation::PersonData::RouteFootprintMask] = 0;
    (*this)[Simulation::PersonData::NonInterruptible] = 0;
}

void XPerson::SetCurrentActionSecondaryReference(XObject* value) {
    GenericSimsCall02ObjectA54 = value;
    if (CurrentActionRecord) CurrentActionRecord->Secondary = value;
}

std::shared_ptr<RoutingSlotRequest> RoutingSlotRequest::FromDefinition(const Formats::Slot& slot) {
    if (slot.Type != 3) throw Base::ArgumentException("Only type-3 SLOT entries build routing slots.");
    auto result = std::make_shared<RoutingSlotRequest>();
    result->X = slot.X;
    result->Y = slot.Y;
    result->Z = slot.Z;
    result->Standing = slot.Standing;
    result->Sitting = slot.Sitting;
    result->Ground = slot.Ground;
    result->Flags = slot.Flags;
    result->SnapTargetSlot = slot.SnapTargetSlot;
    result->MinProximity = slot.MinProximity;
    result->MaxProximity = slot.MaxProximity;
    result->OptimalProximity = slot.OptimalProximity;
    result->Gradient = slot.Gradient;
    result->Facing = slot.Facing;
    result->Resolution = slot.Resolution;
    return result;
}

void ObjectRuntimeSlot::SetRendererSprite(std::int16_t spriteId, int frameCount, bool backwards,
                                          std::int16_t balloonSpriteId, std::int16_t labelSpriteId, bool flag) {
    SelectorTypeKey.reset();
    WriteWord(0x14, spriteId);
    WriteWord(0x18, 0);
    WriteWord(0x1c, frameCount);
    WriteWord(0x20, backwards ? frameCount - 1 : 0);
    WriteWord(0x24, backwards ? -1 : 1);
    WriteWord(0x2c, balloonSpriteId);
    WriteWord(0x30, labelSpriteId);
    WriteWord(0x38, flag ? 1 : 0);
}

void ObjectRuntimeSlot::SetSelectorSprite(int typeKey) {
    SelectorTypeKey = typeKey;
    WriteWord(0x14, -1);
    WriteWord(0x18, 0);
    WriteWord(0x1c, 1);
    WriteWord(0x20, 0);
    WriteWord(0x24, 1);
}

void ObjectRuntimeSlot::ActivateForTicks(int ticks) {
    WriteWord(0x28, 0);
    WriteWord(0x10, ticks);
}

void ObjectRuntimeSlot::ActivateForLoops(int loops) {
    WriteWord(0x28, 0);
    WriteWord(0x10, loops * ReadWord(0x1c) * 12);
}

std::shared_ptr<ObjectRuntimeSlot> ObjectRuntimeSlot::FromObjectSlot(const Formats::Slot& slot, int slotTableIndex) {
    if (slot.Type != 1) throw Base::ArgumentException("Only type-1 SLOT entries initialize this runtime vector.");
    if (slotTableIndex < 0) throw Base::ArgumentOutOfRangeException("slotTableIndex");
    auto runtime = std::make_shared<ObjectRuntimeSlot>();
    runtime->WriteWord(0x00, Base::BinaryPrimitives::SingleToInt32Bits(slot.X));
    runtime->WriteWord(0x04, Base::BinaryPrimitives::SingleToInt32Bits(slot.Y));
    runtime->WriteWord(0x08, Base::BinaryPrimitives::SingleToInt32Bits(slot.Z));
    runtime->WriteWord(0x0c, slotTableIndex + 1);
    return runtime;
}

bool ObjectRuntimeSlot::Tick() {
    if (ReadWord(0x10) > 0) WriteWord(0x10, ReadWord(0x10) - 1);
    if (ReadWord(0x10) == 0) return false;

    const int phase = ReadWord(0x28) + 1;
    WriteWord(0x28, phase);
    if (phase != 12) return false;

    const int interval = ReadWord(0x1c);
    int progress = ReadWord(0x20) + ReadWord(0x24);
    while (progress < 0) progress += interval;
    // .NET throws on a zero divisor.
    if (interval == 0) throw Base::Exception("Attempted to divide by zero.");
    WriteWord(0x20, progress % interval);
    WriteWord(0x28, 0);
    return true;
}

int ObjectRuntimeSlot::WordIndex(int byteOffset) {
    if ((byteOffset & 3) != 0 || static_cast<std::uint32_t>(byteOffset) >= 0x3c)
        throw Base::ArgumentOutOfRangeException("Runtime-slot offsets must be aligned dwords within 0x00..0x38.");
    return byteOffset / 4;
}

std::shared_ptr<ActionQueueSlot> ActionQueueSlot::FromSaved(const Formats::PersonAction& action,
                                                            SimulationWorld& world) {
    auto result = std::make_shared<ActionQueueSlot>();
    result->RecordKind = action.Value0x00;
    result->Sequence = action.Id;
    result->Person = dynamic_cast<XPerson*>(world.ObjectById(action.Person));
    result->Owner = world.ObjectById(action.Object0x08);
    result->Secondary = world.ObjectById(action.Object0x0C);
    result->RawDword10 = action.Value0x10;
    result->Parameters = action.Values0x14;
    result->Threshold = action.Value0x1C;
    result->ActionTree = static_cast<std::uint16_t>(action.Value0x20);
    result->Attenuation = action.Value0x24;
    result->Flags = action.Flags;
    return result;
}

Formats::PersonAction ActionQueueSlot::ToSaved() const {
    const auto key = [](const XObject* object) -> std::int16_t { return object ? object->RequestKey() : 0; };
    return {RecordKind,
            Sequence,
            key(Person),
            key(Owner),
            key(Secondary),
            RawDword10,
            Parameters,
            Threshold,
            static_cast<std::int16_t>(ActionTree),
            Attenuation,
            Flags};
}

std::shared_ptr<ActionQueueSlot> ActionQueueSlot::EmptyRecord() {
    auto result = std::make_shared<ActionQueueSlot>();
    result->RawDword10 = -1;
    return result;
}

std::shared_ptr<ActionQueueSlot> ActionQueueSlot::Copy() const { return std::make_shared<ActionQueueSlot>(*this); }

float ISimulationAutonomyHost::ScoreAutonomy(XPerson*, XObject*, std::int16_t, const std::string&, float score) {
    return score;
}

bool ISimulationAutonomyHost::DirectsAutonomy(XPerson*) { return false; }

std::optional<int> ISimulationAutonomyHost::SelectAutonomyCandidate(const AutonomySelectionContext&,
                                                                    const std::vector<AutonomyCandidateSnapshot>&) {
    return std::nullopt;
}

std::shared_ptr<SimulationDialogRecord> ISimulationHost::DialogRecordFor(SimulationWorld& world, XObject* owner) {
    return world.DialogRecord(owner);
}

std::shared_ptr<SimulationDialogRecord> ISimulationHost::CreateDialogRecord(
    SimulationWorld& world, XObject* owner, XObject* icon, const std::string& title, const std::string& message,
    const std::optional<std::string>& yes, const std::optional<std::string>& no,
    const std::optional<std::string>& cancel, std::uint8_t kind, bool blocking, bool awaitsResponse) {
    return world.CreateMessageDialog(owner, icon, title, message, yes, no, cancel, kind, blocking, awaitsResponse);
}

void ISimulationHost::CompleteDialogRecord(SimulationWorld& world,
                                           const std::shared_ptr<SimulationDialogRecord>& record) {
    world.CompleteDialogRecord(record);
}

bool ISimulationHost::HasVisibleDialog(SimulationWorld& world) { return world.HasVisibleDialog(); }

FoundAction FoundAction::FromTtab(const Formats::Interaction& interaction) {
    return {interaction.TtaIndex, static_cast<std::int16_t>(interaction.ActionTree)};
}

SimulationNoticeListener::SimulationNoticeListener(std::function<bool(int, int)> callback)
    : Callback(std::move(callback)) {
    if (!Callback) throw Base::ArgumentNullException("callback");
}

}  // namespace SimsEngine::Simulation
