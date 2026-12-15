#include "SimsEngine/Simulation/ReachOps.hpp"

#include <cmath>
#include <limits>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

namespace {

std::int16_t CheckedSlot(int flag) {
    if (flag + 1 < std::numeric_limits<std::int16_t>::min() || flag + 1 > std::numeric_limits<std::int16_t>::max())
        throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<std::int16_t>(flag + 1);
}

}  // namespace

HolderValue HostReachOps::GrabHolder(XObject* target) { return host_->GrabHolder(target); }
float HostReachOps::SlotPosition(XObject* /*holder*/, int slot) { return host_->SlotPosition(slot); }
int HostReachOps::SlotCount(XObject* item) { return static_cast<int>(item->Slots.size()); }
bool HostReachOps::NextAvatarEvent(XPerson* me, int& code) { return host_->NextAvatarEvent(me, code); }
bool HostReachOps::ReachAnimationDone(XPerson* me) { return host_->ReachAnimationDone(me); }
void HostReachOps::FinishReach(XPerson* me) { host_->FinishReach(me); }
bool HostReachOps::StartReachAnimation(XPerson* me, float position) { return host_->StartReachAnimation(me, position); }
bool HostReachOps::CanGrab(XObject* item, ObjectPosition at, XObject* who, int flag) {
    return host_->CanGrab(item, at, who, flag);
}
void HostReachOps::Grab(XObject* item, ObjectPosition at, XObject* who, int flag) { host_->Grab(item, at, who, flag); }
bool HostReachOps::CanPlace(XObject* target, ObjectPosition at, XObject* who, int flag) {
    return host_->CanPlace(target, at, who, flag);
}
void HostReachOps::Place(XObject* target, ObjectPosition at, XObject* who, int flag) {
    host_->Place(target, at, who, flag);
}

const float ReachOps::SlotFactor = static_cast<float>(1.0 / (std::sqrt(6.0) + std::sqrt(6.0)));

HolderValue ReachOps::GrabHolder(XObject* target) { return world_->PlacementSpec(target); }

float ReachOps::SlotPosition(XObject* holder, int slot) { return world_->SlotHeight(holder, slot) * SlotFactor; }

int ReachOps::SlotCount(XObject* item) { return static_cast<int>(item->FootprintSlots.size()); }

bool ReachOps::NextAvatarEvent(XPerson* me, int& code) {
    code = -1;
    std::int16_t value = 0;
    if (!me->TryDequeueAnimationEvent(value)) return false;
    code = value;
    return true;
}

bool ReachOps::ReachAnimationDone(XPerson* me) { return !me->AnimationPlayback || me->AnimationPlayback->EndReached; }

void ReachOps::FinishReach(XPerson* me) { world_->StopReachAnimation(me); }

bool ReachOps::StartReachAnimation(XPerson* me, float position) {
    if (me->AnimatorBodyStringMode >= 2 || ((*me)[PersonData::Gender] & 6) != 0) return false;
    const int index = ReachIndex(position, (*me)[PersonData::Sitting] == 1);
    if (index == -1) return false;
    const bool child = (*me)[PersonData::PersonAge] <= 17;
    const auto* clip = world_->ReachAvatarAnimationTable.Find(ReachAnimationKey{child, index});
    if (!clip) return false;
    world_->BeginPrimaryAnimation(
        me, std::make_shared<AvatarAnimationPlayback>(*clip, false, false, me->AnimatorMilliseconds));
    me->AnimatorControlState = 0;
    return true;
}

int ReachOps::ReachIndex(float position, bool sitting) {
    int index;
    if (position < 0.0f)
        index = 9;
    else if (position < 0.75f)
        index = 1;
    else if (position < 2.0f)
        index = 3;
    else if (position < 2.6666667f)
        index = 5;
    else if (position < 4.0f)
        index = 7;
    else
        return -1;
    return sitting ? index + 1 : index;
}

bool ReachOps::CanGrab(XObject* item, ObjectPosition at, XObject* who, int flag) {
    return world_->CanPlaceRelativeObject(item, at, who, flag);
}

void ReachOps::Grab(XObject* item, ObjectPosition at, XObject* who, int flag) {
    world_->PlaceObject(item, at, stack_, who, CheckedSlot(flag));
}

bool ReachOps::CanPlace(XObject* target, ObjectPosition at, XObject* who, int flag) {
    return world_->CanPlaceRelativeObject(target, at, who, flag);
}

void ReachOps::Place(XObject* target, ObjectPosition at, XObject* who, int flag) {
    world_->PlaceObject(target, at, stack_, who, CheckedSlot(flag));
}

}  // namespace SimsEngine::Simulation
