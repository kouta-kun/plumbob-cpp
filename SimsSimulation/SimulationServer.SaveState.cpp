#include "Base/FloatClass.hpp"
#include "SimsSimulation/SimulationServer.SaveState.hpp"

#include <bit>
#include <cmath>
#include <limits>

#include "Base/Exceptions.hpp"

namespace SimsSimulation {
namespace {

using Base::Json;
using namespace SimsEngine::Simulation;

// One member list serves both directions: a Writer appends members in this order, a Reader takes the ones
// present and leaves the rest at their defaults.
struct Writer {
    static constexpr bool Reading = false;
    Json object = Json::Object();
    template <typename T>
    void operator()(const char* name, T& value);
};

struct Reader {
    static constexpr bool Reading = true;
    const Json& object;
    template <typename T>
    void operator()(const char* name, T& value);
};

template <typename A> void Describe(A& a, RouteWaypointState& v) {
    a("tileX", v.TileX); a("tileY", v.TileY); a("x", v.X); a("y", v.Y);
    a("cellCenterX", v.CellCenterX); a("cellCenterY", v.CellCenterY); a("isDestination", v.IsDestination);
}
template <typename A> void Describe(A& a, ObjectPosition& v) { a("x", v.X); a("y", v.Y); a("height", v.Height); }
template <typename A> void Describe(A& a, RoutingSlotRequest& v) {
    a("x", v.X); a("y", v.Y); a("z", v.Z); a("standing", v.Standing); a("sitting", v.Sitting); a("ground", v.Ground);
    a("flags", v.Flags); a("checkCandidateFootprintAgainstWall", v.CheckCandidateFootprintAgainstWall);
    a("snapTargetSlot", v.SnapTargetSlot); a("minProximity", v.MinProximity); a("maxProximity", v.MaxProximity);
    a("optimalProximity", v.OptimalProximity); a("gradient", v.Gradient); a("facing", v.Facing);
    a("resolution", v.Resolution);
}
template <typename A> void Describe(A& a, RouteStateSnapshot& v) {
    a("anchorObjectId", v.AnchorObjectId); a("destination", v.Destination); a("slot", v.Slot);
    a("pendingPortalId", v.PendingPortalId); a("portalCallerDepth", v.PortalCallerDepth);
    a("ownerFrameIndex", v.OwnerFrameIndex); a("openedPortalId", v.OpenedPortalId); a("arrivalFacing", v.ArrivalFacing);
    a("pendingPortalFunctionObjectId", v.PendingPortalFunctionObjectId);
    a("openedPortalFunctionObjectId", v.OpenedPortalFunctionObjectId); a("lastUsedPortalId", v.LastUsedPortalId);
    a("lastUsedPortalFunctionObjectId", v.LastUsedPortalFunctionObjectId);
    a("directPositionRequest", v.DirectPositionRequest); a("usedPortalIds", v.UsedPortalIds);
    a("diagnosticSnapshotCount", v.DiagnosticSnapshotCount); a("waypointCooldownTicks", v.WaypointCooldownTicks);
    a("waypointTileX", v.WaypointTileX); a("waypointTileY", v.WaypointTileY); a("waypointX", v.WaypointX);
    a("waypointY", v.WaypointY); a("waypointCellCenterX", v.WaypointCellCenterX);
    a("waypointCellCenterY", v.WaypointCellCenterY); a("motionTargetTileX", v.MotionTargetTileX);
    a("motionTargetTileY", v.MotionTargetTileY); a("motionTargetX", v.MotionTargetX);
    a("motionTargetY", v.MotionTargetY); a("motionTargetIsDestination", v.MotionTargetIsDestination);
    a("motionFrame", v.MotionFrame); a("motionPracticeFrame", v.MotionPracticeFrame); a("motionX", v.MotionX);
    a("motionY", v.MotionY); a("motionPlaybackScale", v.MotionPlaybackScale);
    a("motionAnimationIndex", v.MotionAnimationIndex); a("motionDirection", v.MotionDirection);
    a("standChecked", v.StandChecked); a("pendingStandDepth", v.PendingStandDepth); a("motionPath", v.MotionPath);
    a("followPath", v.FollowPath); a("followWaypointIndex", v.FollowWaypointIndex);
    a("lookTowardsFollow", v.LookTowardsFollow); a("animatorFollowState", v.AnimatorFollowState);
    a("endFollowPending", v.EndFollowPending); a("followPlacementRejected", v.FollowPlacementRejected);
    a("locomotionFadeEndMils", v.LocomotionFadeEndMils); a("startRootOriginX", v.StartRootOriginX);
    a("startRootOriginY", v.StartRootOriginY); a("startRootTargetX", v.StartRootTargetX);
    a("startRootTargetY", v.StartRootTargetY); a("turnRootOriginX", v.TurnRootOriginX);
    a("turnRootOriginY", v.TurnRootOriginY); a("turnRootTargetX", v.TurnRootTargetX);
    a("turnRootTargetY", v.TurnRootTargetY); a("turnRootSavedDirection", v.TurnRootSavedDirection);
    a("turnRootPracticeScale", v.TurnRootPracticeScale); a("turnRootStartDirection", v.TurnRootStartDirection);
    a("turnRootPracticeDirection", v.TurnRootPracticeDirection); a("poolSwimExitPending", v.PoolSwimExitPending);
    a("poolSwimExitRootX", v.PoolSwimExitRootX); a("poolSwimExitRootY", v.PoolSwimExitRootY);
    a("poolSwimExitDirection", v.PoolSwimExitDirection); a("beginFollowPendingTick", v.BeginFollowPendingTick);
    a("endFollowOnArrival", v.EndFollowOnArrival); a("motionTargetPathIndex", v.MotionTargetPathIndex);
    a("awaitingBeginFollow", v.AwaitingBeginFollow); a("transitionTargetX", v.TransitionTargetX);
    a("transitionTargetY", v.TransitionTargetY); a("lookTowardsHeading", v.LookTowardsHeading);
}
template <typename A> void Describe(A& a, PersonRouteSnapshot& v) { a("current", v.Current); a("parents", v.Parents); }
template <typename A> void Describe(A& a, AvatarAnimationEvent& v) {
    a("timeMilliseconds", v.TimeMilliseconds); a("value", v.Value);
}
template <typename A> void Describe(A& a, AvatarAnimationSoundEvent& v) {
    a("timeMilliseconds", v.TimeMilliseconds); a("packId", v.PackId); a("resource", v.Resource); a("cue", v.Cue);
    a("loop", v.Loop); a("stop", v.Stop); a("boneName", v.BoneName);
}
template <typename A> void Describe(A& a, AvatarAnimationMarker& v) {
    a("normalizedTime", v.NormalizedTime); a("bone", v.Bone);
}
template <typename A> void Describe(A& a, AvatarAnimationPlaybackState& v) {
    a("name", v.Name); a("frameCount", v.FrameCount); a("events", v.Events); a("soundEvents", v.SoundEvents);
    a("standardDistance", v.StandardDistance); a("standardOffset", v.StandardOffset);
    a("standardRootMotionSamples", v.StandardRootMotionSamples); a("durationMilliseconds", v.DurationMilliseconds);
    a("backwards", v.Backwards); a("loop", v.Loop); a("frame", v.Frame); a("endReached", v.EndReached);
    a("routeDriven", v.RouteDriven); a("eventsRun", v.EventsRun); a("nextEventIndex", v.NextEventIndex);
    a("nextSoundEventIndex", v.NextSoundEventIndex); a("eventQueue", v.EventQueue);
    a("soundEventQueue", v.SoundEventQueue); a("interpolatePose", v.InterpolatePose);
    a("interruptible", v.Interruptible); a("poolSwimExit", v.PoolSwimExit);
    a("practiceStartOrder", v.PracticeStartOrder); a("practiceWeight", v.PracticeWeight);
    a("practiceWeightFadeActive", v.PracticeWeightFadeActive);
    a("practiceWeightFadeStartMils", v.PracticeWeightFadeStartMils);
    a("practiceWeightFadeEndMils", v.PracticeWeightFadeEndMils);
    a("practiceWeightFadeStart", v.PracticeWeightFadeStart); a("practiceWeightFadeTarget", v.PracticeWeightFadeTarget);
    a("locomotionMarkerOne", v.LocomotionMarkerOne); a("locomotionMarkerTwo", v.LocomotionMarkerTwo);
    a("lastPracticeApplyMils", v.LastPracticeApplyMils); a("practiceScale", v.PracticeScale);
    a("practicePriority", v.PracticePriority); a("allowUnblendedOverride", v.AllowUnblendedOverride);
    a("anchorBone", v.AnchorBone);
}
template <typename A> void Describe(A& a, PersonAnimationRuntimeSnapshot& v) {
    a("personId", v.PersonId); a("primary", v.Primary); a("background", v.Background); a("carry", v.Carry);
    a("interactionAttachments", v.InteractionAttachments); a("route", v.Route);
    a("backgroundPracticePersonState", v.BackgroundPracticePersonState);
    a("animatorWalkingScale", v.AnimatorWalkingScale); a("pendingAnimationEvents", v.PendingAnimationEvents);
    a("animatorControlState", v.AnimatorControlState); a("animatorRootX", v.AnimatorRootX);
    a("animatorRootY", v.AnimatorRootY); a("animatorPoolTransitionState", v.AnimatorPoolTransitionState);
    a("animatorGaitEntryState", v.AnimatorGaitEntryState); a("animatorMilliseconds", v.AnimatorMilliseconds);
    a("animatorPoolTile", v.AnimatorPoolTile); a("animatorRootDirection", v.AnimatorRootDirection);
    a("animatorDisplacementX", v.AnimatorDisplacementX); a("animatorDisplacementY", v.AnimatorDisplacementY);
    a("animatorDisplacementDirection", v.AnimatorDisplacementDirection);
    a("animatorRouteTransitionState", v.AnimatorRouteTransitionState);
    a("animatorStateTailField198", v.AnimatorStateTailField198); a("animatorCurrentSkill", v.AnimatorCurrentSkill);
    a("animatorPracticeScaleEnabled", v.AnimatorPracticeScaleEnabled);
}
template <typename A> void Describe(A& a, SavedDialogSnapshot& v) {
    a("token", v.Token); a("ownerId", v.OwnerId); a("iconId", v.IconId); a("kind", v.Kind); a("title", v.Title);
    a("message", v.Message); a("yes", v.Yes); a("no", v.No); a("cancel", v.Cancel); a("blocking", v.Blocking);
    a("awaitsResponse", v.AwaitsResponse); a("state", v.State); a("visible", v.Visible);
    a("imageBitmapId", v.ImageBitmapId); a("bookMode", v.BookMode);
}
template <typename A> void Describe(A& a, SaveCompatibility::PackRecord& v) {
    a("id", v.Id); a("version", v.Version);
}

template <typename T> struct IsOptional : std::false_type {};
template <typename T> struct IsOptional<std::optional<T>> : std::true_type {};
template <typename T> struct IsVector : std::false_type {};
template <typename T> struct IsVector<std::vector<T>> : std::true_type {};
template <typename T> struct IsShared : std::false_type {};
template <typename T> struct IsShared<std::shared_ptr<T>> : std::true_type {};

template <typename T>
Json ToValue(T& value) {
    if constexpr (std::is_same_v<T, Json>) {
        return value;
    } else if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::string>) {
        return Json(value);
    } else if constexpr (std::is_floating_point_v<T>) {
        // By the bits for a float: the PS2's FPU has no NaN or infinity, and Base::IsNaN is false there for the NaN a
        // route's motion starts as, which was then written as "n.an".
        if constexpr (sizeof(T) == 4) {
            const auto bits = std::bit_cast<std::uint32_t>(value);
            if ((bits & 0x7f800000u) == 0x7f800000u) {
                if (bits & 0x007fffffu) return Json("NaN");
                return Json(bits >> 31 ? "-Infinity" : "Infinity");
            }
        } else {
            if (Base::IsNaN(value)) return Json("NaN");
            if (Base::IsInf(value)) return Json(value > 0 ? "Infinity" : "-Infinity");
        }
        return Json(value);
    } else if constexpr (std::is_integral_v<T>) {
        if constexpr (std::is_signed_v<T>) return Json(static_cast<long long>(value));
        else return Json(static_cast<unsigned long long>(value));
    } else if constexpr (IsOptional<T>::value) {
        return value ? ToValue(*value) : Json();
    } else if constexpr (IsShared<T>::value) {
        return value ? ToValue(const_cast<std::remove_const_t<typename T::element_type>&>(*value)) : Json();
    } else if constexpr (IsVector<T>::value) {
        auto array = Json::Array();
        for (auto& item : value) array.Add(ToValue(item));
        return array;
    } else if constexpr (std::is_same_v<T, SaveRuntimeMetadata> || std::is_same_v<T, SavedSuspendedHomeLot>) {
        return value.ToJson();
    } else {
        Writer writer;
        Describe(writer, value);
        return std::move(writer.object);
    }
}

[[noreturn]] void Invalid() { throw Base::JsonException("The JSON value could not be converted."); }

template <typename T>
void FromValue(const Json& json, T& value) {
    if constexpr (std::is_same_v<T, Json>) {
        value = json;
    } else if constexpr (std::is_same_v<T, bool>) {
        value = json.GetBoolean();
    } else if constexpr (std::is_same_v<T, std::string>) {
        if (!json.IsNull()) value = json.GetString();
    } else if constexpr (std::is_floating_point_v<T>) {
        if (json.IsString()) {
            const auto& text = json.GetString();
            if (text == "NaN") value = std::numeric_limits<T>::quiet_NaN();
            else if (text == "Infinity") value = std::numeric_limits<T>::infinity();
            else if (text == "-Infinity") value = -std::numeric_limits<T>::infinity();
            else Invalid();
        } else if (const auto number = json.TrySingle()) {
            value = static_cast<T>(*number);
        } else {
            Invalid();
        }
    } else if constexpr (std::is_integral_v<T> && std::is_signed_v<T>) {
        const auto number = json.TryInt64();
        if (!number || *number < std::numeric_limits<T>::min() || *number > std::numeric_limits<T>::max()) Invalid();
        value = static_cast<T>(*number);
    } else if constexpr (std::is_integral_v<T>) {
        const auto number = json.TryUInt64();
        if (!number || *number > std::numeric_limits<T>::max()) Invalid();
        value = static_cast<T>(*number);
    } else if constexpr (IsOptional<T>::value) {
        if (json.IsNull()) value.reset();
        else FromValue(json, value.emplace());
    } else if constexpr (IsShared<T>::value) {
        if (json.IsNull()) {
            value.reset();
        } else {
            auto created = std::make_shared<std::remove_const_t<typename T::element_type>>();
            FromValue(json, *created);
            value = std::move(created);
        }
    } else if constexpr (IsVector<T>::value) {
        value.clear();
        if (json.IsNull()) return;
        if (!json.IsArray()) Invalid();
        for (const auto& item : json.Items()) {
            typename T::value_type element{};
            FromValue(item, element);
            value.push_back(std::move(element));
        }
    } else if constexpr (std::is_same_v<T, SaveRuntimeMetadata> || std::is_same_v<T, SavedSuspendedHomeLot>) {
        value = T::FromJson(json);
    } else {
        if (!json.IsObject()) Invalid();
        Reader reader{json};
        Describe(reader, value);
    }
}

template <typename T>
void Writer::operator()(const char* name, T& value) {
    object.Set(name, ToValue(value));
}

template <typename T>
void Reader::operator()(const char* name, T& value) {
    if (const auto* found = object.Find(name)) FromValue(*found, value);
}

template <typename A> void Describe(A& a, SaveRuntimeMetadata& v) {
    a("version", v.Version); a("speed", v.Speed); a("personAnimations", v.PersonAnimations);
    a("lotSha256", v.LotSha256); a("dialogs", v.Dialogs); a("budget", v.Budget);
    a("restrictedActivePersonKeys", v.RestrictedActivePersonKeys); a("suspendedHome", v.SuspendedHome);
    a("clockTicks", v.ClockTicks); a("clockDay", v.ClockDay);
}
template <typename A> void Describe(A& a, SavedSuspendedHomeLot& v) {
    a("homeHouse", v.HomeHouse); a("homeFamilyChunkId", v.HomeFamilyChunkId); a("lotState", v.LotState);
    a("runtime", v.Runtime); a("speed", v.Speed);
}
template <typename A> void Describe(A& a, SaveEnvelope& v) {
    a("schemaVersion", v.SchemaVersion); a("engine", v.Engine); a("packFingerprint", v.PackFingerprint);
    a("house", v.House); a("updates", v.Updates); a("state", v.State); a("packs", v.Packs); a("plugins", v.Plugins);
    a("neighborhood", v.Neighborhood); a("runtime", v.Runtime); a("neighborhoodState", v.NeighborhoodState);
    a("suspendedHome", v.SuspendedHome); a("restrictedActivePersonKeys", v.RestrictedActivePersonKeys);
    if constexpr (A::Reading) {
        a("corePackFingerprint", v.CorePackFingerprint);
    } else if (v.CorePackFingerprint) {
        a("corePackFingerprint", v.CorePackFingerprint);
    }
}

template <typename T>
Json Write(const T& value) {
    // Describe only reads when writing.
    Writer writer;
    Describe(writer, const_cast<T&>(value));
    return std::move(writer.object);
}

template <typename T>
T Read(const Json& json) {
    if (!json.IsObject()) Invalid();
    T value;
    Reader reader{json};
    Describe(reader, value);
    return value;
}

}  // namespace

Json SaveRuntimeMetadata::ToJson() const { return Write(*this); }
SaveRuntimeMetadata SaveRuntimeMetadata::FromJson(const Json& json) { return Read<SaveRuntimeMetadata>(json); }
Json SavedSuspendedHomeLot::ToJson() const { return Write(*this); }
SavedSuspendedHomeLot SavedSuspendedHomeLot::FromJson(const Json& json) { return Read<SavedSuspendedHomeLot>(json); }
Json SaveEnvelope::ToJson() const { return Write(*this); }
SaveEnvelope SaveEnvelope::FromJson(const Json& json) { return Read<SaveEnvelope>(json); }

}  // namespace SimsSimulation
