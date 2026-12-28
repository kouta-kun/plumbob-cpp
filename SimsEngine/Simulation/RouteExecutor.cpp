#include "Base/Format.hpp"
#include "Base/FloatClass.hpp"
#include "SimsEngine/Simulation/RouteExecutor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>

#include "Base/Exceptions.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Character/AvatarDirection.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/Simulation/PersonInteractionStack.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

namespace {

namespace LotSupport = World::LotSupport;
using Character::AvatarDirection;

constexpr float Pi = std::numbers::pi_v<float>;

const char* BoolText(bool value) { return value ? "True" : "False"; }

std::string FrameText(const std::shared_ptr<StackFrame>& frame) {
    return frame ? Base::format("{}:{}", frame->TreeId, frame->Instruction) : std::string(":");
}

std::string MarkerText(const std::optional<AvatarAnimationMarker>& marker) {
    if (!marker) return {};
    return Base::format("AvatarAnimationMarker {{ NormalizedTime = {}, Bone = {} }}", marker->NormalizedTime,
                       marker->Bone);
}

std::optional<Base::HashSet<std::int16_t>> ToHashSet(const std::optional<std::vector<std::int16_t>>& values) {
    if (!values) return std::nullopt;
    Base::HashSet<std::int16_t> result;
    for (const std::int16_t value : *values) result.Add(value);
    return result;
}

bool HasRootMotion(const std::shared_ptr<const AvatarAnimationClip>& clip) {
    if (!clip) return false;
    const auto samples = clip->StandardRootMotionSamples();
    return samples && samples->size() > 1;
}

RoutePath MakeFollowPath(std::span<const ObjectPosition> points) {
    auto path = std::make_shared<std::vector<RouteWaypoint>>();
    path->reserve(points.size());
    for (std::size_t index = 0; index < points.size(); index++) {
        const ObjectPosition& point = points[index];
        path->push_back(RouteWaypoint{point.X >> 4, point.Y >> 4, point.X, point.Y, point.X, point.Y,
                                      index == points.size() - 1});
    }
    return path;
}

}  // namespace

PrimitiveResult RouteExecutor::BeginLookTowardsFollow(SimulationWorld& world, XPerson* person, StackFrame& frame,
                                                      std::span<const ObjectPosition> points) {
    if (points.size() < 2) throw Base::ArgumentException("A follow path needs at least two points. (Parameter 'points')");
    person->AnimatorControlState = 3;
    person->AnimatorRouteTransitionState = 0;
    world.StopCurrentAnimation(person);
    person->AnimatorRootX = static_cast<float>(person->Position.X);
    person->AnimatorRootY = static_cast<float>(person->Position.Y);
    person->AnimatorRootDirection = static_cast<float>((*person)[ObjectData::Direction]);
    person->SetAnimatorDisplacements(0.0f, 0.0f, 0.0f);
    const RoutePath path = MakeFollowPath(points);
    const ObjectPosition here = points.front();
    const ObjectPosition lookPoint = points.back();
    const int lookDx = lookPoint.X - here.X;
    const int lookDy = lookPoint.Y - here.Y;
    const float lookHeading =
        lookDx == 0 && lookDy == 0
            ? static_cast<float>((*person)[ObjectData::Direction] & 7)
            : AvatarDirection::Toward(static_cast<float>(lookDx), static_cast<float>(lookDy));
    RouteState route;
    route.AnchorObjectId = person->Id;
    route.Destination = here;
    route.Slot = std::make_shared<RoutingSlotRequest>();
    route.OwnerFrame = frame.shared_from_this();
    route.DirectPositionRequest = true;
    route.ArrivalFacing = AvatarDirection::ToObjectDirection(lookHeading);
    route.MotionTargetTileX = here.X >> 4;
    route.MotionTargetTileY = here.Y >> 4;
    route.MotionTargetX = here.X;
    route.MotionTargetY = here.Y;
    route.MotionTargetIsDestination = true;
    route.MotionX = static_cast<float>(here.X);
    route.MotionY = static_cast<float>(here.Y);
    route.MotionPlaybackScale = person->AnimatorWalkingScale;
    route.MotionAnimationIndex = -1;
    route.MotionDirection = static_cast<std::int16_t>((*person)[ObjectData::Direction] & 7);
    route.StandChecked = true;
    route.AnimatorFollowState = -1;
    route.MotionPath = std::make_shared<const std::vector<RouteWaypoint>>(1, path->front());
    route.MotionTargetPathIndex = 1;
    route.FollowPath = path;
    route.FollowWaypointIndex = 1;
    route.LookTowardsFollow = true;
    route.LookTowardsHeading = lookHeading;
    route.BeginFollowPendingTick = false;
    person->NativeRoute = std::move(route);
    frame.SetWaiting(true);
    return PrimitiveResult::Stop;
}

PrimitiveResult RouteExecutor::BeginDirectWalkFollow(SimulationWorld& world, XPerson* person, StackFrame& frame,
                                                     std::span<const ObjectPosition> points) {
    if (points.size() < 2) throw Base::ArgumentException("A follow path needs at least two points. (Parameter 'points')");
    person->AnimatorControlState = 3;
    person->AnimatorRouteTransitionState = 0;
    person->AnimatorRootX = static_cast<float>(person->Position.X);
    person->AnimatorRootY = static_cast<float>(person->Position.Y);
    person->AnimatorRootDirection = static_cast<float>((*person)[ObjectData::Direction]);
    person->SetAnimatorDisplacements(0.0f, 0.0f, 0.0f);
    const RoutePath path = MakeFollowPath(points);
    const RouteWaypoint target = (*path)[1];
    RouteState route;
    route.AnchorObjectId = person->Id;
    route.Destination = points.back();
    route.Slot = std::make_shared<RoutingSlotRequest>();
    route.OwnerFrame = frame.shared_from_this();
    route.DirectPositionRequest = true;
    route.ArrivalFacing = (*person)[ObjectData::Direction];
    route.MotionTargetTileX = target.TileX;
    route.MotionTargetTileY = target.TileY;
    route.MotionTargetX = target.X;
    route.MotionTargetY = target.Y;
    route.MotionTargetIsDestination = target.IsDestination;
    route.MotionX = static_cast<float>(person->Position.X);
    route.MotionY = static_cast<float>(person->Position.Y);
    route.MotionPlaybackScale = person->AnimatorWalkingScale;
    route.MotionAnimationIndex =
        DirectionalWalkAnimation(static_cast<std::int16_t>((*person)[ObjectData::Direction] & 7));
    route.MotionDirection = static_cast<std::int16_t>((*person)[ObjectData::Direction] & 7);
    route.StandChecked = true;
    route.AnimatorFollowState = 1;
    route.MotionPath = path;
    route.MotionTargetPathIndex = 1;
    route.FollowPath = path;
    route.FollowWaypointIndex = 1;
    route.LookTowardsFollow = true;
    route.BeginFollowPendingTick = true;
    person->NativeRoute = std::move(route);
    const auto clip = ResolveWalkAnimation(world, person, person->NativeRoute->MotionAnimationIndex);
    if (HasRootMotion(clip))
        ShowWalkSkill(world, person, clip, 0.0f, static_cast<int>(clip->StandardRootMotionSamples()->size()));
    frame.SetWaiting(true);
    return PrimitiveResult::Stop;
}

PrimitiveResult RouteExecutor::Start(SimulationWorld& world, XObject* me, StackFrame& frame, XObject* anchor,
                                     const std::shared_ptr<RoutingSlotRequest>& requestedSlot, TreeStack* stack) {
    auto* person = dynamic_cast<XPerson*>(me);
    if (person == nullptr)
        throw Base::NotSupportedException("Sims.exe dispatches Go To Routing Slot only for a person.");
    std::shared_ptr<RoutingSlotRequest> slot = requestedSlot;
    if (person->ActiveActionCancelRequested && (*person)[PersonData::NonInterruptible] == 0)
        return FailRouteBeforeStart(world, person, anchor, slot, frame, stack, 4);
    if (((*person)[PersonData::IsGhost] & 1) != 0 && (slot->Flags & BypassWallsAndRoomsFlag) == 0) {
        slot = std::make_shared<RoutingSlotRequest>(*slot);
        slot->Flags |= BypassWallsAndRoomsFlag;
    }
    auto goal = SelectDestination(world, person, anchor, slot, stack);
    if (!goal && (*person)[PersonData::Sitting] == 1) {
        XObject* currentSeat = ResolveSeatedContainer(world, person);
        if (currentSeat != nullptr && SimulationWorld::HasFunction(currentSeat, 0x1a)) {
            std::int16_t chairSector = 0;
            if (currentSeat == anchor)
                goal = SelectedRouteGoal{person->Position, (*anchor)[ObjectData::Direction]};
            else if (IsSeatedChairMatchingSlot(world, person, anchor, *slot, currentSeat, chairSector))
                goal = SelectedRouteGoal{person->Position, chairSector, 0, currentSeat->Id};
        }
    }
    if (!goal) {
        Trace(world, person, anchor->Id, anchor->Position, "destination-rejected",
              "no candidate passed placement validation");
        return FailRouteBeforeStart(world, person, anchor, slot, frame, stack, 1);
    }
    Trace(world, person, anchor->Id, goal->Position, "destination-selected", std::nullopt);
    return StartResolved(world, person, frame, anchor, slot, goal->Position, stack, false, goal->SearchDirection,
                         goal->EntryFlags, goal->ChairObjectId);
}

PrimitiveResult RouteExecutor::StartDirectPosition(SimulationWorld& world, XPerson* person, StackFrame& frame,
                                                   ObjectPosition destination, TreeStack* stack) {
    if (person->ActiveActionCancelRequested && (*person)[PersonData::NonInterruptible] == 0) {
        (*person)[PersonData::RouteResult] = 4;
        return PrimitiveResult::False;
    }
    const auto slot = std::make_shared<RoutingSlotRequest>();
    if (((*person)[PersonData::IsGhost] & 1) != 0) slot->Flags = BypassWallsAndRoomsFlag;
    if (!Walkable(world, person, person, destination, slot.get(), true, stack)) {
        Trace(world, person, person->Id, destination, "destination-rejected",
              Base::format("direct target failed placement validation: {}", world.LastRouteCandidateFailureReason));
        (*person)[PersonData::RouteResult] = 1;
        return PrimitiveResult::False;
    }
    Trace(world, person, person->Id, destination, "destination-selected", std::nullopt);
    return StartResolved(world, person, frame, person, slot, destination, stack, true);
}

bool RouteExecutor::CancelDirectPosition(SimulationWorld& world, XPerson* person, StackFrame& ownerFrame) {
    if (!person->NativeRoute) return false;
    const RouteState route = *person->NativeRoute;
    if (!route.DirectPositionRequest || route.OwnerFrame.get() != &ownerFrame ||
        !person->NativeRouteParents.empty() || route.PendingPortalId != 0 || route.PortalCallerDepth >= 0)
        return false;

    Trace(world, person, route.AnchorObjectId, route.Destination, "direct-position-replaced", std::nullopt);
    CompleteEndFollow(world, person, route);
    person->NativeRoute.reset();
    ownerFrame.SetWaiting(false);
    return true;
}

PrimitiveResult RouteExecutor::StartResolved(SimulationWorld& world, XPerson* person, StackFrame& frame,
                                             XObject* anchor, const std::shared_ptr<RoutingSlotRequest>& slot,
                                             ObjectPosition destination, TreeStack* stack, bool directPositionRequest,
                                             std::optional<std::int16_t> routeSearchDirection,
                                             std::int16_t routeEntryFlags, std::int16_t chairObjectId) {
    person->AnimatorPoolTile = world.IsPoolTile(person->Position);
    std::int16_t openedPortalId = 0;
    if (person->NativeRoute && person->NativeRoute->OwnerFrame.get() != &frame) {
        const RouteState parent = *person->NativeRoute;
        person->NativeRouteParents.push_back(parent);
        // Nested routing requests within a portal function cross the active portal directly to avoid
        // recursively triggering its transition tree.
        if (parent.PendingPortalId == anchor->Id) openedPortalId = anchor->Id;
    }
    RouteState route;
    route.AnchorObjectId = anchor->Id;
    route.Destination = destination;
    route.Slot = slot;
    route.OwnerFrame = frame.shared_from_this();
    route.OpenedPortalId = openedPortalId;
    route.ArrivalFacing = directPositionRequest
                              ? (*person)[ObjectData::Direction]
                              : RelativeArrivalFacing(world, person, anchor, *slot, destination, routeSearchDirection);
    route.MotionPlaybackScale = person->AnimatorWalkingScale;
    route.DirectPositionRequest = directPositionRequest;
    route.AnimatorFollowState = 1;
    route.AwaitingBeginFollow = true;
    route.EntryFlags = directPositionRequest ? std::int16_t{0} : routeEntryFlags;
    route.ChairObjectId = directPositionRequest ? std::int16_t{0} : chairObjectId;
    person->NativeRoute = std::move(route);
    frame.SetWaiting(true);
    return Continue(world, person, frame, stack);
}

PrimitiveResult RouteExecutor::Continue(SimulationWorld& world, XObject* me, StackFrame& frame, TreeStack* stack) {
    auto* person = dynamic_cast<XPerson*>(me);
    if (person == nullptr)
        throw Base::NotSupportedException("Sims.exe dispatches Go To Routing Slot only for a person.");
    if (!person->NativeRoute) {
        frame.SetWaiting(false);
        return PrimitiveResult::False;
    }
    // The C# record is immutable: `route` is a snapshot, and every change is assigned back to the person.
    RouteState route = *person->NativeRoute;
    if (route.PendingFailureFeedbackDepth >= 0) {
        if (stack != nullptr && static_cast<int>(stack->Frames.size()) > route.PendingFailureFeedbackDepth) {
            frame.SetWaiting(true);
            return PrimitiveResult::Stop;
        }
        (*person)[PersonData::RouteResult] = route.FailureReason != 0 ? route.FailureReason : std::int16_t{1};
        ClearRoute(person);
        frame.SetWaiting(false);
        return PrimitiveResult::False;
    }
    if (route.PendingSitDepth >= 0) {
        if (stack != nullptr && static_cast<int>(stack->Frames.size()) > route.PendingSitDepth) {
            frame.SetWaiting(true);
            return PrimitiveResult::Stop;
        }
        XObject* targetChair = route.ChairObjectId != 0 ? world.ObjectById(route.ChairObjectId) : nullptr;
        if (targetChair != nullptr && (*person)[PersonData::Sitting] != 0 &&
            ResolveSeatedContainer(world, person) == targetChair) {
            (*person)[PersonData::RouteResult] = 0;
            ClearRoute(person);
            frame.SetWaiting(false);
            return PrimitiveResult::True;
        }
        const std::int16_t sitFailure = (*person)[PersonData::RouteResult] != 0 ? (*person)[PersonData::RouteResult]
                                                                                : std::int16_t{5};
        RouteState failed = route;
        failed.PendingSitDepth = -1;
        return FinishRouteFailure(world, person, failed, frame, stack, sitFailure);
    }
    const bool actionCancelled =
        person->ActiveActionCancelRequested && (*person)[PersonData::NonInterruptible] == 0;
    if (actionCancelled && !route.LookTowardsFollow) {
        const std::int16_t cancelReason = route.FailureReason != 0 ? route.FailureReason : std::int16_t{4};
        (*person)[PersonData::RouteResult] = cancelReason;
        route.EndFollowPending = true;
        route.EndFollowOnArrival = false;
        route.FailureReason = cancelReason;
        person->NativeRoute = route;
        if (route.AnimatorFollowState != 1 && route.AnimatorFollowState != -1) {
            CompleteEndFollow(world, person, route);
            return FinishRouteFailure(world, person, route, frame, stack, cancelReason);
        }
        frame.SetWaiting(true);
        return PrimitiveResult::Stop;
    }
    if (route.EndFollowPending && !route.EndFollowOnArrival) {
        if (route.AnimatorFollowState != 1 && route.AnimatorFollowState != -1) {
            CompleteEndFollow(world, person, route);
            if (route.FollowPlacementRejected) {
                person->AnimatorRootX.reset();
                person->AnimatorRootY.reset();
            }
            if (route.LookTowardsFollow) {
                ClearRoute(person);
                frame.SetWaiting(false);
                return PrimitiveResult::True;
            }
            return FinishRouteFailure(world, person, route, frame, stack,
                                      route.FailureReason != 0 ? route.FailureReason : std::int16_t{1});
        }
        frame.SetWaiting(true);
        return PrimitiveResult::Stop;
    }
    if (route.AnimatorFollowState == -1 || route.PoolSwimExitPending) {
        frame.SetWaiting(true);
        return PrimitiveResult::Stop;
    }
    if (route.FollowPlacementRejected && route.AnimatorFollowState == 3) {
        CompleteEndFollow(world, person, route);
        person->AnimatorRootX.reset();
        person->AnimatorRootY.reset();
        if (route.LookTowardsFollow) {
            ClearRoute(person);
            frame.SetWaiting(false);
            return PrimitiveResult::True;
        }
        return FinishRouteFailure(world, person, route, frame, stack,
                                  route.FailureReason != 0 ? route.FailureReason : std::int16_t{1});
    }

    bool portalCallbackCompleted = false;
    if (route.PendingPortalId != 0) {
        if (stack == nullptr)
            throw Base::NotSupportedException("A route crossing a portal requires the active BHAV stack.");
        if (static_cast<int>(stack->Frames.size()) > route.PortalCallerDepth) return PrimitiveResult::Stop;
        if (TryStartDoorDressing(world, person, *stack)) return PrimitiveResult::Again;
        route.OpenedPortalId = route.PendingPortalId;
        route.PendingPortalId = 0;
        route.PortalCallerDepth = -1;
        route.OpenedPortalFunctionObjectId = route.PendingPortalFunctionObjectId;
        route.PendingPortalFunctionObjectId = 0;
        route.AwaitingBeginFollow = true;
        route.MotionPath = nullptr;
        route.MotionTargetX = INT_MIN;
        route.MotionTargetY = INT_MIN;
        route.MotionTargetPathIndex = -1;
        portalCallbackCompleted = true;
        person->NativeRoute = route;
        route = TracePortalCallbackSnapshot(world, person, route);
    }

    XObject* anchor = world.ObjectById(route.AnchorObjectId);
    if (anchor == nullptr) return EndFollowAndClearRoute(world, person, route, frame, stack, 1);

    if (route.PendingStandDepth >= 0) {
        if (stack == nullptr || static_cast<int>(stack->Frames.size()) > route.PendingStandDepth)
            return PrimitiveResult::Stop;
        route.PendingStandDepth = -1;
        person->NativeRoute = route;
        if ((*person)[PersonData::Sitting] != 0)
            return FinishRouteFailure(world, person, route, frame, stack, 6);
    } else if (!route.StandChecked) {
        route.StandChecked = true;
        person->NativeRoute = route;
        if ((*person)[PersonData::Sitting] == 1) {
            XObject* seat = ResolveSeatedContainer(world, person);
            std::int16_t matchedSector = 0;
            if (!route.DirectPositionRequest && seat != nullptr && SimulationWorld::HasFunction(seat, 0x1a) &&
                (seat == anchor || (route.ChairObjectId != 0 && seat->Id == route.ChairObjectId) ||
                 IsSeatedChairMatchingSlot(world, person, anchor, *route.Slot, seat, matchedSector))) {
                (*person)[PersonData::RouteResult] = 0;
                ClearRoute(person);
                frame.SetWaiting(false);
                return PrimitiveResult::True;
            }
            int callerDepth = -1;
            if (TryPushSeatedStandTree(world, person, seat, anchor, route, stack, callerDepth)) {
                RouteState standing = route;
                standing.PendingStandDepth = callerDepth;
                person->NativeRoute = std::move(standing);
                frame.SetWaiting(true);
                return PrimitiveResult::Again;
            }
            return FinishRouteFailure(world, person, route, frame, stack, 1);
        }
    }

    // Invoke portal functions before pathing so movement never advances onto a closed door tile first.
    const auto currentRoom = static_cast<std::uint16_t>(person->RoomWord84());
    const std::uint16_t destinationRoom = route.LookTowardsFollow ? currentRoom
                                          : route.DirectPositionRequest
                                              ? RoomKeyAt(world, route.Destination)
                                              : PortalRoomKey(anchor);

    if (portalCallbackCompleted && currentRoom != destinationRoom) {
        auto usedPortalIds = ToHashSet(route.UsedPortalIds).value_or(Base::HashSet<std::int16_t>{});
        usedPortalIds.Add(route.OpenedPortalId);
        if (route.OpenedPortalFunctionObjectId != 0) usedPortalIds.Add(route.OpenedPortalFunctionObjectId);
        MarkPortalRouteCostUsed(world, route.OpenedPortalId, route.OpenedPortalFunctionObjectId,
                                (*person)[ObjectData::RouteId]);
        std::vector<std::int16_t> used;
        for (const std::int16_t id : usedPortalIds) used.push_back(id);
        route.UsedPortalIds = std::move(used);
        route.OpenedPortalId = 0;
        route.OpenedPortalFunctionObjectId = 0;
        person->NativeRoute = route;
    }

    const bool isGhost = ((*person)[PersonData::IsGhost] & 1) != 0;
    if (!isGhost && !route.LookTowardsFollow && currentRoom != destinationRoom && route.OpenedPortalId == 0) {
        InitializeRoutePortalCosts(world, person, route);
        const auto routeSourceRoom = static_cast<std::uint16_t>(person->RoomWord84());
        const auto excluded = ToHashSet(route.UsedPortalIds);
        XObject* portal = PortalForStep(
            world, person, anchor, routeSourceRoom, destinationRoom, excluded ? &*excluded : nullptr,
            route.DirectPositionRequest ? std::optional<ObjectPosition>(route.Destination) : std::nullopt);
        if (portal == nullptr) {
            Trace(world, person, anchor->Id, route.Destination, "portal-rejected",
                  "no portal connects the route rooms");
            return EndFollowAndClearRoute(world, person, route, frame, stack, 2);
        }
        std::optional<std::string> failure;
        if (stack == nullptr) failure = "active BHAV stack is missing";
        if (stack == nullptr || !StartPortalFunction(world, person, portal, *stack, frame, route, failure)) {
            Trace(world, person, anchor->Id, route.Destination, "portal-function-rejected",
                  Base::format("portal={}; {}", portal->Id, failure.value_or("")));
            return EndFollowAndClearRoute(world, person, route, frame, stack, 2);
        }
        Trace(world, person, anchor->Id, route.Destination, "portal-function-started", std::nullopt);
        return PrimitiveResult::Again;
    }

    // Re-evaluate multi-candidate slots from post-portal coordinates once inside the destination room.
    if (portalCallbackCompleted && currentRoom == destinationRoom && !route.LookTowardsFollow &&
        !route.DirectPositionRequest && (route.Slot->Flags & 0xff) != 0 && route.Slot->SnapTargetSlot < 0) {
        const auto reselected = SelectDestination(world, person, anchor, route.Slot, stack);
        if (reselected) {
            const std::int16_t arrivalFacing = RelativeArrivalFacing(
                world, person, anchor, *route.Slot, reselected->Position, reselected->SearchDirection);
            route.Destination = reselected->Position;
            route.ArrivalFacing = arrivalFacing;
            route.EntryFlags = reselected->EntryFlags;
            route.ChairObjectId = reselected->ChairObjectId;
            person->NativeRoute = route;
        }
    }

    if (!route.LookTowardsFollow && !route.DirectPositionRequest && route.ChairObjectId != 0) {
        (*person)[PersonData::RouteEntryFlags] = route.EntryFlags;
        XObject* chair = world.ObjectById(route.ChairObjectId);
        if (chair != nullptr && SimulationWorld::HasFunction(chair, 0x1a)) {
            if ((*person)[PersonData::Sitting] != 0 && ResolveSeatedContainer(world, person) == chair) {
                (*person)[PersonData::RouteResult] = 0;
                ClearRoute(person);
                frame.SetWaiting(false);
                return PrimitiveResult::True;
            }
            if ((*person)[PersonData::Gender] < 2 && stack != nullptr) {
                const std::int16_t sitTree = SimulationWorld::FunctionTreeId(chair, 0x1a);
                if (sitTree != 0 && chair->TypeRecord && chair->TypeRecord->BehaviorScope) {
                    const auto chairScope = chair->TypeRecord->BehaviorScope;
                    const int callerDepth = static_cast<int>(stack->Frames.size());
                    const std::int16_t stackObjectKey = chair->StackObjectKey();
                    const std::array<std::int16_t, 4> parameters{0, 0, 0, 0};
                    const std::int16_t codeOwner = world.ResolveCodeOwner(chair, chairScope);
                    if (PersonInteractionStack::Push(person, chair, *stack, chairScope, sitTree, stackObjectKey,
                                                     parameters, false, codeOwner)) {
                        RouteState sitting = route;
                        sitting.PendingSitDepth = callerDepth;
                        person->NativeRoute = std::move(sitting);
                        frame.SetWaiting(true);
                        return PrimitiveResult::Again;
                    }
                }
            }
        }
        return FinishRouteFailure(world, person, route, frame, stack, 5);
    }

    const bool pendingTarget = route.MotionTargetX != INT_MIN;
    const RoutePath followedPath = route.LookTowardsFollow ? route.FollowPath
                                   : pendingTarget         ? route.MotionPath
                                                           : RoutePath{};
    RoutePath plannedPath;
    if (!route.LookTowardsFollow && !followedPath) {
        const bool atWaypoint = person->Position.X == route.WaypointX && person->Position.Y == route.WaypointY;
        std::optional<TilePoint> startTileOverride;
        if (atWaypoint) startTileOverride = TilePoint{route.WaypointTileX, route.WaypointTileY};
        std::optional<TilePoint> startCellCenterOverride;
        if (person->Position.X == route.WaypointX && person->Position.Y == route.WaypointY &&
            route.WaypointCellCenterX != INT_MIN)
            startCellCenterOverride = TilePoint{route.WaypointCellCenterX, route.WaypointCellCenterY};
        const bool allowCrossRoom =
            isGhost || route.DirectPositionRequest || !person->NativeRouteParents.empty();
        Path planned;
        double pathCost = 0;
        if (!TryPath(world, person, route.Destination, anchor, planned, pathCost, route.DirectPositionRequest,
                     route.Slot.get(), stack, startTileOverride, startCellCenterOverride, allowCrossRoom)) {
            Trace(world, person, anchor->Id, route.Destination, "path-rejected",
                  "no route path to selected destination");
            return EndFollowAndClearRoute(world, person, route, frame, stack, 1);
        }
        plannedPath = std::make_shared<const Path>(std::move(planned));
    }
    const RoutePath pathReference = followedPath ? followedPath : plannedPath;
    if (!pathReference) throw Base::InvalidOperationException("A follow route has no follow path.");
    const Path& path = *pathReference;
    const int pathCount = static_cast<int>(path.size());

    if (route.AnimatorFollowState == 2) {
        ObjectPosition position;
        if (route.LookTowardsHeading) {
            position = route.Destination;
            position.Height = person->Position.Height;
        } else {
            const float rootX = person->AnimatorRootX.value_or(route.MotionX);
            const float rootY = person->AnimatorRootY.value_or(route.MotionY);
            const auto completedProjection =
                FindNearestRoutePoint(path, FTileIntegerCoordinate(rootX), FTileIntegerCoordinate(rootY));
            position = completedProjection
                           ? ObjectPosition{completedProjection->X, completedProjection->Y, person->Position.Height}
                           : ObjectPosition{FTileIntegerCoordinate(rootX), FTileIntegerCoordinate(rootY),
                                            person->Position.Height};
        }
        (*person)[ObjectData::Direction] = QuantizeRootDirection(person->AnimatorRootDirection.value_or(
            static_cast<float>((*person)[ObjectData::Direction])));
        const bool placementAccepted = CanPlaceArrival(world, person, anchor, *route.Slot, position, stack);
        if (!placementAccepted) {
            world.PlaceObject(person, person->Position, stack);
            world.RefreshPersonRoomStateAfterMovement(person);
        } else if (route.LookTowardsFollow) {
            world.PlaceObject(person, position, stack);
            world.RefreshPersonRoomStateAfterMovement(person);
        }
        CompleteEndFollow(world, person, route);
        if (placementAccepted && !route.LookTowardsFollow) {
            (*person)[PersonData::RouteResult] = 0;
            ApplyRoutePlacement(world, person, anchor, route.Destination, *route.Slot, stack);
            SetRouteEntryFlags(world, person, anchor, route);
            CommitArrivalHeading(person, route);
        } else if (placementAccepted && route.LookTowardsFollow) {
            CommitArrivalHeading(person, route);
        }
        Trace(world, person, anchor->Id, route.Destination,
              placementAccepted ? "follow-completed" : "follow-placement-rejected", std::nullopt);
        if (!placementAccepted && !route.LookTowardsFollow)
            return FinishRouteFailure(world, person, route, frame, stack, 1);
        ClearRoute(person);
        frame.SetWaiting(false);
        return PrimitiveResult::True;
    }

    if (route.AwaitingBeginFollow) {
        if (!route.LookTowardsFollow && world.PlaySoundEvent)
            world.PlaySoundEvent("begin_route", person->Id, false, false);
        if (person->AnimationPlayback && person->AnimationPlayback->RouteDriven) world.StopCurrentAnimation(person);
        person->AnimatorCurrentSkill = -1;
        person->AnimatorControlState = 3;
        person->AnimatorRouteTransitionState = 0;
        person->AnimatorGaitEntryState = 0;
        person->AnimatorPoolTransitionState = 0;
        person->AnimatorRootX = static_cast<float>(person->Position.X);
        person->AnimatorRootY = static_cast<float>(person->Position.Y);
        person->AnimatorRootDirection = static_cast<float>((*person)[ObjectData::Direction]);
        person->SetAnimatorDisplacements(0.0f, 0.0f, 0.0f);
        route.AwaitingBeginFollow = false;
        route.BeginFollowPendingTick = true;
        route.AnimatorFollowState = 1;
        route.MotionX = static_cast<float>(person->Position.X);
        route.MotionY = static_cast<float>(person->Position.Y);
        route.MotionAnimationIndex = -1;
        route.MotionFrame = 0;
        route.MotionPracticeFrame = 0;
        route.LocomotionFadeEndMils = 0;
        person->NativeRoute = route;
    }

    if (!route.LookTowardsFollow && pathCount > 1) AskPeopleOnRouteToMove(world, person, anchor, path);

    if (world.CaptureExecutionTrace) {
        const std::string nextTileDescription =
            pathCount > 1 ? Base::format("tile=({},{}) point=({},{})", path[1].TileX, path[1].TileY, path[1].X,
                                        path[1].Y)
                          : std::string("none");
        const std::string owner = route.OwnerFrame ? FrameText(route.OwnerFrame) : std::string("none");
        const RouteWaypoint& first = LotSupport::At(path, 0);
        const RouteWaypoint& last = LotSupport::At(path, pathCount - 1);
        Trace(world, person, anchor->Id, route.Destination, "path-plan",
              Base::format("owner={}; slotSnap={}; slotFlags=0x{:X}; direct={}; ", owner, route.Slot->SnapTargetSlot,
                          route.Slot->Flags, BoolText(route.DirectPositionRequest)) +
                  Base::format("before=({},{},{}); ", person->Position.X, person->Position.Y, person->Position.Height) +
                  Base::format("start=({},{}); count={}; next={}; ", first.X, first.Y, pathCount,
                              nextTileDescription) +
                  Base::format("end=({},{})", last.X, last.Y));
    }

    const bool hasPendingMotionTarget = route.MotionTargetX != INT_MIN;
    if (pathCount <= 1 && !hasPendingMotionTarget) {
        const float atDestinationHeading = ArrivalHeading(route);
        float atDestinationError = atDestinationHeading - person->AnimatorRootDirection.value_or(static_cast<float>(
                                                              (*person)[ObjectData::Direction]));
        while (atDestinationError >= 4.0f) atDestinationError -= 8.0f;
        while (atDestinationError < -4.0f) atDestinationError += 8.0f;
        if (route.AnimatorFollowState == 1 && !route.EndFollowPending && !route.LookTowardsFollow &&
            std::fabs(atDestinationError) > 0.000001f) {
            const ObjectPosition here = person->Position;
            person->AnimatorControlState = 3;
            person->AnimatorRootX = static_cast<float>(here.X);
            person->AnimatorRootY = static_cast<float>(here.Y);
            RouteState turning = route;
            turning.AnimatorFollowState = -1;
            turning.BeginFollowPendingTick = false;
            turning.MotionPath = pathReference;
            turning.MotionTargetPathIndex = pathCount - 1;
            turning.MotionTargetTileX = here.X >> 4;
            turning.MotionTargetTileY = here.Y >> 4;
            turning.MotionTargetX = here.X;
            turning.MotionTargetY = here.Y;
            turning.MotionTargetIsDestination = true;
            turning.MotionX = static_cast<float>(here.X);
            turning.MotionY = static_cast<float>(here.Y);
            turning.MotionAnimationIndex = -1;
            turning.MotionFrame = 0.0f;
            turning.MotionPracticeFrame = 0.0f;
            person->NativeRoute = std::move(turning);
            frame.SetWaiting(true);
            return PrimitiveResult::Stop;
        }
        if (route.AnimatorFollowState == 1 || route.AnimatorFollowState == -1) {
            RouteState ending = route;
            ending.EndFollowPending = true;
            ending.EndFollowOnArrival = true;
            person->NativeRoute = std::move(ending);
            frame.SetWaiting(true);
            return PrimitiveResult::Stop;
        }
        ObjectPosition destinationPosition = route.Destination;
        if (destinationPosition.Height == 0) destinationPosition.Height = 1;
        const bool placementAccepted =
            CanPlaceArrival(world, person, anchor, *route.Slot, destinationPosition, stack);
        if (!placementAccepted && !route.LookTowardsFollow) {
            CompleteEndFollow(world, person, route);
            return FinishRouteFailure(world, person, route, frame, stack, 1);
        }
        if (!route.LookTowardsFollow) (*person)[PersonData::RouteResult] = 0;
        CommitArrivalHeading(person, route);
        ApplyRoutePlacement(world, person, anchor, route.Destination, *route.Slot, stack);
        SetRouteEntryFlags(world, person, anchor, route);
        CompleteEndFollow(world, person, route);
        ClearRoute(person);
        frame.SetWaiting(false);
        return PrimitiveResult::True;
    }

    const RouteWaypoint next =
        hasPendingMotionTarget
            ? RouteWaypoint{route.MotionTargetTileX, route.MotionTargetTileY, route.MotionTargetX,
                            route.MotionTargetY,     route.MotionTargetX,     route.MotionTargetY,
                            route.MotionTargetIsDestination}
            : LotSupport::At(path, 1);
    const ObjectPosition nextPosition{next.X, next.Y, person->Position.Height};
    std::uint16_t nextRoom = World::RoomMap::NoRoom;
    if (const auto* routeMap = world.LotRoomMaps.Find(nextPosition.Height);
        routeMap != nullptr && static_cast<std::uint32_t>(next.TileX) < static_cast<std::uint32_t>((*routeMap)->Width) &&
        static_cast<std::uint32_t>(next.TileY) < static_cast<std::uint32_t>((*routeMap)->Height))
        nextRoom = (*routeMap)->RoomAt(next.TileX, next.TileY);
    if (!isGhost && !route.LookTowardsFollow && person->NativeRouteParents.empty() && currentRoom != nextRoom &&
        currentRoom != World::RoomMap::NoRoom && nextRoom != World::RoomMap::NoRoom) {
        InitializeRoutePortalCosts(world, person, route);
        const auto routeSourceRoom = static_cast<std::uint16_t>(person->RoomWord84());
        const std::uint16_t routeDestinationRoom =
            route.DirectPositionRequest ? RoomKeyAt(world, route.Destination) : PortalRoomKey(anchor);
        // Reuse OpenedPortalId before PortalForStep so multi-tile doors cannot pick a sibling tile before being marked
        // used.
        XObject* portal = nullptr;
        if (route.OpenedPortalId != 0) {
            portal = world.ObjectById(route.OpenedPortalId);
        } else {
            const auto excluded = ToHashSet(route.UsedPortalIds);
            portal = PortalForStep(
                world, person, anchor, routeSourceRoom, routeDestinationRoom, excluded ? &*excluded : nullptr,
                route.DirectPositionRequest ? std::optional<ObjectPosition>(route.Destination) : std::nullopt);
        }
        if (portal == nullptr) {
            Trace(world, person, anchor->Id, route.Destination, "portal-rejected",
                  "no portal connects the route rooms");
            return EndFollowAndClearRoute(world, person, route, frame, stack, 2);
        }
        if (route.LastUsedPortalId != 0) {
            MarkPortalRouteCostUsed(world, route.LastUsedPortalId, route.LastUsedPortalFunctionObjectId,
                                    (*person)[ObjectData::RouteId]);
            route.LastUsedPortalId = 0;
            route.LastUsedPortalFunctionObjectId = 0;
            person->NativeRoute = route;
        }
        if (route.OpenedPortalId != portal->Id) {
            std::optional<std::string> failure;
            if (stack == nullptr) failure = "active BHAV stack is missing";
            if (stack == nullptr || !StartPortalFunction(world, person, portal, *stack, frame, route, failure)) {
                Trace(world, person, anchor->Id, route.Destination, "portal-function-rejected",
                      Base::format("portal={}; {}", portal->Id, failure.value_or("")));
                return EndFollowAndClearRoute(world, person, route, frame, stack, 2);
            }
            if (!route.AwaitingBeginFollow && world.PlaySoundEvent)
                world.PlaySoundEvent("end_route", person->Id, false, false);
            Trace(world, person, anchor->Id, route.Destination, "portal-function-started", std::nullopt);
            return PrimitiveResult::Again;
        }
        route.OpenedPortalId = 0;
        route.LastUsedPortalId = portal->Id;
        route.LastUsedPortalFunctionObjectId = route.OpenedPortalFunctionObjectId;
        route.OpenedPortalFunctionObjectId = 0;
        person->NativeRoute = route;
    }
    const int targetX = hasPendingMotionTarget ? route.MotionTargetX : next.X;
    const int targetY = hasPendingMotionTarget ? route.MotionTargetY : next.Y;
    const float motionX = Base::IsNaN(route.MotionX) ? static_cast<float>(person->Position.X) : route.MotionX;
    const float motionY = Base::IsNaN(route.MotionY) ? static_cast<float>(person->Position.Y) : route.MotionY;
    const std::int16_t desiredDirection =
        DirectionToWaypoint(TilePoint{person->Position.X, person->Position.Y}, TilePoint{targetX, targetY});
    const std::int16_t previousMotionDirection = route.MotionDirection;
    if (!hasPendingMotionTarget) {
        route.MotionTargetPathIndex = 1;
        route.MotionTargetTileX = next.TileX;
        route.MotionTargetTileY = next.TileY;
        route.MotionTargetX = targetX;
        route.MotionTargetY = targetY;
        route.MotionTargetIsDestination = next.IsDestination;
        route.MotionX = motionX;
        route.MotionY = motionY;
        route.MotionPath = pathReference;
    }
    if (route.MotionAnimationIndex < 0) {
        const std::int16_t probeSkill = (*person)[ObjectData::WalkStyle] == 1 ? std::int16_t{21} : std::int16_t{20};
        const std::int16_t fallbackAdjustSkill = DirectionalWalkAnimation(desiredDirection);
        auto probeClip = ResolveWalkAnimation(world, person, probeSkill);
        if (!probeClip) probeClip = ResolveWalkAnimation(world, person, fallbackAdjustSkill);
        if (!HasRootMotion(probeClip)) {
            Trace(world, person, anchor->Id, route.Destination, "walk-skill-missing",
                  Base::format("standard animation {} has no root-motion samples", probeSkill));
            return EndFollowAndClearRoute(world, person, route, frame);
        }
        const auto probeSamples = probeClip->StandardRootMotionSamples();
        if (route.BeginFollowPendingTick) {
            route.MotionDirection = desiredDirection;
            person->NativeRoute = route;
            if (!person->AnimationPlayback || !person->AnimationPlayback->RouteDriven) {
                ShowWalkSkill(world, person, probeClip, 0.0f, static_cast<int>(probeSamples->size()));
                person->AnimatorCurrentSkill = -1;
            }
            return PrimitiveResult::Stop;
        }
        std::int16_t selectedFallback = 0;
        if (person->AnimatorControlState == 9 || person->AnimatorControlState == 10)
            selectedFallback = HasRootMotion(ResolveWalkAnimation(world, person, probeSkill)) ? probeSkill
                                                                                             : fallbackAdjustSkill;
        else
            selectedFallback = HasRootMotion(ResolveWalkAnimation(world, person, fallbackAdjustSkill))
                                   ? fallbackAdjustSkill
                                   : probeSkill;
        route.MotionDirection = desiredDirection;
        route.MotionAnimationIndex = selectedFallback;
        route.MotionFrame = 0.0f;
        route.MotionPracticeFrame = 0.0f;
    } else if (!hasPendingMotionTarget && previousMotionDirection != desiredDirection) {
        const bool walking = route.MotionAnimationIndex >= 19;
        route.MotionDirection = desiredDirection;
        route.MotionAnimationIndex =
            walking ? route.MotionAnimationIndex : DirectionalWalkAnimation(desiredDirection);
        route.MotionFrame = walking ? route.MotionFrame : 0.0f;
        route.MotionPracticeFrame = walking ? route.MotionPracticeFrame : 0.0f;
    }
    if (route.MotionAnimationIndex == 19 || route.MotionAnimationIndex == 22) {
        const auto startClip = ResolveWalkAnimation(world, person, route.MotionAnimationIndex);
        if (HasRootMotion(startClip) &&
            route.MotionPracticeFrame >=
                static_cast<float>(startClip->StandardRootMotionSamples()->size()) * StartTransitionProgress) {
            route.MotionAnimationIndex =
                (*person)[ObjectData::WalkStyle] == 1 ? std::int16_t{21} : std::int16_t{20};
            route.MotionFrame = 0.0f;
            route.MotionPracticeFrame = 0.0f;
            person->AnimatorControlState = (*person)[ObjectData::WalkStyle] == 1 ? 10 : 9;
            person->AnimatorGaitEntryState = 1;
            person->AnimatorPoolTransitionState = 1;
            person->NativeRoute = route;
        }
    }

    const auto clip = ResolveWalkAnimation(world, person, route.MotionAnimationIndex);
    if (!HasRootMotion(clip)) {
        Trace(world, person, anchor->Id, route.Destination, "walk-skill-missing",
              Base::format("standard animation {} has no root-motion samples", route.MotionAnimationIndex));
        return EndFollowAndClearRoute(world, person, route, frame);
    }
    const auto samples = clip->StandardRootMotionSamples();
    const int sampleCount = static_cast<int>(samples->size());
    const bool turnPractice = person->AnimatorControlState == 4 || person->AnimatorControlState == 5;
    const float playbackScale = turnPractice && route.TurnRootPracticeScale ? *route.TurnRootPracticeScale
                                                                            : person->AnimatorWalkingScale;
    route.MotionPlaybackScale = playbackScale;
    const float effectivePlaybackScale = playbackScale;
    const bool oneShot = turnPractice || (route.MotionAnimationIndex >= 4 && route.MotionAnimationIndex <= 18);
    // Root motion advances every tick even when bone poses are skipped, so animation phase calculation
    // must measure elapsed time since the last full evaluation when full updates resume.
    const float practiceApplyMils = static_cast<float>(person->AnimatorMilliseconds) + AnimatorTickMilliseconds;
    const float elapsedPracticeMils =
        person->AnimationPlayback && person->AnimationPlayback->LastPracticeApplyMils
            ? practiceApplyMils - static_cast<float>(*person->AnimationPlayback->LastPracticeApplyMils)
            : AnimatorTickMilliseconds;
    const float practiceFrameDelta =
        clip->DurationMilliseconds > 0.0f
            ? static_cast<float>(sampleCount) * elapsedPracticeMils * effectivePlaybackScale /
                  clip->DurationMilliseconds
            : AnimationFramesPerTick * (elapsedPracticeMils / AnimatorTickMilliseconds) * effectivePlaybackScale;
    const float frameDelta =
        oneShot ? LotSupport::Min(practiceFrameDelta,
                                  LotSupport::Max(0.0f, static_cast<float>(sampleCount) - route.MotionFrame))
                : practiceFrameDelta;
    const float targetDxNow = static_cast<float>(targetX) - motionX;
    const float targetDyNow = static_cast<float>(targetY) - motionY;
    const float targetDistanceNow = std::sqrt(targetDxNow * targetDxNow + targetDyNow * targetDyNow);
    float movedX = motionX;
    float movedY = motionY;
    const bool activeFollowPlacement = route.AnimatorFollowState == 2;
    const bool arrived = activeFollowPlacement && (targetDistanceNow <= 0.0001f ||
                                                   (person->Position.X == targetX && person->Position.Y == targetY));

    const int movedXInteger = FTileIntegerCoordinate(movedX);
    const int movedYInteger = FTileIntegerCoordinate(movedY);
    const auto nearestRoutePoint = FindNearestRoutePoint(path, movedXInteger, movedYInteger);
    ObjectPosition movedPosition =
        nearestRoutePoint
            ? ObjectPosition{nearestRoutePoint->X, nearestRoutePoint->Y, person->Position.Height}
            : ObjectPosition{movedXInteger, movedYInteger, person->Position.Height};
    if (movedX != motionX || movedY != motionY) {
        person->AnimatorProjectedRootStepX = movedX - motionX;
        person->AnimatorProjectedRootStepY = movedY - motionY;
    }
    const ObjectPosition positionBefore = person->Position;
    const bool captureWaypointSnapshot = CanCaptureRouteSnapshot(world, route);
    if (captureWaypointSnapshot) {
        route.DiagnosticSnapshotCount = route.DiagnosticSnapshotCount + 1;
        person->NativeRoute = route;
        const std::string head = Base::format("owner={}; next=({},{})@({},{}); ", FrameText(route.OwnerFrame),
                                             next.TileX, next.TileY, targetX, targetY);
        Trace(world, person, anchor->Id, route.Destination, "waypoint-world-before",
              head + RouteWorldSnapshot(world, person, positionBefore, movedPosition));
    }
    ObjectPosition canPlacePosition = movedPosition;
    if (canPlacePosition.Height == 0) canPlacePosition.Height = 1;
    if (route.AnimatorFollowState == 2)
        (*person)[ObjectData::Direction] = QuantizeRootDirection(person->AnimatorRootDirection.value_or(
            static_cast<float>((*person)[ObjectData::Direction])));
    const bool accepted =
        !activeFollowPlacement || CanPlaceArrival(world, person, anchor, *route.Slot, canPlacePosition, stack);
    if (!accepted && world.CaptureExecutionTrace)
        Trace(world, person, anchor->Id, route.Destination, "follow-placement-rejected",
              Base::format("follow={}; control={}; ", route.AnimatorFollowState, person->AnimatorControlState) +
                  Base::format("position=({},{},{}); ", canPlacePosition.X, canPlacePosition.Y,
                              canPlacePosition.Height) +
                  Base::format("failure={}; portalFailure={}", world.LastPlacementFailureCode,
                              world.LastPortalPlacementFailureCode));
    if (!accepted) {
        movedPosition = positionBefore;
        movedX = static_cast<float>(positionBefore.X);
        movedY = static_cast<float>(positionBefore.Y);
    }
    if (activeFollowPlacement) {
        world.PlaceObject(person, movedPosition, stack);
        world.RefreshPersonRoomStateAfterMovement(person);
    }
    if (world.CaptureExecutionTrace)
        Trace(world, person, anchor->Id, route.Destination,
              activeFollowPlacement ? "waypoint-placement" : "follow-pending",
              Base::format("owner={}; next=({},{})@({},{}); ", FrameText(route.OwnerFrame), next.TileX, next.TileY,
                          targetX, targetY) +
                  Base::format("follow={}; control={}; skill={}; fade={}; ", route.AnimatorFollowState,
                              person->AnimatorControlState, route.MotionAnimationIndex, route.LocomotionFadeEndMils) +
                  Base::format("clip={}; markers={}/{}; ", clip->Name, MarkerText(clip->LocomotionMarkerOne),
                              MarkerText(clip->LocomotionMarkerTwo)) +
                  Base::format("before=({},{},{}); ", positionBefore.X, positionBefore.Y, positionBefore.Height) +
                  Base::format("after=({},{},{})", person->Position.X, person->Position.Y, person->Position.Height));
    if (captureWaypointSnapshot) {
        const std::string head = Base::format("owner={}; next=({},{})@({},{}); ", FrameText(route.OwnerFrame),
                                             next.TileX, next.TileY, targetX, targetY);
        Trace(world, person, anchor->Id, route.Destination, "waypoint-world-after",
              head + RouteWorldSnapshot(world, person, positionBefore, person->Position));
    }

    if (!accepted) {
        if (!route.LookTowardsFollow) (*person)[PersonData::RouteResult] = 1;
        route.MotionX = movedX;
        route.MotionY = movedY;
        route.FailureReason = 1;
        if (route.AnimatorFollowState == 1 || route.AnimatorFollowState == -1) {
            RouteState rejected = route;
            rejected.EndFollowPending = true;
            rejected.FollowPlacementRejected = true;
            person->NativeRoute = std::move(rejected);
            return PrimitiveResult::Stop;
        }
        if (route.LookTowardsFollow) {
            route.AnimatorFollowState = 3;
            person->NativeRoute = route;
            CompleteEndFollow(world, person, route);
            ClearRoute(person);
            person->AnimatorRootX.reset();
            person->AnimatorRootY.reset();
            frame.SetWaiting(false);
            return PrimitiveResult::True;
        }
        route.AnimatorFollowState = 3;
        person->NativeRoute = route;
        CompleteEndFollow(world, person, route);
        person->AnimatorRootX.reset();
        person->AnimatorRootY.reset();
        return FinishRouteFailure(world, person, route, frame, stack, 1);
    }

    const bool oneShotEnded = oneShot && route.MotionFrame + frameDelta >= static_cast<float>(sampleCount);
    const bool standingAdjustEnded =
        oneShotEnded && !turnPractice && route.MotionAnimationIndex >= 11 && route.MotionAnimationIndex <= 18;
    if (standingAdjustEnded) {
        (*person)[ObjectData::Direction] = route.MotionDirection;
        person->AnimatorRootDirection = static_cast<float>(route.MotionDirection);
        person->RefreshFootprintBounds();
    }
    std::int16_t nextAnimationIndex = route.MotionAnimationIndex;
    if (!turnPractice) {
        if (route.MotionAnimationIndex >= 4 && route.MotionAnimationIndex <= 18)
            nextAnimationIndex = (*person)[ObjectData::WalkStyle] == 1 ? std::int16_t{22} : std::int16_t{19};
        else if (route.MotionAnimationIndex == 19)
            nextAnimationIndex = 20;
        else if (route.MotionAnimationIndex == 22)
            nextAnimationIndex = 21;
    }
    const float nextFrame = oneShotEnded ? 0.0f
                            : oneShot    ? route.MotionFrame + frameDelta
                                         : std::fmod(route.MotionFrame + frameDelta, static_cast<float>(sampleCount));
    const float nextPracticeFrame =
        oneShotEnded && !turnPractice ? 0.0f
        : world.AvatarAnimationRootOnly
            ? route.MotionPracticeFrame
        : turnPractice || route.MotionAnimationIndex == 19 || route.MotionAnimationIndex == 22
            ? LotSupport::Min(static_cast<float>(sampleCount), route.MotionPracticeFrame + frameDelta)
            : std::fmod(route.MotionPracticeFrame + frameDelta, static_cast<float>(sampleCount));
    route.MotionAnimationIndex =
        oneShotEnded && !turnPractice ? nextAnimationIndex : route.MotionAnimationIndex;
    route.MotionFrame = oneShotEnded && turnPractice ? route.MotionFrame + frameDelta : nextFrame;
    route.MotionPracticeFrame = nextPracticeFrame;
    route.MotionX = movedX;
    route.MotionY = movedY;
    person->AnimatorRootX = movedX;
    person->AnimatorRootY = movedY;
    if (standingAdjustEnded) {
        person->AnimatorControlState = (*person)[ObjectData::WalkStyle] == 1 ? 11 : 6;
        person->AnimatorGaitEntryState = 0;
        person->AnimatorPoolTransitionState = 0;
        const auto startClip = ResolveWalkAnimation(world, person, nextAnimationIndex);
        if (startClip && startClip->StandardDistance > 0.0f) {
            const float angle = (person->AnimatorRootDirection.value_or(
                                     static_cast<float>((*person)[ObjectData::Direction])) +
                                 6.0f) *
                                (Pi / 4.0f);
            const float startDistance = startClip->StandardDistance * (16.0f / 3.0f);
            route.StartRootOriginX = movedX;
            route.StartRootOriginY = movedY;
            route.StartRootTargetX = movedX + std::cos(angle) * startDistance;
            route.StartRootTargetY = movedY + std::sin(angle) * startDistance;
        }
    }
    if (route.LookTowardsFollow && arrived && next.IsDestination) {
        route.AnimatorFollowState = 3;
        person->NativeRoute = route;
        CompleteEndFollow(world, person, route);
        ClearRoute(person);
        frame.SetWaiting(false);
        return PrimitiveResult::True;
    }
    if (arrived && next.IsDestination) {
        const bool wasEndFollowPending = route.EndFollowPending;
        route.AnimatorFollowState = 3;
        person->NativeRoute = route;
        CompleteEndFollow(world, person, route);
        if (!wasEndFollowPending) {
            (*person)[PersonData::RouteResult] = 0;
            ApplyRoutePlacement(world, person, anchor, route.Destination, *route.Slot, stack);
            SetRouteEntryFlags(world, person, anchor, route);
            CommitArrivalHeading(person, route);
        }
        Trace(world, person, anchor->Id, route.Destination, "waypoint", std::nullopt);
        if (wasEndFollowPending)
            return FinishRouteFailure(world, person, route, frame, stack,
                                      route.FailureReason != 0 ? route.FailureReason : std::int16_t{1});
        ClearRoute(person);
        frame.SetWaiting(false);
        return PrimitiveResult::True;
    }
    if (arrived) {
        if (route.LookTowardsFollow) {
            const int nextIndex = route.FollowWaypointIndex + 1;
            const RoutePath followPath = route.FollowPath;
            if (!followPath || nextIndex >= static_cast<int>(followPath->size()))
                return EndFollowAndClearRoute(world, person, route, frame, stack);
            const RouteWaypoint followTarget = LotSupport::At(*followPath, nextIndex);
            route.FollowWaypointIndex = nextIndex;
            route.MotionTargetPathIndex = nextIndex;
            route.MotionTargetTileX = followTarget.TileX;
            route.MotionTargetTileY = followTarget.TileY;
            route.MotionTargetX = followTarget.X;
            route.MotionTargetY = followTarget.Y;
            route.MotionTargetIsDestination = followTarget.IsDestination;
            route.MotionPath = followPath;
            route.MotionX = static_cast<float>(targetX);
            route.MotionY = static_cast<float>(targetY);
        } else {
            const int nextIndex = std::max(1, route.MotionTargetPathIndex) + 1;
            if (nextIndex < pathCount) {
                const RouteWaypoint following = path[static_cast<std::size_t>(nextIndex)];
                route.MotionTargetPathIndex = nextIndex;
                route.MotionTargetTileX = following.TileX;
                route.MotionTargetTileY = following.TileY;
                route.MotionTargetX = following.X;
                route.MotionTargetY = following.Y;
                route.MotionTargetIsDestination = following.IsDestination;
                route.MotionPath = pathReference;
                route.MotionX = static_cast<float>(targetX);
                route.MotionY = static_cast<float>(targetY);
            }
        }
        Trace(world, person, anchor->Id, route.Destination, "waypoint", std::nullopt);
    }
    person->NativeRoute = route;
    auto practiceClip = ResolveWalkAnimation(world, person, route.MotionAnimationIndex);
    if (!practiceClip) practiceClip = clip;
    const auto practiceRootSamples = practiceClip->StandardRootMotionSamples();
    const int practiceSamples =
        practiceRootSamples ? static_cast<int>(practiceRootSamples->size()) : sampleCount;
    ShowWalkSkill(world, person, practiceClip, nextPracticeFrame, practiceSamples);
    return PrimitiveResult::Stop;
}

void RouteExecutor::ShowWalkSkill(SimulationWorld& world, XPerson* person,
                                  const std::shared_ptr<const AvatarAnimationClip>& clip, float routeFrame,
                                  int sampleCount) {
    bool loop = true;
    std::optional<std::int16_t> currentSkill;
    if (person->NativeRoute) {
        const std::int16_t index = person->NativeRoute->MotionAnimationIndex;
        currentSkill = index;
        loop = !((index >= 4 && index <= 19) || index == 22);
    }
    std::shared_ptr<AvatarAnimationPlayback> playback = person->AnimationPlayback;
    if (!playback || !playback->RouteDriven || playback->Clip->Name != clip->Name) {
        playback = std::make_shared<AvatarAnimationPlayback>(clip, false, loop, person->AnimatorMilliseconds);
        playback->RouteDriven = true;
        playback->Interruptible = true;
        world.BeginPrimaryAnimation(person, playback);
    }
    if (currentSkill) person->AnimatorCurrentSkill = *currentSkill;
    float scale = 0;
    const bool turning = person->AnimatorControlState == 4 || person->AnimatorControlState == 5;
    if (turning && person->NativeRoute && person->NativeRoute->TurnRootPracticeScale &&
        Base::IsFinite(*person->NativeRoute->TurnRootPracticeScale) && *person->NativeRoute->TurnRootPracticeScale > 0.0f)
        scale = *person->NativeRoute->TurnRootPracticeScale;
    else
        scale = Base::IsFinite(person->AnimatorWalkingScale) && person->AnimatorWalkingScale > 0.0f
                    ? person->AnimatorWalkingScale
                    : 1.0f;
    playback->SetPracticeScale(playback->Backwards ? -scale : scale);
    const float nextPlaybackFrame = LotSupport::Min(
        routeFrame * static_cast<float>(clip->FrameCount) / static_cast<float>(std::max(sampleCount, 1)),
        static_cast<float>(clip->FrameCount) - 0.001f);
    playback->AdvanceRouteFrame(nextPlaybackFrame, !world.AvatarAnimationRootOnly);
}

std::shared_ptr<const AvatarAnimationClip> RouteExecutor::ResolveWalkAnimation(SimulationWorld& world, XPerson* person,
                                                                               int standardIndex) {
    const bool isPet = person->AnimatorBodyStringMode >= 2 || ((*person)[PersonData::Gender] & 6) != 0;
    const bool child = !isPet && (*person)[PersonData::PersonAge] <= 17;
    std::shared_ptr<const AvatarAnimationClip> clip;
    std::uint32_t personGuid = 0;
    if (person->TypeRecord) {
        personGuid = static_cast<std::uint32_t>(person->TypeRecord->Key);
        if (const auto* customClip = world.CustomWalkAvatarAnimationTable.Find({personGuid, standardIndex}))
            clip = *customClip;
    }

    if (!isPet && person->AnimatorPoolTile) {
        const std::uint16_t poolTable =
            child ? std::uint16_t{160}
                  : static_cast<std::uint16_t>(158 + ((*person)[PersonData::Gender] & 1));
        if (const auto* poolClip = world.StandardWalkFallbackAnimationTable.Find({poolTable, standardIndex}))
            return *poolClip;
    }
    if (clip) return clip;
    if (isPet) {
        const std::uint32_t templateGuid = person->AnimatorBodyStringMode == 2 || person->AnimatorBodyStringMode == 3 ||
                                                   ((*person)[PersonData::Gender] & 2) != 0
                                               ? 0x4A70DF92u
                                               : 0x7BEA0977u;
        if (const auto* found = world.CustomWalkAvatarAnimationTable.Find({templateGuid, standardIndex}))
            return *found;
        if (world.CustomWalkAvatarAnimationTable.Any()) return nullptr;
    } else if (personGuid != 0) {
        const auto* customStand = world.CustomWalkAvatarAnimationTable.Find({personGuid, 3});
        const auto startsWith = [](const std::string& name, std::string_view prefix) {
            return name.size() >= prefix.size() &&
                   Base::EqualsOrdinalIgnoreCase(std::string_view(name).substr(0, prefix.size()), prefix);
        };
        if (customStand != nullptr && !startsWith((*customStand)->Name, "a2o-") &&
            !startsWith((*customStand)->Name, "c2o-"))
            return nullptr;
    }

    const std::uint16_t fallbackTable =
        child ? std::uint16_t{151} : static_cast<std::uint16_t>(152 + ((*person)[PersonData::Gender] & 1));
    if (const auto* found = world.StandardWalkFallbackAnimationTable.Find({fallbackTable, standardIndex}))
        return *found;
    return world.StandardWalkFallbackAnimationTable.GetValueOrDefault({std::uint16_t{150}, standardIndex});
}

std::int16_t RouteExecutor::DirectionalWalkAnimation(std::int16_t direction) {
    switch (direction) {
        case 0: return 18;
        case 1: return 17;
        case 2: return 15;
        case 3: return 13;
        case 4: return 11;
        case 5: return 12;
        case 6: return 14;
        case 7: return 16;
        default: return 15;
    }
}

float RouteExecutor::RouteStepDistance(float standardDistance, float skillDurationMilliseconds, float practiceScale,
                                       float elapsedMilliseconds) {
    const float practiceDuration = skillDurationMilliseconds / practiceScale;
    const float ticksPerPractice = practiceDuration / elapsedMilliseconds;
    const float skillDistancePerTile = standardDistance / 3.0f;
    return (16.0f * skillDistancePerTile) / ticksPerPractice;
}

std::optional<TilePoint> RouteExecutor::FindNearestRoutePoint(const Path& path, int x, int y) {
    const auto nearest = FindNearestRouteSegment(path, x, y);
    if (!nearest) return std::nullopt;
    return TilePoint{nearest->X, nearest->Y};
}

std::optional<RouteExecutor::RouteSegmentPoint> RouteExecutor::FindNearestRouteSegment(
    const Path& path, int x, int y, int firstSegment, std::optional<int> lastSegmentOverride) {
    const int count = static_cast<int>(path.size());
    const int lastSegment = std::min(count - 2, lastSegmentOverride.value_or(count - 2));
    firstSegment = std::max(0, firstSegment);
    if (lastSegment < 0) return std::nullopt;
    if (firstSegment > lastSegment) return std::nullopt;

    const RouteWaypoint& first = LotSupport::At(path, firstSegment);
    int bestX = first.X;
    int bestY = first.Y;
    const int bestDx = bestX - x;
    const int bestDy = bestY - y;
    std::int64_t bestDistanceSquared =
        static_cast<std::int64_t>(bestDx) * bestDx + static_cast<std::int64_t>(bestDy) * bestDy;
    int bestSegmentIndex = -1;
    for (int index = firstSegment; index <= lastSegment; index++) {
        const RouteWaypoint& start = path[static_cast<std::size_t>(index)];
        const RouteWaypoint& end = path[static_cast<std::size_t>(index + 1)];
        const int dx = start.X - end.X;
        const int dy = start.Y - end.Y;
        const float lengthSquared = std::fma(static_cast<float>(dy), static_cast<float>(dy),
                                             static_cast<float>(dx) * static_cast<float>(dx));
        if (lengthSquared == 0.0f) continue;

        const float numerator = std::fma(static_cast<float>(y - end.Y), static_cast<float>(dy),
                                         static_cast<float>(x - end.X) * static_cast<float>(dx));
        const float amount = std::clamp(numerator / lengthSquared, 0.0f, 1.0f);
        const int projectedX = LotSupport::ToInt32(
            std::fma(amount, static_cast<float>(dx), static_cast<float>(end.X)));
        const int projectedY = LotSupport::ToInt32(
            std::fma(amount, static_cast<float>(dy), static_cast<float>(end.Y)));
        const int projectedDx = projectedX - x;
        const int projectedDy = projectedY - y;
        const std::int64_t distanceSquared = static_cast<std::int64_t>(projectedDx) * projectedDx +
                                             static_cast<std::int64_t>(projectedDy) * projectedDy;
        if (distanceSquared >= bestDistanceSquared) continue;
        bestDistanceSquared = distanceSquared;
        bestX = projectedX;
        bestY = projectedY;
        bestSegmentIndex = index;
    }

    return RouteSegmentPoint{bestX, bestY, bestSegmentIndex};
}

void RouteExecutor::TickStandingStartRootInterpolation(SimulationWorld& world, XPerson* person) {
    const int startSkill = person->AnimatorControlState == 6    ? 19
                           : person->AnimatorControlState == 11 ? 22
                                                                : -1;
    if (startSkill < 0 || !person->NativeRoute) return;
    RouteState route = *person->NativeRoute;
    if (route.MotionAnimationIndex != startSkill || !route.StartRootOriginX || !route.StartRootOriginY ||
        !route.StartRootTargetX || !route.StartRootTargetY)
        return;
    const float originX = *route.StartRootOriginX;
    const float originY = *route.StartRootOriginY;
    const float targetX = *route.StartRootTargetX;
    const float targetY = *route.StartRootTargetY;
    const auto clip = ResolveWalkAnimation(world, person, startSkill);
    const auto samples = clip ? clip->StandardRootMotionSamples() : nullptr;
    const int sampleCount = samples ? static_cast<int>(samples->size()) : 0;
    if (sampleCount <= 0) return;
    const float phase = route.MotionPracticeFrame / static_cast<float>(sampleCount);
    if (phase >= 1.0f) return;
    const float rootX = originX + (targetX - originX) * phase;
    const float rootY = originY + (targetY - originY) * phase;
    person->AnimatorRootX = rootX;
    person->AnimatorRootY = rootY;
    route.MotionX = rootX;
    route.MotionY = rootY;
    person->NativeRoute = std::move(route);
}

RouteExecutor::StepOffset RouteExecutor::StandingAdjustLocalStepFtiles(const AvatarAnimationClip& clip,
                                                                       float bodyScale) {
    const float scale = Base::IsFinite(bodyScale) && bodyScale > 0.0f ? bodyScale : 1.0f;
    if (const auto samples = clip.StandardRootMotionSamples(); samples && samples->size() > 1) {
        const Base::Vector3& last = samples->back();
        const Base::Vector3& first = samples->front();
        const float deltaX = last.X - first.X;
        const float deltaZ = last.Z - first.Z;
        if (std::fabs(deltaX) > 0.0001f || std::fabs(deltaZ) > 0.0001f)
            return StepOffset{deltaX * scale, deltaZ * scale};
    }
    constexpr float lotUnitsPerSkillUnit = 16.0f / 3.0f;
    const Base::Vector3 offset = clip.StandardOffset();
    return StepOffset{offset.X * lotUnitsPerSkillUnit * scale, offset.Z * lotUnitsPerSkillUnit * scale};
}

RouteExecutor::RootPoint RouteExecutor::TurnRootTarget(float targetX, float targetY, float facingAngle,
                                                       float localStepFtilesX, float localStepFtilesZ) {
    const float cosine = std::cos(facingAngle);
    const float sine = std::sin(facingAngle);
    const float lotStepX = -localStepFtilesX * sine + localStepFtilesZ * cosine;
    const float lotStepY = localStepFtilesX * cosine + localStepFtilesZ * sine;
    return RootPoint{targetX - lotStepX, targetY - lotStepY};
}

bool RouteExecutor::HasExplicitArrivalHeading(const RouteState& route) {
    return route.LookTowardsHeading.has_value() ||
           (!route.LookTowardsFollow && !route.DirectPositionRequest && route.Slot->Facing != -3);
}

void RouteExecutor::CommitArrivalHeading(XPerson* person, const RouteState& route) {
    const float heading =
        HasExplicitArrivalHeading(route)
            ? ArrivalHeading(route)
            : static_cast<float>(QuantizeRootDirection(person->AnimatorRootDirection.value_or(
                  static_cast<float>((*person)[ObjectData::Direction]))));
    (*person)[ObjectData::Direction] = AvatarDirection::ToObjectDirection(heading);
    person->AnimatorRootDirection = heading;
}

float RouteExecutor::ArrivalHeading(const RouteState& route) {
    if (route.LookTowardsFollow)
        return route.LookTowardsHeading ? *route.LookTowardsHeading : static_cast<float>(route.ArrivalFacing);
    if (!route.DirectPositionRequest && route.Slot->Facing != -3) return static_cast<float>(route.ArrivalFacing);
    if (route.MotionPath && route.MotionPath->size() >= 2) {
        const Path& path = *route.MotionPath;
        const RouteWaypoint& last = path[path.size() - 1];
        const RouteWaypoint& previous = path[path.size() - 2];
        const int dx = last.X - previous.X;
        const int dy = last.Y - previous.Y;
        if (dx != 0 || dy != 0) return AvatarDirection::Toward(static_cast<float>(dx), static_cast<float>(dy));
    }
    return static_cast<float>(route.ArrivalFacing);
}

bool RouteExecutor::TryStartDoorDressing(SimulationWorld& world, XPerson* person, TreeStack& stack) {
    const auto seasons = world.FanSeasons;
    std::int16_t outfit = 0;
    if (!seasons || !seasons->TakeDoorOutfit(person, outfit)) return false;
    if (!person->TypeRecord || !person->TypeRecord->BehaviorScope) return false;
    const auto scope = person->TypeRecord->BehaviorScope;
    const std::int16_t stackObjectKey = person->StackObjectKey();
    const std::array<std::int16_t, 4> parameters{outfit, 0, 0, 0};
    const std::int16_t codeOwner = world.ResolveCodeOwner(person, scope);
    return stack.PushFor(scope, stackObjectKey, DressInSpecifiedOutfitTree, parameters, codeOwner);
}

}  // namespace SimsEngine::Simulation
