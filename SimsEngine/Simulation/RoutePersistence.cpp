#include "SimsEngine/Simulation/RoutePersistence.hpp"

#include <algorithm>

#include "Base/Exceptions.hpp"

namespace SimsEngine::Simulation {

void RoutePersistence::RestorePendingAnimationEvents(XPerson* person, const std::vector<std::int16_t>* savedEvents) {
    if (person == nullptr) throw Base::ArgumentNullException("Value cannot be null. (Parameter 'person')");
    person->PendingAnimationEvents.clear();
    if (savedEvents != nullptr) {
        person->PendingAnimationEvents.insert(person->PendingAnimationEvents.end(), savedEvents->begin(),
                                              savedEvents->end());
        return;
    }
    const auto legacyPrimary = person->AnimationPlayback;
    if (!legacyPrimary) return;
    person->PendingAnimationEvents.insert(person->PendingAnimationEvents.end(), legacyPrimary->EventQueue.begin(),
                                          legacyPrimary->EventQueue.end());
    legacyPrimary->EventQueue.clear();
}

float RoutePersistence::RestoreAnimatorWalkingScale(std::optional<float> savedScale,
                                                    const PersonRouteSnapshot* routes) {
    if (savedScale) return *savedScale;
    if (routes != nullptr && routes->Current) return routes->Current->MotionPlaybackScale;
    if (routes != nullptr && !routes->Parents.empty()) return routes->Parents.back().MotionPlaybackScale;
    return 1.0f;
}

std::optional<PersonRouteSnapshot> RoutePersistence::Capture(XPerson* person, TreeStack* stack) {
    if (person == nullptr) throw Base::ArgumentNullException("Value cannot be null. (Parameter 'person')");
    if (!person->NativeRoute && person->NativeRouteParents.empty()) return std::nullopt;
    PersonRouteSnapshot snapshot;
    if (person->NativeRoute) snapshot.Current = CaptureRoute(*person->NativeRoute, stack);
    for (const RouteState& route : person->NativeRouteParents) snapshot.Parents.push_back(CaptureRoute(route, stack));
    return snapshot;
}

void RoutePersistence::Restore(XPerson* person, TreeStack* stack, const PersonRouteSnapshot* snapshot) {
    if (person == nullptr) throw Base::ArgumentNullException("Value cannot be null. (Parameter 'person')");
    if (snapshot == nullptr || !snapshot->Current)
        person->NativeRoute.reset();
    else
        person->NativeRoute = RestoreRoute(*snapshot->Current, stack);
    person->NativeRouteParents.clear();
    person->AnimatorLocomotionFadeGate =
        person->NativeRoute && person->NativeRoute->LocomotionFadeEndMils > person->AnimatorMilliseconds ? 1 : 0;
    if (snapshot == nullptr) return;
    for (const RouteStateSnapshot& route : snapshot->Parents)
        person->NativeRouteParents.push_back(RestoreRoute(route, stack));
}

RouteStateSnapshot RoutePersistence::CaptureRoute(const RouteState& route, TreeStack* stack) {
    int ownerFrameIndex = -1;
    if (route.OwnerFrame) {
        if (stack != nullptr) {
            const auto found = std::find(stack->Frames.begin(), stack->Frames.end(), route.OwnerFrame);
            if (found != stack->Frames.end()) ownerFrameIndex = static_cast<int>(found - stack->Frames.begin());
        }
        if (ownerFrameIndex < 0)
            throw Base::InvalidDataException("An active native route is not owned by a saved Sim behavior frame.");
    }
    RouteStateSnapshot snapshot;
    snapshot.AnchorObjectId = route.AnchorObjectId;
    snapshot.Destination = route.Destination;
    snapshot.Slot = CloneSlot(*route.Slot);
    snapshot.PendingPortalId = route.PendingPortalId;
    snapshot.PortalCallerDepth = route.PortalCallerDepth;
    snapshot.OwnerFrameIndex = ownerFrameIndex;
    snapshot.OpenedPortalId = route.OpenedPortalId;
    snapshot.ArrivalFacing = route.ArrivalFacing;
    snapshot.PendingPortalFunctionObjectId = route.PendingPortalFunctionObjectId;
    snapshot.OpenedPortalFunctionObjectId = route.OpenedPortalFunctionObjectId;
    snapshot.LastUsedPortalId = route.LastUsedPortalId;
    snapshot.LastUsedPortalFunctionObjectId = route.LastUsedPortalFunctionObjectId;
    snapshot.DirectPositionRequest = route.DirectPositionRequest;
    snapshot.UsedPortalIds = route.UsedPortalIds;
    snapshot.DiagnosticSnapshotCount = route.DiagnosticSnapshotCount;
    snapshot.WaypointCooldownTicks = route.WaypointCooldownTicks;
    snapshot.WaypointTileX = route.WaypointTileX;
    snapshot.WaypointTileY = route.WaypointTileY;
    snapshot.WaypointX = route.WaypointX;
    snapshot.WaypointY = route.WaypointY;
    snapshot.WaypointCellCenterX = route.WaypointCellCenterX;
    snapshot.WaypointCellCenterY = route.WaypointCellCenterY;
    snapshot.MotionTargetTileX = route.MotionTargetTileX;
    snapshot.MotionTargetTileY = route.MotionTargetTileY;
    snapshot.MotionTargetX = route.MotionTargetX;
    snapshot.MotionTargetY = route.MotionTargetY;
    snapshot.MotionTargetIsDestination = route.MotionTargetIsDestination;
    snapshot.MotionFrame = route.MotionFrame;
    snapshot.MotionPracticeFrame = route.MotionPracticeFrame;
    snapshot.MotionX = route.MotionX;
    snapshot.MotionY = route.MotionY;
    snapshot.MotionPlaybackScale = route.MotionPlaybackScale;
    snapshot.MotionAnimationIndex = route.MotionAnimationIndex;
    snapshot.MotionDirection = route.MotionDirection;
    snapshot.StandChecked = route.StandChecked;
    snapshot.PendingStandDepth = route.PendingStandDepth;
    snapshot.MotionPath = ToSavedWaypoints(route.MotionPath);
    snapshot.FollowPath = ToSavedWaypoints(route.FollowPath);
    snapshot.FollowWaypointIndex = route.FollowWaypointIndex;
    snapshot.LookTowardsFollow = route.LookTowardsFollow;
    snapshot.AnimatorFollowState = route.AnimatorFollowState;
    snapshot.EndFollowPending = route.EndFollowPending;
    snapshot.FollowPlacementRejected = route.FollowPlacementRejected;
    snapshot.LocomotionFadeEndMils = route.LocomotionFadeEndMils;
    snapshot.StartRootOriginX = route.StartRootOriginX;
    snapshot.StartRootOriginY = route.StartRootOriginY;
    snapshot.StartRootTargetX = route.StartRootTargetX;
    snapshot.StartRootTargetY = route.StartRootTargetY;
    snapshot.TurnRootOriginX = route.TurnRootOriginX;
    snapshot.TurnRootOriginY = route.TurnRootOriginY;
    snapshot.TurnRootTargetX = route.TurnRootTargetX;
    snapshot.TurnRootTargetY = route.TurnRootTargetY;
    snapshot.TurnRootSavedDirection = route.TurnRootSavedDirection;
    snapshot.TurnRootPracticeScale = route.TurnRootPracticeScale;
    snapshot.TurnRootStartDirection = route.TurnRootStartDirection;
    snapshot.TurnRootPracticeDirection = route.TurnRootPracticeDirection;
    snapshot.PoolSwimExitPending = route.PoolSwimExitPending;
    snapshot.PoolSwimExitRootX = route.PoolSwimExitRootX;
    snapshot.PoolSwimExitRootY = route.PoolSwimExitRootY;
    snapshot.PoolSwimExitDirection = route.PoolSwimExitDirection;
    snapshot.BeginFollowPendingTick = route.BeginFollowPendingTick;
    snapshot.EndFollowOnArrival = route.EndFollowOnArrival;
    snapshot.MotionTargetPathIndex = route.MotionTargetPathIndex;
    snapshot.AwaitingBeginFollow = route.AwaitingBeginFollow;
    snapshot.TransitionTargetX = route.TransitionTargetX;
    snapshot.TransitionTargetY = route.TransitionTargetY;
    snapshot.LookTowardsHeading = route.LookTowardsHeading;
    return snapshot;
}

RouteState RoutePersistence::RestoreRoute(const RouteStateSnapshot& snapshot, TreeStack* stack) {
    std::shared_ptr<StackFrame> ownerFrame;
    if (snapshot.OwnerFrameIndex >= 0) {
        if (stack == nullptr || snapshot.OwnerFrameIndex >= static_cast<int>(stack->Frames.size()))
            throw Base::InvalidDataException("A saved native route references a missing Sim behavior frame.");
        ownerFrame = stack->Frames[static_cast<std::size_t>(snapshot.OwnerFrameIndex)];
    } else if (snapshot.OwnerFrameIndex != -1) {
        throw Base::InvalidDataException("A saved native route has an invalid behavior-frame index.");
    }

    RouteState route;
    route.AnchorObjectId = snapshot.AnchorObjectId;
    route.Destination = snapshot.Destination;
    route.Slot = CloneSlot(*snapshot.Slot);
    route.PendingPortalId = snapshot.PendingPortalId;
    route.PortalCallerDepth = snapshot.PortalCallerDepth;
    route.OwnerFrame = std::move(ownerFrame);
    route.OpenedPortalId = snapshot.OpenedPortalId;
    route.ArrivalFacing = snapshot.ArrivalFacing;
    route.PendingPortalFunctionObjectId = snapshot.PendingPortalFunctionObjectId;
    route.OpenedPortalFunctionObjectId = snapshot.OpenedPortalFunctionObjectId;
    route.LastUsedPortalId = snapshot.LastUsedPortalId;
    route.LastUsedPortalFunctionObjectId = snapshot.LastUsedPortalFunctionObjectId;
    route.DirectPositionRequest = snapshot.DirectPositionRequest;
    route.UsedPortalIds = snapshot.UsedPortalIds;
    route.DiagnosticSnapshotCount = snapshot.DiagnosticSnapshotCount;
    route.WaypointCooldownTicks = snapshot.WaypointCooldownTicks;
    route.WaypointTileX = snapshot.WaypointTileX;
    route.WaypointTileY = snapshot.WaypointTileY;
    route.WaypointX = snapshot.WaypointX;
    route.WaypointY = snapshot.WaypointY;
    route.WaypointCellCenterX = snapshot.WaypointCellCenterX;
    route.WaypointCellCenterY = snapshot.WaypointCellCenterY;
    route.MotionTargetTileX = snapshot.MotionTargetTileX;
    route.MotionTargetTileY = snapshot.MotionTargetTileY;
    route.MotionTargetX = snapshot.MotionTargetX;
    route.MotionTargetY = snapshot.MotionTargetY;
    route.MotionTargetIsDestination = snapshot.MotionTargetIsDestination;
    route.MotionFrame = snapshot.MotionFrame;
    route.MotionPracticeFrame = snapshot.MotionPracticeFrame;
    route.MotionX = snapshot.MotionX;
    route.MotionY = snapshot.MotionY;
    route.MotionPlaybackScale = snapshot.MotionPlaybackScale;
    route.MotionAnimationIndex = snapshot.MotionAnimationIndex;
    route.MotionDirection = snapshot.MotionDirection;
    route.StandChecked = snapshot.StandChecked;
    route.PendingStandDepth = snapshot.PendingStandDepth;
    route.AnimatorFollowState = snapshot.AnimatorFollowState;
    route.EndFollowPending = snapshot.EndFollowPending;
    route.FollowPlacementRejected = snapshot.FollowPlacementRejected;
    route.LocomotionFadeEndMils = snapshot.LocomotionFadeEndMils;
    route.MotionPath = ToWaypoints(snapshot.MotionPath);
    route.MotionTargetPathIndex = snapshot.MotionTargetPathIndex;
    route.FollowPath = ToWaypoints(snapshot.FollowPath);
    route.FollowWaypointIndex = snapshot.FollowWaypointIndex;
    route.LookTowardsFollow = snapshot.LookTowardsFollow;
    route.BeginFollowPendingTick = snapshot.BeginFollowPendingTick;
    route.AwaitingBeginFollow = snapshot.AwaitingBeginFollow;
    route.EndFollowOnArrival = snapshot.EndFollowOnArrival;
    route.StartRootOriginX = snapshot.StartRootOriginX;
    route.StartRootOriginY = snapshot.StartRootOriginY;
    route.StartRootTargetX = snapshot.StartRootTargetX;
    route.StartRootTargetY = snapshot.StartRootTargetY;
    route.TurnRootOriginX = snapshot.TurnRootOriginX;
    route.TurnRootOriginY = snapshot.TurnRootOriginY;
    route.TurnRootTargetX = snapshot.TurnRootTargetX;
    route.TurnRootTargetY = snapshot.TurnRootTargetY;
    route.TurnRootSavedDirection = snapshot.TurnRootSavedDirection;
    route.TurnRootPracticeScale = snapshot.TurnRootPracticeScale;
    route.TurnRootStartDirection = snapshot.TurnRootStartDirection;
    route.TurnRootPracticeDirection = snapshot.TurnRootPracticeDirection;
    route.PoolSwimExitPending = snapshot.PoolSwimExitPending;
    route.PoolSwimExitRootX = snapshot.PoolSwimExitRootX;
    route.PoolSwimExitRootY = snapshot.PoolSwimExitRootY;
    route.PoolSwimExitDirection = snapshot.PoolSwimExitDirection;
    route.TransitionTargetX = snapshot.TransitionTargetX;
    route.TransitionTargetY = snapshot.TransitionTargetY;
    route.LookTowardsHeading = snapshot.LookTowardsHeading;
    return route;
}

std::optional<std::vector<RouteWaypointState>> RoutePersistence::ToSavedWaypoints(const RoutePath& path) {
    if (!path) return std::nullopt;
    std::vector<RouteWaypointState> saved;
    saved.reserve(path->size());
    for (const RouteWaypoint& point : *path)
        saved.push_back(RouteWaypointState{point.TileX, point.TileY, point.X, point.Y, point.CellCenterX,
                                           point.CellCenterY, point.IsDestination});
    return saved;
}

RoutePath RoutePersistence::ToWaypoints(const std::optional<std::vector<RouteWaypointState>>& path) {
    if (!path) return nullptr;
    auto waypoints = std::make_shared<std::vector<RouteWaypoint>>();
    waypoints->reserve(path->size());
    for (const RouteWaypointState& point : *path)
        waypoints->push_back(RouteWaypoint{point.TileX, point.TileY, point.X, point.Y, point.CellCenterX,
                                           point.CellCenterY, point.IsDestination});
    return waypoints;
}

std::shared_ptr<RoutingSlotRequest> RoutePersistence::CloneSlot(const RoutingSlotRequest& source) {
    return std::make_shared<RoutingSlotRequest>(source);
}

}  // namespace SimsEngine::Simulation
