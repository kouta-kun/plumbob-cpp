#pragma once

#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

struct RouteWaypointState {
    int TileX = 0;
    int TileY = 0;
    int X = 0;
    int Y = 0;
    int CellCenterX = 0;
    int CellCenterY = 0;
    bool IsDestination = false;
    friend bool operator==(const RouteWaypointState&, const RouteWaypointState&) = default;
};

struct RouteStateSnapshot {
    std::int16_t AnchorObjectId = 0;
    ObjectPosition Destination{};
    std::shared_ptr<RoutingSlotRequest> Slot;
    std::int16_t PendingPortalId = 0;
    int PortalCallerDepth = 0;
    int OwnerFrameIndex = 0;
    std::int16_t OpenedPortalId = 0;
    std::int16_t ArrivalFacing = 0;
    std::int16_t PendingPortalFunctionObjectId = 0;
    std::int16_t OpenedPortalFunctionObjectId = 0;
    std::int16_t LastUsedPortalId = 0;
    std::int16_t LastUsedPortalFunctionObjectId = 0;
    bool DirectPositionRequest = false;
    std::optional<std::vector<std::int16_t>> UsedPortalIds;
    int DiagnosticSnapshotCount = 0;
    int WaypointCooldownTicks = 0;
    int WaypointTileX = 0;
    int WaypointTileY = 0;
    int WaypointX = 0;
    int WaypointY = 0;
    int WaypointCellCenterX = 0;
    int WaypointCellCenterY = 0;
    int MotionTargetTileX = 0;
    int MotionTargetTileY = 0;
    int MotionTargetX = 0;
    int MotionTargetY = 0;
    bool MotionTargetIsDestination = false;
    float MotionFrame = 0;
    float MotionPracticeFrame = 0;
    float MotionX = 0;
    float MotionY = 0;
    float MotionPlaybackScale = 0;
    std::int16_t MotionAnimationIndex = 0;
    std::int16_t MotionDirection = 0;
    bool StandChecked = false;
    int PendingStandDepth = 0;
    std::optional<std::vector<RouteWaypointState>> MotionPath;
    std::optional<std::vector<RouteWaypointState>> FollowPath;
    int FollowWaypointIndex = 0;
    bool LookTowardsFollow = false;
    int AnimatorFollowState = 1;
    bool EndFollowPending = false;
    bool FollowPlacementRejected = false;
    int LocomotionFadeEndMils = 0;
    std::optional<float> StartRootOriginX;
    std::optional<float> StartRootOriginY;
    std::optional<float> StartRootTargetX;
    std::optional<float> StartRootTargetY;
    std::optional<float> TurnRootOriginX;
    std::optional<float> TurnRootOriginY;
    std::optional<float> TurnRootTargetX;
    std::optional<float> TurnRootTargetY;
    std::optional<float> TurnRootSavedDirection;
    std::optional<float> TurnRootPracticeScale;
    std::optional<float> TurnRootStartDirection;
    std::optional<float> TurnRootPracticeDirection;
    bool PoolSwimExitPending = false;
    std::optional<float> PoolSwimExitRootX;
    std::optional<float> PoolSwimExitRootY;
    std::optional<float> PoolSwimExitDirection;
    bool BeginFollowPendingTick = false;
    bool EndFollowOnArrival = false;
    int MotionTargetPathIndex = -1;
    bool AwaitingBeginFollow = false;
    std::optional<float> TransitionTargetX;
    std::optional<float> TransitionTargetY;
    std::optional<float> LookTowardsHeading;
};

struct PersonRouteSnapshot {
    std::optional<RouteStateSnapshot> Current;
    std::vector<RouteStateSnapshot> Parents;
};

struct PersonAnimationRuntimeSnapshot {
    std::int16_t PersonId = 0;
    std::optional<AvatarAnimationPlaybackState> Primary;
    std::optional<AvatarAnimationPlaybackState> Background;
    std::optional<AvatarAnimationPlaybackState> Carry;
    std::vector<std::string> InteractionAttachments;
    std::optional<PersonRouteSnapshot> Route;
    std::int16_t BackgroundPracticePersonState = -1;
    std::optional<float> AnimatorWalkingScale;
    std::optional<std::vector<std::int16_t>> PendingAnimationEvents;
    std::optional<int> AnimatorControlState;
    std::optional<float> AnimatorRootX;
    std::optional<float> AnimatorRootY;
    std::optional<int> AnimatorPoolTransitionState;
    std::optional<int> AnimatorGaitEntryState;
    std::optional<int> AnimatorMilliseconds;
    std::optional<bool> AnimatorPoolTile;
    std::optional<float> AnimatorRootDirection;
    std::optional<float> AnimatorDisplacementX;
    std::optional<float> AnimatorDisplacementY;
    std::optional<float> AnimatorDisplacementDirection;
    std::optional<int> AnimatorRouteTransitionState;
    std::optional<int> AnimatorStateTailField198;
    std::optional<int> AnimatorCurrentSkill;
    std::optional<bool> AnimatorPracticeScaleEnabled;
};

class RoutePersistence {
public:
    static void RestorePendingAnimationEvents(XPerson* person, const std::vector<std::int16_t>* savedEvents);
    static float RestoreAnimatorWalkingScale(std::optional<float> savedScale, const PersonRouteSnapshot* routes);
    static std::optional<PersonRouteSnapshot> Capture(XPerson* person, TreeStack* stack);
    static void Restore(XPerson* person, TreeStack* stack, const PersonRouteSnapshot* snapshot);

private:
    static RouteStateSnapshot CaptureRoute(const RouteState& route, TreeStack* stack);
    static RouteState RestoreRoute(const RouteStateSnapshot& snapshot, TreeStack* stack);
    static std::optional<std::vector<RouteWaypointState>> ToSavedWaypoints(const RoutePath& path);
    static RoutePath ToWaypoints(const std::optional<std::vector<RouteWaypointState>>& path);
    static std::shared_ptr<RoutingSlotRequest> CloneSlot(const RoutingSlotRequest& source);
};

}  // namespace SimsEngine::Simulation
