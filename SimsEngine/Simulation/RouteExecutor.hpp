#pragma once

#include <climits>
#include <cmath>
#include <deque>
#include <ranges>
#include <span>

#include "SimsEngine/Simulation/ObjectPosition.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/World/LotSupport.hpp"

namespace SimsEngine::Simulation {

struct FootprintBounds;

// (int X, int Y)
struct TilePoint {
    int X = 0;
    int Y = 0;
    friend bool operator==(const TilePoint&, const TilePoint&) = default;
};

// RouteExecutor.RouteWaypoint in the C#; RouteExecutor::RouteWaypoint names it too.
struct RouteWaypoint {
    int TileX = 0;
    int TileY = 0;
    int X = 0;
    int Y = 0;
    int CellCenterX = 0;
    int CellCenterY = 0;
    bool IsDestination = false;
    friend bool operator==(const RouteWaypoint&, const RouteWaypoint&) = default;
};

using RoutePath = std::shared_ptr<const std::vector<RouteWaypoint>>;

struct RouteState {
    std::int16_t AnchorObjectId = 0;
    ObjectPosition Destination{};
    std::shared_ptr<RoutingSlotRequest> Slot;
    std::int16_t PendingPortalId = 0;
    int PortalCallerDepth = -1;
    std::shared_ptr<StackFrame> OwnerFrame;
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
    int WaypointTileX = -1;
    int WaypointTileY = -1;
    int WaypointX = INT_MIN;
    int WaypointY = INT_MIN;
    int WaypointCellCenterX = INT_MIN;
    int WaypointCellCenterY = INT_MIN;
    int MotionTargetTileX = -1;
    int MotionTargetTileY = -1;
    int MotionTargetX = INT_MIN;
    int MotionTargetY = INT_MIN;
    bool MotionTargetIsDestination = false;
    float MotionFrame = 0.0f;
    float MotionPracticeFrame = 0.0f;
    float MotionX = NAN;
    float MotionY = NAN;
    float MotionPlaybackScale = 1.0f;
    std::int16_t MotionAnimationIndex = -1;
    std::int16_t MotionDirection = -1;
    bool StandChecked = false;
    int PendingStandDepth = -1;
    int AnimatorFollowState = 1;
    bool EndFollowPending = false;
    bool FollowPlacementRejected = false;
    int LocomotionFadeEndMils = 0;
    int PendingFailureFeedbackDepth = -1;
    std::int16_t FailureReason = 0;
    // Members declared in the record body.
    RoutePath MotionPath;
    int MotionTargetPathIndex = -1;
    RoutePath FollowPath;
    int FollowWaypointIndex = 0;
    bool LookTowardsFollow = false;
    std::optional<float> LookTowardsHeading;
    bool BeginFollowPendingTick = false;
    bool AwaitingBeginFollow = false;
    bool EndFollowOnArrival = false;
    bool PoolSwimExitPending = false;
    std::optional<float> PoolSwimExitRootX;
    std::optional<float> PoolSwimExitRootY;
    std::optional<float> PoolSwimExitDirection;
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
    std::optional<float> TransitionTargetX;
    std::optional<float> TransitionTargetY;
    std::int16_t EntryFlags = 0;
    std::int16_t ChairObjectId = 0;
    int PendingSitDepth = -1;
};

class RouteExecutor {
public:
    using RouteWaypoint = Simulation::RouteWaypoint;
    using Path = std::vector<RouteWaypoint>;

    // ---- RouteExecutor.cs ----
    struct SelectedRouteGoal {
        ObjectPosition Position{};
        std::int16_t SearchDirection = 0;
        std::int16_t EntryFlags = 0;
        std::int16_t ChairObjectId = 0;
    };

private:
    struct RouteGoalCandidate {
        ObjectPosition Position{};
        double Cost = 0;
        std::int16_t SearchDirection = 0;
        std::int16_t EntryFlags = 0;
        std::int16_t ChairObjectId = 0;
    };

public:
    struct StepOffset {
        float LocalX = 0;
        float LocalZ = 0;
    };
    struct RootPoint {
        float X = 0;
        float Y = 0;
    };

    static PrimitiveResult BeginLookTowardsFollow(SimulationWorld& world, XPerson* person, StackFrame& frame,
                                                  std::span<const ObjectPosition> points);
    static PrimitiveResult BeginDirectWalkFollow(SimulationWorld& world, XPerson* person, StackFrame& frame,
                                                 std::span<const ObjectPosition> points);

private:
    static constexpr float AnimationFramesPerTick = 1.2f;
    static constexpr float AnimatorTickMilliseconds = 42.0f;
    static constexpr float StartTransitionProgress = 0.95f;
    static constexpr std::uint32_t BypassWallsAndRoomsFlag = 0x0800u;
    static constexpr float MinRoomRankPortalCost = 1001.0f;
    static constexpr float MaxRoomRankPortalCost = 1100.0f;
    static constexpr float UsedPortalRouteCost = 1101.0f;
    static constexpr float UnreachablePortalRouteCost = 10000.0f;

public:
    static PrimitiveResult Start(SimulationWorld& world, XObject* me, StackFrame& frame, XObject* anchor,
                                 const std::shared_ptr<RoutingSlotRequest>& slot, TreeStack* stack);
    static PrimitiveResult StartDirectPosition(SimulationWorld& world, XPerson* person, StackFrame& frame,
                                               ObjectPosition destination, TreeStack* stack);
    static bool CancelDirectPosition(SimulationWorld& world, XPerson* person, StackFrame& ownerFrame);

private:
    static PrimitiveResult StartResolved(SimulationWorld& world, XPerson* person, StackFrame& frame, XObject* anchor,
                                         const std::shared_ptr<RoutingSlotRequest>& slot, ObjectPosition destination,
                                         TreeStack* stack, bool directPositionRequest = false,
                                         std::optional<std::int16_t> routeSearchDirection = std::nullopt,
                                         std::int16_t routeEntryFlags = 0, std::int16_t chairObjectId = 0);

public:
    static PrimitiveResult Continue(SimulationWorld& world, XObject* me, StackFrame& frame, TreeStack* stack);
    static void ShowWalkSkill(SimulationWorld& world, XPerson* person,
                              const std::shared_ptr<const AvatarAnimationClip>& clip, float routeFrame, int sampleCount);
    static std::shared_ptr<const AvatarAnimationClip> ResolveWalkAnimation(SimulationWorld& world, XPerson* person,
                                                                           int standardIndex);
    static std::int16_t DirectionalWalkAnimation(std::int16_t direction);
    static float RouteStepDistance(float standardDistance, float skillDurationMilliseconds, float practiceScale,
                                   float elapsedMilliseconds);
    static std::optional<TilePoint> FindNearestRoutePoint(const Path& path, int x, int y);

private:
    struct RouteSegmentPoint {
        int X = 0;
        int Y = 0;
        int SegmentIndex = 0;
    };
    static std::optional<RouteSegmentPoint> FindNearestRouteSegment(const Path& path, int x, int y,
                                                                    int firstSegment = 0,
                                                                    std::optional<int> lastSegmentOverride = std::nullopt);

public:
    static int FTileIntegerCoordinate(float coordinate) { return World::LotSupport::ToInt32(coordinate + 0.5f); }
    static int TickRootIntegerCoordinate(float coordinate) { return World::LotSupport::ToInt32(coordinate); }
    static void TickStandingStartRootInterpolation(SimulationWorld& world, XPerson* person);
    static StepOffset StandingAdjustLocalStepFtiles(const AvatarAnimationClip& clip, float bodyScale = 1.0f);
    static RootPoint TurnRootTarget(float targetX, float targetY, float facingAngle, float localStepFtilesX,
                                    float localStepFtilesZ);
    static bool HasExplicitArrivalHeading(const RouteState& route);

private:
    static void CommitArrivalHeading(XPerson* person, const RouteState& route);

public:
    static float ArrivalHeading(const RouteState& route);

private:
    static constexpr std::int16_t DressInSpecifiedOutfitTree = 486;
    static bool TryStartDoorDressing(SimulationWorld& world, XPerson* person, TreeStack& stack);

    // ---- RouteExecutor.GoalsAndPathfinding.cs ----
    struct PortalCost {
        XObject* Portal = nullptr;
        float Cost = 0;
    };

public:
    static std::optional<SelectedRouteGoal> SelectDestination(SimulationWorld& world, XPerson* person, XObject* anchor,
                                                              const std::shared_ptr<RoutingSlotRequest>& slot,
                                                              TreeStack* stack = nullptr);

private:
    static PortalCost PreviewPortalForDestination(SimulationWorld& world, XPerson* person, XObject* destination,
                                                  std::uint16_t currentRoom, std::uint16_t destinationRoom);
    static std::vector<RouteGoalCandidate> SampleRouteCandidates(SimulationWorld& world,
                                                                 const std::vector<RouteGoalCandidate>& candidates,
                                                                 int capacity);

public:
    static int AuthoredRouteCandidateCapacity(SimulationWorld& world, XPerson* person);

private:
    static std::vector<RouteGoalCandidate> AuthoredRouteSlotCandidates(SimulationWorld& world, XPerson* person,
                                                                       XObject* anchor, ObjectPosition center,
                                                                       const std::shared_ptr<RoutingSlotRequest>& slot,
                                                                       std::int16_t orientation);
    static XObject* FindChairAtTile(SimulationWorld& world, int tileX, int tileY, int level);
    static bool IsSeatedChairMatchingSlot(SimulationWorld& world, XPerson* person, XObject* anchor,
                                          const RoutingSlotRequest& slot, XObject* seat,
                                          std::int16_t& matchedWorldSector);
    static std::uint32_t RouteMaskAt(SimulationWorld& world, const World::RoomMap& map, int worldX, int worldY);
    static void TraceCandidate(SimulationWorld& world, XPerson* person, XObject* anchor, ObjectPosition candidate,
                               bool accepted, std::uint32_t slotFlags);
    static bool Walkable(SimulationWorld& world, XPerson* person, XObject* anchor, ObjectPosition position,
                         const RoutingSlotRequest* destinationSlot = nullptr, bool writeCandidateResults = true,
                         TreeStack* stack = nullptr, std::optional<std::int16_t> candidateSector = std::nullopt);
    static bool IsWalkableCandidate(SimulationWorld& world, XPerson* person, XObject* anchor, ObjectPosition position,
                                    const RoutingSlotRequest* destinationSlot, TreeStack* stack,
                                    std::int16_t& blockerId,
                                    std::optional<std::int16_t> candidateSector = std::nullopt);
    static std::string RouteBlockDetails(SimulationWorld& world, const World::RoomMap& map, int x, int y, int direction,
                                         bool blocked);
    static std::int16_t BlockingRootObjectId(SimulationWorld& world, XPerson* person, XObject* anchor, int x, int y,
                                             int height);

public:
    static void AskPeopleOnRouteToMove(SimulationWorld& world, XPerson* requester, XObject* anchor, const Path& path);
    static bool MoveOutOfWay(SimulationWorld& world, XPerson* blocker, int priority);

private:
    static bool HasMoveAsideAction(XPerson* person);

public:
    static std::optional<std::int16_t> RouteCrossingDirection(XPerson* person, const Path& path);

private:
    static bool SharesActiveRoute(SimulationWorld& world, XPerson* person, const Path& path);
    struct RoutePointNeighborhood {
        int Index = 0;
        TilePoint Before;
        TilePoint Point;
        TilePoint After;
    };
    static RoutePointNeighborhood ClosestRoutePoint(XPerson* person, const Path& path);
    static bool CanPlaceArrival(SimulationWorld& world, XPerson* person, XObject* anchor,
                                const RoutingSlotRequest& slot, ObjectPosition position, TreeStack* stack);
    static void ApplyRoutePlacement(SimulationWorld& world, XPerson* person, XObject* anchor,
                                    ObjectPosition destination, const RoutingSlotRequest& slot, TreeStack* stack);
    static XObject* ResolveSeatedContainer(SimulationWorld& world, XPerson* person);
    static bool TryPushSeatedStandTree(SimulationWorld& world, XPerson* person, XObject* seat, XObject* anchor,
                                       const RouteState& route, TreeStack* stack, int& callerDepth);
    static void SetRouteEntryFlags(SimulationWorld& world, XPerson* person, XObject* anchor, const RouteState& route);
    static std::int16_t LocalSectorEntryFlags(std::int16_t worldSector, std::int16_t orientation) {
        return static_cast<std::int16_t>(1 << ((worldSector - orientation) & 7));
    }
    static std::int16_t SeatExitEntryFlags(SimulationWorld& world, XPerson* person, XObject* seat, XObject* target);

    struct PartitionCell {
        int MinX = 0;
        int MinY = 0;
        int MaxX = 0;
        int MaxY = 0;
        int CenterX = 0;
        int CenterY = 0;
        std::uint16_t Room = 0;
        int Cost = 0;
    };
    struct PartitionNeighbor {
        int Id = 0;
        int X = 0;
        int Y = 0;
    };

    // Positional-constructor parameters are the fields, in the C# order.
    struct FloorPartition {
        SimulationWorld* World = nullptr;
        XPerson* Person = nullptr;
        XObject* Anchor = nullptr;
        TreeStack* Stack = nullptr;
        std::shared_ptr<const World::RoomMap> Map;
        TilePoint StartTile;
        int StartPointX = 0;
        int StartPointY = 0;
        std::uint16_t StartRoom = 0;
        int StartId = 0;
        bool AllowCrossRoom = false;
        // Deques: an array of a whole lot's cells is a few hundred KB in one piece, which the PS2's heap may not have.
        std::deque<PartitionCell> Cells;
        int CellCount = 0;
        std::vector<int> NeighborStart;
        std::deque<PartitionNeighbor> Neighbors;
        std::optional<Base::HashSet<std::int16_t>> StartOverlappingObjectKeys;
        std::shared_ptr<const std::vector<FootprintBounds>> StartOverlappingBounds;
        std::vector<std::int8_t> PlacementCache;  // set to RentClearedPlacementCache(CellCount) when built

        std::ranges::subrange<std::deque<PartitionNeighbor>::const_iterator> NeighborsOf(int id) const;
        static std::vector<std::int8_t> RentClearedPlacementCache(int count);
        void Release();
    };

public:
    struct RouteCostRect {
        int MinX = 0;
        int MinY = 0;
        int MaxX = 0;
        int MaxY = 0;
        int Cost = 0;
        std::uint16_t Room = 0;
    };
    struct RouteWallRects {
        std::shared_ptr<const World::RoomMap> Map;
        int MapRevision = 0;
        std::shared_ptr<const World::LotFoundation> Foundation;
        int FoundationRevision = 0;
        std::vector<RouteCostRect> Rects;
    };

private:
    static void AddClampedRouteCostRect(std::vector<RouteCostRect>& rects, const World::RoomMap& map, int minX, int minY,
                                        int maxX, int maxY, int cost, std::uint16_t room, int inflateX, int inflateY);
    static std::vector<RouteCostRect> StaticRouteCostRects(SimulationWorld& world,
                                                           const std::shared_ptr<const World::RoomMap>& map, int level);
    static std::unique_ptr<FloorPartition> TryBuildFloorPartition(
        SimulationWorld& world, XPerson* person, XObject* anchor, bool allowCrossRoom = true,
        TreeStack* stack = nullptr, std::optional<TilePoint> startTileOverride = std::nullopt,
        std::optional<TilePoint> startCellCenterOverride = std::nullopt);

public:
    static bool TryPath(SimulationWorld& world, XPerson* person, ObjectPosition destination, XObject* anchor, Path& path,
                        double& pathCost, bool directPositionRequest = false,
                        const RoutingSlotRequest* directSlot = nullptr, TreeStack* stack = nullptr,
                        std::optional<TilePoint> startTileOverride = std::nullopt,
                        std::optional<TilePoint> startCellCenterOverride = std::nullopt, bool allowCrossRoom = true);

private:
    static bool TryPathWithPartition(FloorPartition& partition, ObjectPosition destination, Path& path, double& pathCost);
    static bool TryClampFinalCellEntry(const PartitionCell& previousCell, const PartitionCell& endCell,
                                       TilePoint previousPoint, TilePoint destination, TilePoint& entryPoint);
    static void SmoothPartitionPath(const std::deque<PartitionCell>& cells, const std::vector<int>& nodeIds,
                                    std::vector<TilePoint>& points);
    static TilePoint FindPartitionInterface(const PartitionCell& first, const PartitionCell& second);
    static float DistanceBetweenNodeCenters(const PartitionCell& first, const PartitionCell& second);
    static bool CanCaptureRouteSnapshot(SimulationWorld& world, const RouteState& route);
    static RouteState TracePortalCallbackSnapshot(SimulationWorld& world, XPerson* person, const RouteState& route);
    static std::string RouteWorldSnapshot(SimulationWorld& world, XPerson* person, ObjectPosition source,
                                          ObjectPosition destination);
    static std::string TileRootDescription(SimulationWorld& world, int x, int y, int level);
    static std::string DescribeObject(const XObject* item);
    static std::string RejectedEdgeDescription(SimulationWorld& world, const World::RoomMap& map, TilePoint from,
                                               TilePoint to);
    static std::string CardinalEdgeDescription(SimulationWorld& world, const World::RoomMap& map, TilePoint from,
                                               TilePoint to);
    static std::uint16_t RoomKeyAt(SimulationWorld& world, ObjectPosition position);

public:
    static bool CanStep(SimulationWorld& world, const World::RoomMap& map, TilePoint from, TilePoint to);

private:
    static std::vector<XObject*> Portals(SimulationWorld& world);

    // ---- RouteExecutor.LocomotionAndPortals.cs ----
public:
    static bool TryBeginRouteTurnRoot(SimulationWorld& world, XPerson* person);

private:
    static bool TryBeginRouteBodyTurn(SimulationWorld& world, XPerson* person, const RouteState& route, float rootX,
                                      float rootY, float targetDirection, float currentDirection, float headingError);

public:
    struct BodyTurnSkill {
        std::int16_t Skill = 0;
        float Correction = 0;
    };
    static BodyTurnSkill BodyTurnSkillForHeadingError(float headingError);
    static std::int16_t StandingTurnAnimationForVector(float deltaX, float deltaY);
    static void TickRouteTurnRootInterpolation(SimulationWorld& world, XPerson* person);

    struct RouteLookahead {
        RouteState Route;
        int ActiveSegmentIndex = 0;
        float TargetX = 0;
        float TargetY = 0;
        bool ReachedSegmentEnd = false;
        bool AdvancedCursor = false;
    };
    static RouteLookahead ResolveRouteLookahead(SimulationWorld& world, XPerson* person, const RouteState& route,
                                                float rootX, float rootY);
    static void TickRouteRootMovement(SimulationWorld& world, XPerson* person, TreeStack* stack);
    static bool IsRoutePreferenceArrival(XPerson* person, const RouteState& route, float rootX, float rootY);

private:
    struct ProgressTarget {
        float X = 0;
        float Y = 0;
        bool ReachedSegmentEnd = false;
    };
    static ProgressTarget FindRouteProgressTarget(const RouteWaypoint& start, const RouteWaypoint& end, float rootX,
                                                  float rootY, float halfStride);

public:
    static std::int16_t DirectionToWaypoint(TilePoint from, TilePoint to);

private:
    static std::int16_t QuantizeRootDirection(float direction);
    static void InitializeRoutePortalCosts(SimulationWorld& world, XPerson* person, const RouteState& route);
    static void ClearRoute(XPerson* person);
    static PrimitiveResult EndFollowAndClearRoute(SimulationWorld& world, XPerson* person, const RouteState& route,
                                                  StackFrame& frame, TreeStack* stack = nullptr,
                                                  std::int16_t failureReason = 1);
    static PrimitiveResult FailRouteBeforeStart(SimulationWorld& world, XPerson* person, XObject* anchor,
                                                const std::shared_ptr<RoutingSlotRequest>& slot, StackFrame& frame,
                                                TreeStack* stack, std::int16_t failureReason);
    static PrimitiveResult FinishRouteFailure(SimulationWorld& world, XPerson* person, const RouteState& route,
                                              StackFrame& frame, TreeStack* stack, std::int16_t failureReason);
    static bool TryPushRouteFailureFeedback(SimulationWorld& world, XPerson* person, XObject* anchor, StackFrame& frame,
                                            TreeStack& stack, std::int16_t failureReason, int& callerDepth);
    static void CompleteEndFollow(SimulationWorld& world, XPerson* person, const RouteState& route);
    static void Trace(SimulationWorld& world, XPerson* person, std::int16_t anchorId, ObjectPosition destination,
                      const std::string& phase, const std::optional<std::string>& failure);
    static bool StartPortalFunction(SimulationWorld& world, XPerson* person, XObject* portal, TreeStack& stack,
                                    StackFrame& caller, const RouteState& route, std::optional<std::string>& failure);

public:
    static void MarkPortalRouteCostUsed(SimulationWorld& world, std::int16_t portalId, std::int16_t functionObjectId,
                                        std::int16_t routeId);
    struct PortalFunctionRef {
        XObject* FunctionObject = nullptr;
        std::shared_ptr<const ITreeTable> Scope;
        std::int16_t TreeId = 0;
    };
    static std::optional<PortalFunctionRef> PortalFunction(SimulationWorld& world, XObject* portal);
    static void RecordPortalRouteCostAfterSelection(SimulationWorld& world, XPerson* person, XObject* portal,
                                                    XObject* functionObject);
    static bool PortalIsEligibleFromCurrentRoom(std::uint16_t portalRoom, std::uint16_t currentRoom) {
        return portalRoom == currentRoom;
    }

private:
    static XObject* PortalForStep(SimulationWorld& world, XPerson* person, XObject* destination,
                                  std::uint16_t currentRoom, std::uint16_t destinationRoom,
                                  const Base::HashSet<std::int16_t>* excludedPortalIds = nullptr,
                                  std::optional<ObjectPosition> destinationPosition = std::nullopt);
    static bool HasPortalForStep(SimulationWorld& world, int level, std::uint16_t fromRoom, std::uint16_t toRoom,
                                 TilePoint from, TilePoint to);

public:
    static std::vector<XObject*> PortalCandidatesForStep(SimulationWorld& world, std::uint16_t fromRoom,
                                                         std::uint16_t toRoom, TilePoint from, TilePoint to,
                                                         std::optional<std::int16_t> currentRoomWord = std::nullopt,
                                                         std::optional<int> level = std::nullopt);
    static float PortalTransitionDistanceCost(XObject* from, XObject* to);

private:
    static float PortalTransitionDistanceCost(XObject* from, ObjectPosition to);

public:
    static float ProjectPortalRouteDistance(SimulationWorld& world, XObject* origin, XObject* target);

private:
    static void ProjectPortalRoutes(SimulationWorld& world, XObject* origin);

public:
    static XObject* SelectPortalForDestination(SimulationWorld& world, XPerson* person, XObject* destination,
                                               std::uint16_t currentRoom, std::uint16_t destinationRoom,
                                               const Base::HashSet<std::int16_t>* excludedPortalIds = nullptr,
                                               bool recordTrace = true,
                                               std::optional<ObjectPosition> destinationPosition = std::nullopt);

private:
    static std::uint16_t PortalRoomKey(const XObject* item);

public:
    static XObject* SelectPreRankedPortal(const std::vector<XObject*>& candidates, std::int16_t routeId);
    static std::int16_t RelativeArrivalFacing(SimulationWorld& world, XPerson* person, XObject* anchor,
                                              const RoutingSlotRequest& slot, ObjectPosition destination,
                                              std::optional<std::int16_t> routeSearchDirection);

private:
    static ObjectPosition RouteAnchorOrigin(SimulationWorld& world, XObject* anchor, const RoutingSlotRequest& slot);
    static std::int16_t CandidateValidationDirection(XPerson* person, XObject* anchor, const RoutingSlotRequest& slot);
};

}  // namespace SimsEngine::Simulation
