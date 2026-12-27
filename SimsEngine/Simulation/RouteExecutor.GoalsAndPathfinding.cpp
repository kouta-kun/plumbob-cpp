#include "SimsEngine/Simulation/RouteExecutor.hpp"
#include "Base/Shortage.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <limits>
#include <map>
#include <new>
#include <queue>
#include <set>
#include <tuple>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/GetDistanceToPrimitive.hpp"
#include "SimsEngine/Simulation/PersonInteractionStack.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

namespace {

namespace LotSupport = World::LotSupport;
using Formats::ObjdField;

constexpr int IntMax = std::numeric_limits<int>::max();

// A `finally` block.
template <typename TAction>
struct Finally {
    TAction action;
    ~Finally() { action(); }
};
template <typename TAction>
Finally(TAction) -> Finally<TAction>;

const char* BoolText(bool value) { return value ? "True" : "False"; }

// Math.Round(value, MidpointRounding.ToEven); the default rounding mode is to even.
double RoundEven(double value) { return std::nearbyint(value); }

std::uint16_t DefinitionWord(const XObject* item, ObjdField field) {
    return static_cast<std::uint16_t>(LotSupport::At(item->Definition, static_cast<int>(field)));
}

// The wall sides an object blocks, turned to its direction.
std::uint32_t RotatedWallMask(const XObject* item) {
    const auto flags = static_cast<std::uint32_t>(static_cast<std::uint16_t>((*item)[ObjectData::WallBlockFlags]));
    const std::uint32_t rotated = flags << (static_cast<std::uint8_t>((*item)[ObjectData::Direction]) & 0x1f);
    return (rotated & 0xff) | ((rotated >> 8) & 0xff);
}

int SortedUnique4(int a, int b, int c, int d, std::array<int, 4>& dst) {
    std::array<int, 4> raw{a, b, c, d};
    for (int i = 1; i < 4; i++) {
        const int key = raw[i];
        int j = i - 1;
        while (j >= 0 && raw[j] > key) {
            raw[j + 1] = raw[j];
            j--;
        }
        raw[j + 1] = key;
    }
    int count = 0;
    for (int i = 0; i < 4; i++)
        if (count == 0 || raw[i] != dst[count - 1]) dst[count++] = raw[i];
    return count;
}

void AddEdge(Base::Dictionary<int, std::vector<int>>& edges, int coordinate, int id) {
    auto* line = edges.Find(coordinate);
    if (line == nullptr) {
        edges.Set(coordinate, {});
        line = edges.Find(coordinate);
    }
    line->push_back(id);
}

float PointDistance(TilePoint first, TilePoint second) {
    const auto dx = static_cast<float>(first.X - second.X);
    const auto dy = static_cast<float>(first.Y - second.Y);
    return std::sqrt(dx * dx + dy * dy);
}

}  // namespace

std::optional<RouteExecutor::SelectedRouteGoal> RouteExecutor::SelectDestination(
    SimulationWorld& world, XPerson* person, XObject* anchor, const std::shared_ptr<RoutingSlotRequest>& slot,
    TreeStack* stack) {
    const std::int16_t orientation =
        (slot->Flags & 0x0200) != 0 ? std::int16_t{0} : (*anchor)[ObjectData::Direction];
    const ObjectPosition center =
        LotGeometry::SlotPosition(RouteAnchorOrigin(world, anchor, *slot), orientation, slot->X, slot->Y);
    if ((slot->Flags & 0xff) == 0 || slot->SnapTargetSlot >= 0) {
        const ObjectPosition exact = slot->SnapTargetSlot >= 0 ? anchor->Position : center;
        const bool accepted = Walkable(world, person, anchor, exact, slot.get(), true, stack);
        TraceCandidate(world, person, anchor, exact, accepted, slot->Flags);
        if (!accepted) return std::nullopt;
        return SelectedRouteGoal{exact, orientation};
    }

    const auto candidates = AuthoredRouteSlotCandidates(world, person, anchor, center, slot, orientation);
    const int capacity = AuthoredRouteCandidateCapacity(world, person);
    std::vector<RouteGoalCandidate> placeable;
    placeable.reserve(static_cast<std::size_t>(capacity));
    {
        world.EnterPersonCollisionScope();
        const Finally scope{[&] { world.ExitPersonCollisionScope(); }};
        for (const RouteGoalCandidate& candidate : candidates) {
            if (!Walkable(world, person, anchor, candidate.Position, slot.get(), true, stack,
                          candidate.SearchDirection)) {
                TraceCandidate(world, person, anchor, candidate.Position, false, slot->Flags);
                continue;
            }

            placeable.push_back(candidate);
            TraceCandidate(world, person, anchor, candidate.Position, true, slot->Flags);
        }
    }

    const auto routeCandidates = SampleRouteCandidates(world, placeable, capacity);
    std::optional<RouteGoalCandidate> bestGoal;
    std::optional<RouteGoalCandidate> bestCrossFloorGoal;
    double bestPathCost = std::numeric_limits<double>::infinity();
    double bestCrossFloorRouteCost = std::numeric_limits<double>::infinity();
    std::map<std::pair<std::uint16_t, std::uint16_t>, PortalCost> portalCache;
    std::unique_ptr<FloorPartition> floorPartition;
    bool floorPartitionAttempted = false;
    for (const RouteGoalCandidate& candidate : routeCandidates) {
        if (candidate.Position.Height != person->Position.Height) {
            const auto currentRoom = static_cast<std::uint16_t>(person->RoomWord84());
            const std::uint16_t destinationRoom = PortalRoomKey(anchor);
            if (currentRoom == World::RoomMap::NoRoom || destinationRoom == World::RoomMap::NoRoom) continue;
            const std::pair<std::uint16_t, std::uint16_t> roomPair{currentRoom, destinationRoom};
            PortalCost portalPreview;
            if (const auto found = portalCache.find(roomPair); found != portalCache.end()) {
                portalPreview = found->second;
            } else {
                portalPreview = PreviewPortalForDestination(world, person, anchor, currentRoom, destinationRoom);
                portalCache[roomPair] = portalPreview;
            }
            if (portalPreview.Portal == nullptr) continue;
            if (portalPreview.Cost < bestCrossFloorRouteCost ||
                (portalPreview.Cost == bestCrossFloorRouteCost &&
                 (!bestCrossFloorGoal || candidate.Cost > bestCrossFloorGoal->Cost))) {
                bestCrossFloorGoal = candidate;
                bestCrossFloorRouteCost = portalPreview.Cost;
            }
            continue;
        }
        if (!floorPartitionAttempted) {
            floorPartitionAttempted = true;
            floorPartition = TryBuildFloorPartition(world, person, anchor, true, stack);
        }
        Path unused;
        double pathCost = 0;
        if (floorPartition && TryPathWithPartition(*floorPartition, candidate.Position, unused, pathCost)) {
            if (pathCost < bestPathCost ||
                (pathCost == bestPathCost && (!bestGoal || candidate.Cost > bestGoal->Cost))) {
                bestGoal = candidate;
                bestPathCost = pathCost;
            }
        }
    }

    if (floorPartition) floorPartition->Release();
    if (bestGoal)
        return SelectedRouteGoal{bestGoal->Position, bestGoal->SearchDirection, bestGoal->EntryFlags,
                                 bestGoal->ChairObjectId};
    if (bestCrossFloorGoal)
        return SelectedRouteGoal{bestCrossFloorGoal->Position, bestCrossFloorGoal->SearchDirection,
                                 bestCrossFloorGoal->EntryFlags, bestCrossFloorGoal->ChairObjectId};
    if (!placeable.empty()) world.LastRouteCandidateFailureReason = "authored candidates have no route path";
    return std::nullopt;
}

RouteExecutor::PortalCost RouteExecutor::PreviewPortalForDestination(SimulationWorld& world, XPerson* person,
                                                                     XObject* destination, std::uint16_t currentRoom,
                                                                     std::uint16_t destinationRoom) {
    struct SavedPortalState {
        std::int16_t RouteId = 0;
        std::vector<std::pair<std::int16_t, float>> Costs;
    };
    const std::int16_t savedPersonRouteId = (*person)[ObjectData::RouteId];
    const std::vector<XObject*> portals = Portals(world);
    std::vector<SavedPortalState> savedPortalState(portals.size());
    for (std::size_t i = 0; i < portals.size(); i++) {
        XObject* portal = portals[i];
        savedPortalState[i].RouteId = (*portal)[ObjectData::RouteId];
        for (const auto& entry : portal->PortalRouteCosts) savedPortalState[i].Costs.push_back(entry);
    }
    const Finally restore{[&] {
        (*person)[ObjectData::RouteId] = savedPersonRouteId;
        for (std::size_t i = 0; i < portals.size(); i++) {
            XObject* portal = portals[i];
            (*portal)[ObjectData::RouteId] = savedPortalState[i].RouteId;
            portal->PortalRouteCosts.Clear();
            for (const auto& [id, cost] : savedPortalState[i].Costs) portal->PortalRouteCosts.Add(id, cost);
        }
    }};
    std::int16_t routeId = (*person)[ObjectData::RouteId];
    if (routeId == 0) routeId = world.InitializePortalRouteCosts(person);
    if (routeId <= 0) return PortalCost{nullptr, std::numeric_limits<float>::infinity()};

    for (XObject* portal : portals) portal->SetPortalRouteCost(routeId, XObject::UninitializedPortalRouteCost);
    XObject* selected =
        SelectPortalForDestination(world, person, destination, currentRoom, destinationRoom, nullptr, false);
    return PortalCost{selected, selected != nullptr ? selected->PortalRouteCostAt(routeId)
                                                    : std::numeric_limits<float>::infinity()};
}

std::vector<RouteExecutor::RouteGoalCandidate> RouteExecutor::SampleRouteCandidates(
    SimulationWorld& world, const std::vector<RouteGoalCandidate>& candidates, int capacity) {
    const int count = static_cast<int>(candidates.size());
    if (count <= capacity) return candidates;

    std::vector<RouteGoalCandidate> selected;
    selected.reserve(static_cast<std::size_t>(capacity));
    std::vector<std::uint8_t> consumed(candidates.size());
    for (int attempt = 0; attempt < capacity; attempt++) {
        int index = static_cast<int>(world.NextRandom() % static_cast<std::uint32_t>(count));
        while (index < count && consumed[static_cast<std::size_t>(index)]) index++;
        if (index == count) continue;
        consumed[static_cast<std::size_t>(index)] = 1;
        selected.push_back(candidates[static_cast<std::size_t>(index)]);
    }
    return selected;
}

int RouteExecutor::AuthoredRouteCandidateCapacity(SimulationWorld& world, XPerson* person) {
    const ObjectPosition position = person->Position;
    if (world.HasRoomRecord(person->RoomWord84())) {
        if (const auto* map = world.LotRoomMaps.Find(position.Height)) {
            const auto room = static_cast<std::uint16_t>(person->RoomWord84());
            if ((*map)->RoomHalfArea(room, world.RoomIsOutside(person->RoomWord84())) > 250) return 8;
        }
    }
    return 48;
}

std::vector<RouteExecutor::RouteGoalCandidate> RouteExecutor::AuthoredRouteSlotCandidates(
    SimulationWorld& world, XPerson* person, XObject* anchor, ObjectPosition center,
    const std::shared_ptr<RoutingSlotRequest>& slot, std::int16_t orientation) {
    std::vector<RouteGoalCandidate> results;
    if (slot->MinProximity < 1 || slot->MinProximity > 512 || slot->MaxProximity < 1 || slot->MaxProximity > 512 ||
        slot->MinProximity > slot->OptimalProximity || slot->OptimalProximity > slot->MaxProximity ||
        slot->Resolution <= 0) {
        world.LastRouteCandidateFailureReason = "invalid authored route-slot range or resolution";
        return results;
    }

    const bool petActor = (*person)[PersonData::Gender] > 1;
    const double sittingScore = !petActor && slot->Sitting > 0 ? slot->Sitting * 10.0 : 0.0;
    const int effectiveStanding = petActor && slot->Sitting > 0 && slot->Standing == 0 ? 1 : slot->Standing;
    const double floorPreference = std::max(effectiveStanding, slot->Ground) * 10.0;
    const bool allowStanding = floorPreference > 0.0 || sittingScore <= 0.0;
    const int resolution = sittingScore > 0.0 ? 16 : slot->Resolution;

    const std::uint32_t directionMask = slot->Flags & 0xff;
    // Widen bounds by 1 tile for sitting so approach tiles around boundary chairs are scanned.
    int minY = LotSupport::ToInt32(RoundEven(-static_cast<double>(slot->MinProximity) / resolution));
    int maxY = LotSupport::ToInt32(RoundEven(-static_cast<double>(slot->MaxProximity) / resolution));
    if (sittingScore > 0.0) {
        maxY -= 1;
        minY = std::min(-1, minY + 1);
    }
    const std::int64_t radiusMinimumSquared = static_cast<std::int64_t>(slot->MinProximity) * slot->MinProximity;
    const std::int64_t radiusMaximumSquared = static_cast<std::int64_t>(slot->MaxProximity) * slot->MaxProximity;
    std::uint32_t wallMask = 0;
    if ((slot->Flags & BypassWallsAndRoomsFlag) == 0 && (slot->Flags & 0x0400) == 0) {
        if (const auto* roomMap = world.LotRoomMaps.Find(center.Height)) {
            const auto map = *roomMap;
            const std::uint32_t worldWallMask = RouteMaskAt(world, *map, anchor->Position.X, anchor->Position.Y);
            const int rotation = orientation & 7;
            wallMask = rotation == 0 ? worldWallMask
                                     : ((worldWallMask >> rotation) | (worldWallMask << (8 - rotation))) & 0xff;
        }
    }

    const auto scoreCandidate = [&](std::int64_t distanceSquared, double posturePreference, int wallSector,
                                    ObjectPosition bonusTarget) {
        const double radius = std::sqrt(static_cast<double>(distanceSquared));
        const double roundedRadius = RoundEven(radius);
        const double gradientPenalty =
            RoundEven(std::fabs(roundedRadius - slot->OptimalProximity) * static_cast<double>(slot->Gradient));
        double score = 100.0 + posturePreference - gradientPenalty;
        if ((slot->Flags & 0x2000) != 0) score += -10 + static_cast<int>(world.NextRandom() % 20);
        const std::uint32_t wallSectorAndNeighbors =
            (1u << wallSector) | (1u << ((wallSector + 1) & 7)) | (1u << ((wallSector + 7) & 7));
        if ((wallMask & wallSectorAndNeighbors) == 0) score += 25;
        if (bonusTarget.X == person->Position.X && bonusTarget.Y == person->Position.Y &&
            bonusTarget.Height == person->Position.Height)
            score += 20;
        return score;
    };

    for (int localSector = 0; localSector < 8; localSector++) {
        if ((directionMask & (1u << localSector)) == 0) continue;
        if ((wallMask & (1u << localSector)) != 0) continue;
        const int worldSector = (orientation + localSector) & 7;
        const int expectedChairDirection = (worldSector + 4) & 7;
        const std::uint32_t candidateDirectionBit = 1u << ((localSector + 2) & 7);
        for (int localY = minY; localY >= maxY; localY--) {
            // Trim row upper bound when sector (localSector + 2) is enabled so shared boundaries are evaluated once.
            const int startX = localY;
            const int endX = -localY - ((directionMask & candidateDirectionBit) != 0 ? 1 : 0);
            for (int localX = startX; localX <= endX; localX++) {
                const int offsetX = localX * resolution;
                const int offsetY = localY * resolution;
                const ObjectPosition standPos =
                    LotGeometry::SlotPosition(center, static_cast<std::int16_t>(worldSector),
                                              static_cast<float>(offsetX), static_cast<float>(offsetY));

                const auto tryEmitStanding = [&] {
                    if (!allowStanding) return false;
                    const std::int64_t radiusSquared = static_cast<std::int64_t>(offsetX) * offsetX +
                                                       static_cast<std::int64_t>(offsetY) * offsetY;
                    if (radiusSquared < radiusMinimumSquared || radiusSquared > radiusMaximumSquared) return false;
                    const double score = scoreCandidate(radiusSquared, floorPreference, localSector, standPos);
                    results.push_back(RouteGoalCandidate{
                        standPos, score, static_cast<std::int16_t>(worldSector),
                        LocalSectorEntryFlags(static_cast<std::int16_t>(worldSector), orientation)});
                    return true;
                };

                const auto tryEmitChair = [&] {
                    if (sittingScore <= 0.0) return false;
                    for (int chairSide = 0; chairSide < 8; chairSide++) {
                        const auto step = LotGeometry::FootprintOffset(static_cast<std::int16_t>(chairSide));
                        const int chairLocalX = offsetX + step.first;
                        const int chairLocalY = offsetY + step.second;
                        const int chairTileLocalX = chairLocalX >> 4;
                        const int chairTileLocalY = chairLocalY >> 4;
                        const bool inCone =
                            chairTileLocalY == localY
                                ? localY <= chairTileLocalX && chairTileLocalX <= endX
                                : chairTileLocalY <= localY || (localY < chairTileLocalX && chairTileLocalX < endX);
                        if (!inCone) continue;

                        const ObjectPosition chairPos = LotGeometry::SlotPosition(
                            center, static_cast<std::int16_t>(worldSector), static_cast<float>(chairLocalX),
                            static_cast<float>(chairLocalY));
                        const int chairTileX = chairPos.X >> 4;
                        const int chairTileY = chairPos.Y >> 4;
                        if (chairTileX <= 0 || chairTileY <= 0 || chairTileX >= LotGeometry::LotDimension - 1 ||
                            chairTileY >= LotGeometry::LotDimension - 1)
                            continue;

                        XObject* chair = FindChairAtTile(world, chairTileX, chairTileY, anchor->Position.Height);
                        if (chair == nullptr || ((*chair)[ObjectData::Direction] & 7) != expectedChairDirection)
                            continue;
                        const std::uint16_t chairEntryMask = DefinitionWord(chair, ObjdField::ChairEntryFlags);
                        const auto entryBit = static_cast<std::int16_t>(1 << chairSide);
                        if ((chairEntryMask & static_cast<std::uint16_t>(entryBit)) == 0) continue;

                        if (!chair->FootprintSlots.empty()) {
                            const std::int16_t occupantKey = chair->FootprintSlots[0]->OccupantObjectId;
                            if (occupantKey > 0 && occupantKey != person->ClockManagerIndex) {
                                XObject* occupant = world.ObjectTableEntry(occupantKey);
                                if (occupant != nullptr && occupant != person) {
                                    (*person)[ObjectData::PrimitiveResultId] = occupant->ClockManagerIndex;
                                    continue;
                                }
                            }
                        }

                        const std::int64_t chairRadiusSquared =
                            static_cast<std::int64_t>(chairLocalX) * chairLocalX +
                            static_cast<std::int64_t>(chairLocalY) * chairLocalY;
                        if (chairRadiusSquared < radiusMinimumSquared || chairRadiusSquared > radiusMaximumSquared)
                            continue;

                        const double score = scoreCandidate(chairRadiusSquared, sittingScore, localSector, chairPos);
                        results.push_back(RouteGoalCandidate{standPos, score, static_cast<std::int16_t>(worldSector),
                                                             entryBit, chair->Id});
                        return true;
                    }
                    return false;
                };

                if (floorPreference >= sittingScore) {
                    if (!tryEmitStanding()) tryEmitChair();
                } else {
                    if (!tryEmitChair()) tryEmitStanding();
                }
            }
        }
    }

    return results;
}

XObject* RouteExecutor::FindChairAtTile(SimulationWorld& world, int tileX, int tileY, int level) {
    const int effectiveLevel = level == 0 ? 1 : level;
    try {
        for (XObject* candidate : world.ObjectsAtTile(tileX, tileY, effectiveLevel)) {
            if (dynamic_cast<XPerson*>(candidate) != nullptr) continue;
            if ((*candidate)[ObjectData::ParentId] != 0 && (*candidate)[ObjectData::SlotHierNumber] != 0) continue;
            const auto flags = static_cast<std::uint16_t>((*candidate)[ObjectData::Flags]);
            const bool skip = (flags & 4) == 0 ? (flags & 0x10) != 0 : (flags & 2) == 0;
            if (skip) continue;
            return SimulationWorld::HasFunction(candidate, 0x1a) ? candidate : nullptr;
        }
    } catch (const Base::InvalidDataException&) {
    }
    return nullptr;
}

bool RouteExecutor::IsSeatedChairMatchingSlot(SimulationWorld& world, XPerson* person, XObject* anchor,
                                              const RoutingSlotRequest& slot, XObject* seat,
                                              std::int16_t& matchedWorldSector) {
    matchedWorldSector = (*seat)[ObjectData::Direction];
    if (slot.Sitting <= 0 || (*person)[PersonData::Gender] >= 2 || (slot.Flags & 0xff) == 0 ||
        slot.SnapTargetSlot >= 0)
        return false;
    if (slot.MinProximity < 1 || slot.MinProximity > 512 || slot.MaxProximity < 1 || slot.MaxProximity > 512)
        return false;
    const std::int16_t orientation =
        (slot.Flags & 0x0200) != 0 ? std::int16_t{0} : (*anchor)[ObjectData::Direction];
    const ObjectPosition center =
        LotGeometry::SlotPosition(RouteAnchorOrigin(world, anchor, slot), orientation, slot.X, slot.Y);
    const std::int64_t minR2 = static_cast<std::int64_t>(slot.MinProximity) * slot.MinProximity;
    const std::int64_t maxR2 = static_cast<std::int64_t>(slot.MaxProximity) * slot.MaxProximity;
    const int minY =
        std::min(-1, LotSupport::ToInt32(RoundEven(-static_cast<double>(slot.MinProximity) / 16.0)));
    const int maxY = LotSupport::ToInt32(RoundEven(-static_cast<double>(slot.MaxProximity) / 16.0));
    const std::uint32_t directionMask = slot.Flags & 0xff;
    for (int localSector = 0; localSector < 8; localSector++) {
        if ((directionMask & (1u << localSector)) == 0) continue;
        const auto worldSector = static_cast<std::int16_t>((orientation + localSector) & 7);
        if (((*seat)[ObjectData::Direction] & 7) != ((worldSector + 4) & 7)) continue;
        const std::uint32_t candidateDirectionBit = 1u << ((localSector + 2) & 7);
        for (int localY = minY; localY >= maxY; localY--) {
            const int endX = -localY - ((directionMask & candidateDirectionBit) != 0 ? 1 : 0);
            for (int localX = localY; localX <= endX; localX++) {
                const int ox = localX * 16;
                const int oy = localY * 16;
                const std::int64_t r2 =
                    static_cast<std::int64_t>(ox) * ox + static_cast<std::int64_t>(oy) * oy;
                if (r2 < minR2 || r2 > maxR2) continue;
                const ObjectPosition projected = LotGeometry::SlotPosition(
                    center, worldSector, static_cast<float>(ox), static_cast<float>(oy));
                if ((projected.X >> 4) == (seat->Position.X >> 4) && (projected.Y >> 4) == (seat->Position.Y >> 4) &&
                    projected.Height == seat->Position.Height) {
                    matchedWorldSector = worldSector;
                    return true;
                }
            }
        }
    }
    return false;
}

std::uint32_t RouteExecutor::RouteMaskAt(SimulationWorld& world, const World::RoomMap& map, int worldX, int worldY) {
    const int x = worldX >> 4;
    const int y = worldY >> 4;
    if (static_cast<std::uint32_t>(x) >= static_cast<std::uint32_t>(map.Width) ||
        static_cast<std::uint32_t>(y) >= static_cast<std::uint32_t>(map.Height))
        return 0;
    std::uint32_t mask = 0;
    for (int direction = 0; direction < 8; direction++)
        if (world.BlocksRouteDirectionAt(map, x, y, direction)) mask |= 1u << direction;
    return mask;
}

void RouteExecutor::TraceCandidate(SimulationWorld& world, XPerson* person, XObject* anchor, ObjectPosition candidate,
                                   bool accepted, std::uint32_t slotFlags) {
    if (!world.CaptureExecutionTrace) return;
    const std::uint16_t room = RoomKeyAt(world, candidate);
    world.RouteCandidateTrace.push_back(SimulationRouteCandidateTrace{
        person->Id, anchor->Id, candidate, room, (*anchor)[ObjectData::Direction], accepted,
        world.LastPlacementFailureCode, (*person)[ObjectData::PrimitiveResultId], accepted,
        std::format("{}; slotFlags=0x{:X}", world.LastRouteCandidateFailureReason, slotFlags)});
}

bool RouteExecutor::Walkable(SimulationWorld& world, XPerson* person, XObject* anchor, ObjectPosition position,
                             const RoutingSlotRequest* destinationSlot, bool writeCandidateResults, TreeStack* stack,
                             std::optional<std::int16_t> candidateSector) {
    std::int16_t blockerId = 0;
    const bool accepted = IsWalkableCandidate(world, person, anchor, position, destinationSlot, stack, blockerId,
                                              candidateSector);
    if (writeCandidateResults) {
        (*person)[ObjectData::PrimitiveResultId] = blockerId;
        (*person)[ObjectData::PrimitiveResult] = 0;
    }
    return accepted;
}

bool RouteExecutor::IsWalkableCandidate(SimulationWorld& world, XPerson* person, XObject* anchor,
                                        ObjectPosition position, const RoutingSlotRequest* destinationSlot,
                                        TreeStack* stack, std::int16_t& blockerId,
                                        std::optional<std::int16_t> candidateSector) {
    world.LastRouteCandidateFailureReason = std::string();
    world.LastPlacementBlockingObjectId = 0;
    blockerId = 0;
    const auto* found = world.LotRoomMaps.Find(position.Height);
    if (found == nullptr) {
        world.LastRouteCandidateFailureReason = "missing route map";
        return false;
    }
    const std::shared_ptr<World::RoomMap> mapReference = *found;
    const World::RoomMap& map = *mapReference;
    const int x = position.X >> 4;
    const int y = position.Y >> 4;
    // Portal anchors can sit on perimeter sidewalk tiles outside normal inner lot bounds.
    const bool isPortalAnchor =
        static_cast<std::uint32_t>(anchor->TypeRecord ? anchor->TypeRecord->Key : 0) == 0x81E6BEF9u ||
        anchor->RuntimeClass == Formats::ObjectClass::Portal;
    const bool bypassRouteEdgeChecks =
        (destinationSlot != nullptr && (destinationSlot->Flags & BypassWallsAndRoomsFlag) != 0) || isPortalAnchor;
    if (!bypassRouteEdgeChecks && (x < 1 || y < 1 || x >= map.Width - 1 || y >= map.Height - 1)) {
        world.LastRouteCandidateFailureReason = "outside routable tile bounds";
        return false;
    }
    if (x < 0 || y < 0 || x >= map.Width || y >= map.Height) {
        world.LastRouteCandidateFailureReason = "outside map tile bounds";
        return false;
    }
    const std::uint16_t room = map.RoomAtPosition(position.X, position.Y);
    if (!bypassRouteEdgeChecks && room == World::RoomMap::NoRoom) {
        world.LastRouteCandidateFailureReason = "no room at candidate";
        return false;
    }
    const ObjectPosition anchorOrigin =
        destinationSlot != nullptr ? RouteAnchorOrigin(world, anchor, *destinationSlot) : anchor->Position;
    const int anchorTileX = anchorOrigin.X >> 4;
    const int anchorTileY = anchorOrigin.Y >> 4;
    const ObjectPosition personPosition = person->Position;
    const int currentTileX = personPosition.X >> 4;
    const int currentTileY = personPosition.Y >> 4;
    const auto currentRoom = static_cast<std::uint16_t>(person->RoomWord84());
    if (destinationSlot != nullptr && (destinationSlot->Flags & BypassWallsAndRoomsFlag) == 0 &&
        (destinationSlot->Flags & 0x0400) == 0) {
        if (anchor == person) {
            if (room == currentRoom && (position.X != personPosition.X || position.Y != personPosition.Y)) {
                const int direction = DirectionToWaypoint(TilePoint{personPosition.X, personPosition.Y},
                                                          TilePoint{position.X, position.Y});
                const int reverseDirection = (direction + 4) & 7;
                const bool fromBlocked =
                    world.BlocksRouteDirectionAt(map, currentTileX, currentTileY, direction);
                const bool toBlocked = world.BlocksRouteDirectionAt(map, x, y, reverseDirection);
                if (fromBlocked || toBlocked) {
                    if (world.CaptureExecutionTrace) {
                        const std::string from =
                            RouteBlockDetails(world, map, currentTileX, currentTileY, direction, fromBlocked);
                        const std::string to = RouteBlockDetails(world, map, x, y, reverseDirection, toBlocked);
                        world.LastRouteCandidateFailureReason =
                            std::format("same-room route edge blocked; from={}; to={}", from, to);
                    } else {
                        world.LastRouteCandidateFailureReason = "same-room route edge blocked";
                    }
                    return false;
                }
            }
        } else {
            const std::uint16_t anchorRoom = PortalRoomKey(anchor);
            const bool radialSlot = (destinationSlot->Flags & 0xff) != 0;
            if (radialSlot && !isPortalAnchor && !(anchor->TypeRecord && anchor->TypeRecord->ObjectType == 8) &&
                anchorRoom != World::RoomMap::NoRoom && anchorRoom != static_cast<std::uint16_t>(-5) &&
                room != anchorRoom) {
                world.LastRouteCandidateFailureReason =
                    std::format("candidate room {} does not match target room {}", room, anchorRoom);
                return false;
            }
            if (room == anchorRoom && (x != anchorTileX || y != anchorTileY)) {
                const int direction =
                    candidateSector ? *candidateSector
                                    : DirectionToWaypoint(TilePoint{anchorOrigin.X, anchorOrigin.Y},
                                                          TilePoint{position.X, position.Y});
                const int reverseDirection = (direction + 4) & 7;
                const bool fromBlocked =
                    !radialSlot && world.BlocksRouteDirectionAt(map, anchorTileX, anchorTileY, direction);
                const bool toBlocked = world.BlocksRouteDirectionAt(map, x, y, reverseDirection);
                const bool diagonalCornerBlocked =
                    (direction & 1) != 0 &&
                    (world.BlocksRouteDirectionAt(map, x, y, (reverseDirection + 1) & 7) ||
                     world.BlocksRouteDirectionAt(map, x, y, (reverseDirection + 7) & 7));
                if (fromBlocked || toBlocked || diagonalCornerBlocked) {
                    if (world.CaptureExecutionTrace) {
                        const std::string from =
                            RouteBlockDetails(world, map, anchorTileX, anchorTileY, direction, fromBlocked);
                        const std::string to = RouteBlockDetails(world, map, x, y, reverseDirection, toBlocked);
                        world.LastRouteCandidateFailureReason =
                            std::format("same-room route edge blocked; from={}; to={}; diagonalCornerBlocked={}",
                                        from, to, BoolText(diagonalCornerBlocked));
                    } else {
                        world.LastRouteCandidateFailureReason = "same-room route edge blocked";
                    }
                    return false;
                }
            }
        }
    }
    const bool placementAccepted =
        destinationSlot != nullptr && destinationSlot->SnapTargetSlot >= 0
            ? world.CanPlaceRouteCandidate(person, position, anchor, destinationSlot->SnapTargetSlot)
            // Non-snap validation omits anchor so non-solid markers (Flags & 0x04) do not fail with 0x0C.
            : world.CanPlaceObject(person, position, stack);
    if (!placementAccepted) {
        if (world.CaptureExecutionTrace) {
            const int referenceSlot = destinationSlot != nullptr ? destinationSlot->SnapTargetSlot : -1;
            const int referencedHeightCode =
                referenceSlot >= 0 && referenceSlot < static_cast<int>(anchor->FootprintSlots.size())
                    ? anchor->FootprintSlots[static_cast<std::size_t>(referenceSlot)]->HeightCode
                    : 0;
            world.LastRouteCandidateFailureReason = std::format(
                "person placement callback rejected candidate (error=0x{:02X}; referenceSlot={}; heightCode={}; "
                "allowedHeight=0x{:04X}; overlapObject={})",
                static_cast<std::uint32_t>(world.LastPlacementFailureCode), referenceSlot, referencedHeightCode,
                static_cast<std::uint16_t>((*person)[ObjectData::AllowedHeightFlags]),
                world.LastPlacementBlockingObjectId);
        } else {
            world.LastRouteCandidateFailureReason = "person placement callback rejected candidate";
        }
        blockerId = world.LastPlacementBlockingObjectId != 0
                        ? world.LastPlacementBlockingObjectId
                        : BlockingRootObjectId(world, person, anchor, x, y, position.Height);
        return false;
    }

    if (destinationSlot != nullptr && destinationSlot->CheckCandidateFootprintAgainstWall) {
        const std::int16_t originalDirection = (*person)[ObjectData::Direction];
        (*person)[ObjectData::Direction] = CandidateValidationDirection(person, anchor, *destinationSlot);
        bool intersectsWall = false;
        {
            const Finally restore{[&] { (*person)[ObjectData::Direction] = originalDirection; }};
            intersectsWall = world.FootprintIntersectsWall(person->FootprintBoundsAt(position), position.Height);
        }
        if (intersectsWall) {
            world.LastRouteCandidateFailureReason = "arrival footprint intersects a wall";
            return false;
        }
    }

    return true;
}

std::string RouteExecutor::RouteBlockDetails(SimulationWorld& world, const World::RoomMap& map, int x, int y,
                                             int direction, bool blocked) {
    if (!blocked) return "open";
    std::uint32_t objectMask = 0;
    try {
        for (XObject* item : world.ObjectsAtTile(x, y, map.Level)) objectMask |= RotatedWallMask(item);
    } catch (const Base::InvalidDataException&) {
        return std::format("direction={},static=0x{:02X},objects=cycle", direction, map.RouteBlockingMaskAt(x, y));
    }
    return std::format("direction={},static=0x{:02X},objects=0x{:02X}", direction, map.RouteBlockingMaskAt(x, y),
                       objectMask);
}

std::int16_t RouteExecutor::BlockingRootObjectId(SimulationWorld& world, XPerson* person, XObject* anchor, int x,
                                                 int y, int height) {
    const int occupant = world.TileValueAt(x, y, height);
    const std::int16_t personKey = person->HasRequestKey ? person->RequestKey() : person->ClockManagerIndex;
    const std::int16_t anchorKey = anchor->HasRequestKey ? anchor->RequestKey() : anchor->ClockManagerIndex;
    if (occupant == 0 || occupant == personKey || occupant == anchorKey) return 0;
    const auto matches = [&](const XObject* candidate) {
        return candidate->Position.Height == height && (candidate->Position.X >> 4) == x &&
               (candidate->Position.Y >> 4) == y &&
               (candidate->HasRequestKey ? candidate->RequestKey() : candidate->ClockManagerIndex) == occupant;
    };
    XObject* tableCandidate = occupant > 0 && occupant <= std::numeric_limits<std::int16_t>::max()
                                  ? world.ObjectTableEntry(static_cast<std::int16_t>(occupant))
                                  : nullptr;
    XObject* blocker = nullptr;
    if (tableCandidate != nullptr && matches(tableCandidate)) {
        blocker = tableCandidate;
    } else {
        const auto found = std::find_if(world.WalkOrder.begin(), world.WalkOrder.end(), matches);
        if (found != world.WalkOrder.end()) blocker = *found;
    }
    if (blocker == nullptr || blocker->RuntimeClass == Formats::ObjectClass::Portal) return 0;
    return blocker->ClockManagerIndex;
}

void RouteExecutor::AskPeopleOnRouteToMove(SimulationWorld& world, XPerson* requester, XObject* anchor,
                                           const Path& path) {
    if ((*requester)[PersonData::Sitting] != 0) return;
    if (!world.LotRoomMaps.GetValueOrDefault(requester->Position.Height)) return;

    const int reqLevel = requester->Position.Height;
    const auto reqRoom = static_cast<std::uint16_t>(requester->RoomWord84());
    std::vector<std::pair<XPerson*, std::int16_t>> blockers;  // (Other, CrossingDirection)
    for (std::size_t i = 0; i < world.WalkOrder.size(); i++) {
        auto* other = dynamic_cast<XPerson*>(world.WalkOrder[i]);
        if (other == nullptr) continue;
        if (other == requester || other == anchor || (*other)[PersonData::Sitting] != 0 ||
            other->Position.Height != reqLevel || static_cast<std::uint16_t>(other->RoomWord84()) != reqRoom ||
            other->NativeRoute || GetDistanceToPrimitive::DistanceBetween(requester, other) > 3.0 ||
            world.ResolveParentContainer(other) != nullptr || HasMoveAsideAction(other))
            continue;

        const auto crossingDirection = RouteCrossingDirection(other, path);
        if (!crossingDirection) continue;

        blockers.emplace_back(other, *crossingDirection);
    }

    for (const auto& [other, crossingDirection] : blockers) {
        const int guid = 0x7c4;
        XObject* aside = world.ObjectFactory ? world.ObjectFactory(guid) : nullptr;
        if (aside == nullptr) continue;

        bool added = false;
        try {
            world.Add(aside);
            added = true;
            world.InitializeCreatedObject(aside);
            world.SetObjectPosition(aside, other->Position);

            const std::int16_t direction = crossingDirection;
            const int firstDirection = (direction + 2) & 7;
            const int secondDirection = (direction + 6) & 7;
            const auto moveSlot = std::make_shared<RoutingSlotRequest>();
            moveSlot->Flags = 0x2100u | (1u << firstDirection) | (1u << secondDirection);
            moveSlot->MinProximity = 16;
            moveSlot->MaxProximity = 80;
            moveSlot->OptimalProximity = 16;
            moveSlot->Standing = 1;
            moveSlot->Facing = -3;
            aside->RoutingSlots.insert(aside->RoutingSlots.begin(), moveSlot);
            if (!SelectDestination(world, other, aside, moveSlot)) {
                moveSlot->Flags |= 1u << (direction & 7);
                moveSlot->OptimalProximity = 80;
            }

            const Formats::Interaction* interaction = nullptr;
            if (aside->TypeRecord && aside->TypeRecord->Interactions) {
                for (const Formats::Interaction& candidate : aside->TypeRecord->Interactions->Interactions()) {
                    if (candidate.TtaIndex != 3) continue;
                    interaction = &candidate;
                    break;
                }
            }
            const int priority = requester->ActivePriority() != 0 ? requester->ActivePriority()
                                 : requester->CurrentActionRecord ? requester->CurrentActionRecord->Threshold
                                                                  : 0;
            if (interaction == nullptr ||
                !world.EnqueueInteractionAction(other, aside, *interaction, 3, priority, nullptr, false, 0)) {
                world.Remove(aside->Id);
                continue;
            }
            added = false;
        } catch (const Base::InvalidOperationException&) {
            if (added) world.Remove(aside->Id);
        } catch (const Base::ArgumentException&) {
            if (added) world.Remove(aside->Id);
        }
    }
}

bool RouteExecutor::MoveOutOfWay(SimulationWorld& world, XPerson* blocker, int priority) {
    if (HasMoveAsideAction(blocker)) return false;
    XObject* aside = world.ObjectFactory ? world.ObjectFactory(0x7c4) : nullptr;
    if (aside == nullptr) return false;

    bool added = false;
    try {
        world.Add(aside);
        added = true;
        world.InitializeCreatedObject(aside);
        world.SetObjectPosition(aside, blocker->Position);
        const auto moveSlot = std::make_shared<RoutingSlotRequest>();
        moveSlot->Flags = 0x2100u | (1u << 0) | (1u << 2) | (1u << 4) | (1u << 6);
        moveSlot->MinProximity = 16;
        moveSlot->MaxProximity = 80;
        moveSlot->OptimalProximity = 16;
        moveSlot->Standing = 1;
        moveSlot->Facing = -3;
        aside->RoutingSlots.insert(aside->RoutingSlots.begin(), moveSlot);
        const Formats::Interaction* interaction = nullptr;
        if (aside->TypeRecord && aside->TypeRecord->Interactions) {
            for (const Formats::Interaction& candidate : aside->TypeRecord->Interactions->Interactions()) {
                if (candidate.TtaIndex != 3) continue;
                interaction = &candidate;
                break;
            }
        }
        if (interaction != nullptr &&
            world.EnqueueInteractionAction(blocker, aside, *interaction, 3, priority, nullptr, false, 0))
            return true;
    } catch (const Base::InvalidOperationException&) {
    } catch (const Base::ArgumentException&) {
    }
    if (added) world.Remove(aside->Id);
    return false;
}

bool RouteExecutor::HasMoveAsideAction(XPerson* person) {
    const auto isMoveAside = [](const std::shared_ptr<ActionQueueSlot>& action) {
        if (!action || action->Owner == nullptr) return false;
        const XObject* owner = action->Owner;
        return ((owner->TypeRecord && owner->TypeRecord->Key == 0x7c4) ||
                (DefinitionWord(owner, ObjdField::Guid1) |
                 (static_cast<std::uint32_t>(DefinitionWord(owner, ObjdField::Guid2)) << 16)) == 0x7c4u) &&
               (action->RawDword10 == 3 || action->Threshold == 3);
    };

    if (isMoveAside(person->CurrentActionRecord)) return true;
    for (int cursor = person->ActionQueueCurrent; cursor != person->ActionQueueEnd; cursor++)
        if (isMoveAside(person->ActionQueue[static_cast<std::size_t>(cursor & 7)])) return true;
    return false;
}

std::optional<std::int16_t> RouteExecutor::RouteCrossingDirection(XPerson* person, const Path& path) {
    const FootprintBounds bounds = person->FootprintBounds;
    const int count = static_cast<int>(path.size());
    std::optional<TilePoint> entry;
    for (int segmentIndex = 0; segmentIndex + 1 < count; segmentIndex++) {
        const RouteWaypoint& start = path[static_cast<std::size_t>(segmentIndex)];
        const RouteWaypoint& end = path[static_cast<std::size_t>(segmentIndex + 1)];
        const int dx = end.X - start.X;
        const int dy = end.Y - start.Y;
        const int steps = std::max(1, std::max(std::abs(dx), std::abs(dy)));
        for (int sample = 0; sample <= steps; sample++) {
            const float x = static_cast<float>(start.X) +
                            static_cast<float>(dx) * (static_cast<float>(sample) / static_cast<float>(steps));
            const float y = static_cast<float>(start.Y) +
                            static_cast<float>(dy) * (static_cast<float>(sample) / static_cast<float>(steps));
            const int sampleX = LotSupport::ToInt32(x);
            const int sampleY = LotSupport::ToInt32(y);
            const bool inside = sampleX >= bounds.MinX && sampleX < bounds.MaxX && sampleY >= bounds.MinY &&
                                sampleY < bounds.MaxY;
            if (inside && !entry)
                entry = TilePoint{sampleX, sampleY};
            else if (!inside && entry)
                return DirectionToWaypoint(*entry, TilePoint{sampleX, sampleY});
        }
    }
    if (!entry || count <= 1) return std::nullopt;
    const TilePoint only = *entry;
    const TilePoint terminal{path[path.size() - 1].X, path[path.size() - 1].Y};
    return only != terminal
               ? DirectionToWaypoint(only, terminal)
               : DirectionToWaypoint(TilePoint{path[path.size() - 2].X, path[path.size() - 2].Y}, terminal);
}

bool RouteExecutor::SharesActiveRoute(SimulationWorld& world, XPerson* person, const Path& path) {
    if (!person->NativeRoute) return false;
    const RouteState otherRoute = *person->NativeRoute;
    XObject* otherAnchor = world.ObjectById(otherRoute.AnchorObjectId);
    if (otherAnchor == nullptr) return false;
    Path otherPath;
    double pathCost = 0;
    if (!TryPath(world, person, otherRoute.Destination, otherAnchor, otherPath, pathCost,
                 otherRoute.DirectPositionRequest, otherRoute.Slot.get(), nullptr, std::nullopt, std::nullopt,
                 otherRoute.DirectPositionRequest))
        return false;
    std::set<std::pair<int, int>> requestCells;
    for (std::size_t i = 1; i < path.size(); i++) requestCells.emplace(path[i].TileX, path[i].TileY);
    for (std::size_t i = 1; i < otherPath.size(); i++)
        if (requestCells.contains({otherPath[i].TileX, otherPath[i].TileY})) return true;
    return false;
}

RouteExecutor::RoutePointNeighborhood RouteExecutor::ClosestRoutePoint(XPerson* person, const Path& path) {
    const int count = static_cast<int>(path.size());
    int index = 1;
    double minimum = std::numeric_limits<double>::infinity();
    for (int candidate = 1; candidate < count; candidate++) {
        const std::int64_t dx =
            static_cast<std::int64_t>(path[static_cast<std::size_t>(candidate)].X) - person->Position.X;
        const std::int64_t dy =
            static_cast<std::int64_t>(path[static_cast<std::size_t>(candidate)].Y) - person->Position.Y;
        const std::int64_t distance = dx * dx + dy * dy;
        if (static_cast<double>(distance) >= minimum) continue;
        minimum = static_cast<double>(distance);
        index = candidate;
    }
    const RouteWaypoint previous = LotSupport::At(path, std::max(0, index - 1));
    const RouteWaypoint current = LotSupport::At(path, index);
    const RouteWaypoint next = LotSupport::At(path, std::min(count - 1, index + 1));
    return RoutePointNeighborhood{index, {previous.X, previous.Y}, {current.X, current.Y}, {next.X, next.Y}};
}

bool RouteExecutor::CanPlaceArrival(SimulationWorld& world, XPerson* person, XObject* anchor,
                                    const RoutingSlotRequest& slot, ObjectPosition position, TreeStack* stack) {
    ObjectPosition targetPosition = position;
    if (targetPosition.Height == 0) targetPosition.Height = 1;
    if (world.CanPlaceObject(person, targetPosition, stack)) return true;

    if (slot.SnapTargetSlot >= 0 && anchor != nullptr) {
        if (!world.CanPlaceRouteCandidate(person, targetPosition, anchor, slot.SnapTargetSlot)) return false;

        const std::int16_t originalFlags = (*anchor)[ObjectData::Flags];
        (*anchor)[ObjectData::Flags] = static_cast<std::int16_t>(originalFlags | 0x10);
        const Finally restore{[&] { (*anchor)[ObjectData::Flags] = originalFlags; }};
        return world.CanPlaceObject(person, targetPosition, stack);
    }

    return false;
}

void RouteExecutor::ApplyRoutePlacement(SimulationWorld& world, XPerson* person, XObject* anchor,
                                        ObjectPosition destination, const RoutingSlotRequest& slot, TreeStack* stack) {
    if (slot.SnapTargetSlot >= 0) {
        // Converts the zero-based slot definition index to a one-based container relationship index.
        if (slot.SnapTargetSlot >= std::numeric_limits<std::int16_t>::max())
            throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
        world.PlaceObject(person, destination, stack, anchor, static_cast<std::int16_t>(slot.SnapTargetSlot + 1));
    } else {
        world.PlaceObject(person, destination, stack);
    }
    world.RefreshPersonRoomStateAfterMovement(person);
}

XObject* RouteExecutor::ResolveSeatedContainer(SimulationWorld& world, XPerson* person) {
    const std::int16_t containerKey = (*person)[ObjectData::ContainerId];
    if (containerKey > 0) {
        if (XObject* fromPersonTable = person->ObjectTableEntry(containerKey);
            fromPersonTable != nullptr && fromPersonTable != person)
            return fromPersonTable;
        if (XObject* fromWorldTable = world.ObjectTableEntry(containerKey);
            fromWorldTable != nullptr && fromWorldTable != person)
            return fromWorldTable;
        if (XObject* fromId = world.ObjectById(containerKey); fromId != nullptr && fromId != person) return fromId;
    }
    return world.ResolveParentContainer(person);
}

bool RouteExecutor::TryPushSeatedStandTree(SimulationWorld& world, XPerson* person, XObject* seat, XObject* anchor,
                                           const RouteState& route, TreeStack* stack, int& callerDepth) {
    callerDepth = -1;
    if (stack == nullptr || seat == nullptr || !SimulationWorld::HasFunction(seat, 0x1a)) return false;
    const std::int16_t standTree = SimulationWorld::FunctionTreeId(seat, 0x1b);
    if (standTree == 0 || !seat->TypeRecord || !seat->TypeRecord->BehaviorScope) return false;
    const auto seatScope = seat->TypeRecord->BehaviorScope;

    if (route.DirectPositionRequest)
        (*person)[PersonData::RouteEntryFlags] = 0;
    else
        (*person)[PersonData::RouteEntryFlags] = SeatExitEntryFlags(world, person, seat, anchor);

    const int nextCallerDepth = static_cast<int>(stack->Frames.size());
    const std::int16_t stackObjectKey = seat->StackObjectKey();
    const std::array<std::int16_t, 4> parameters{(*person)[PersonData::RouteEntryFlags], 0, 0, 0};
    const std::int16_t codeOwner = world.ResolveCodeOwner(seat, seatScope);
    if (!PersonInteractionStack::Push(person, seat, *stack, seatScope, standTree, stackObjectKey, parameters, false,
                                      codeOwner))
        return false;

    callerDepth = nextCallerDepth;
    return true;
}

void RouteExecutor::SetRouteEntryFlags(SimulationWorld&, XPerson* person, XObject*, const RouteState& route) {
    if (route.DirectPositionRequest) return;
    (*person)[PersonData::RouteEntryFlags] = route.EntryFlags;
}

std::int16_t RouteExecutor::SeatExitEntryFlags(SimulationWorld& world, XPerson* person, XObject* seat,
                                               XObject* target) {
    if (!SimulationWorld::HasFunction(seat, 0x1a)) return 0;
    const std::uint16_t entryMask = DefinitionWord(seat, ObjdField::ChairEntryFlags);
    std::int16_t best = 0;
    std::int64_t bestDistance = std::numeric_limits<std::int64_t>::max();
    for (int side = 0; side < 8; side++) {
        if ((entryMask & (1 << side)) == 0) continue;
        const auto worldDirection = static_cast<std::int16_t>(((*seat)[ObjectData::Direction] + side) & 7);
        const auto offset = LotGeometry::FootprintOffset(worldDirection);
        ObjectPosition candidate = person->Position;
        candidate.X = person->Position.X + offset.first;
        candidate.Y = person->Position.Y + offset.second;
        bool accepted = Walkable(world, person, seat, candidate, nullptr, false);
        if (!accepted && world.LastPlacementBlockingObjectId != 0) {
            XObject* blocker = world.ObjectTableEntry(world.LastPlacementBlockingObjectId);
            if (blocker == nullptr) {
                const auto found = std::find_if(world.WalkOrder.begin(), world.WalkOrder.end(), [&](XObject* item) {
                    return item->ClockManagerIndex == world.LastPlacementBlockingObjectId;
                });
                if (found != world.WalkOrder.end()) blocker = *found;
            }
            if (dynamic_cast<XPerson*>(blocker) != nullptr) accepted = true;
        }
        if (!accepted) continue;
        const std::int64_t dx = target->Position.X - candidate.X;
        const std::int64_t dy = target->Position.Y - candidate.Y;
        const std::int64_t distance = dx * dx + dy * dy;
        if (best != 0 && distance >= bestDistance) continue;
        best = static_cast<std::int16_t>(1 << side);
        bestDistance = distance;
    }
    return best;
}

std::span<const RouteExecutor::PartitionNeighbor> RouteExecutor::FloorPartition::NeighborsOf(int id) const {
    const int start = NeighborStart[static_cast<std::size_t>(id)];
    const int end = NeighborStart[static_cast<std::size_t>(id) + 1];
    return std::span<const PartitionNeighbor>(Neighbors).subspan(static_cast<std::size_t>(start),
                                                                 static_cast<std::size_t>(end - start));
}

// The C# rents these arrays from ArrayPool; here the partition owns vectors.
std::vector<std::int8_t> RouteExecutor::FloorPartition::RentClearedPlacementCache(int count) {
    return std::vector<std::int8_t>(static_cast<std::size_t>(std::max(1, count)));
}

void RouteExecutor::FloorPartition::Release() {
    Cells = {};
    PlacementCache = {};
    NeighborStart = {};
    Neighbors = {};
}

void RouteExecutor::AddClampedRouteCostRect(std::vector<RouteCostRect>& rects, const World::RoomMap& map, int minX,
                                            int minY, int maxX, int maxY, int cost, std::uint16_t room, int inflateX,
                                            int inflateY) {
    minX = std::max(0, minX - inflateX);
    minY = std::max(0, minY - inflateY);
    maxX = std::min(map.Width * 16, maxX + inflateX);
    maxY = std::min(map.Height * 16, maxY + inflateY);
    if (minX < maxX && minY < maxY) rects.push_back(RouteCostRect{minX, minY, maxX, maxY, cost, room});
}

std::vector<RouteExecutor::RouteCostRect> RouteExecutor::StaticRouteCostRects(
    SimulationWorld& world, const std::shared_ptr<const World::RoomMap>& mapReference, int level) {
    const World::RoomMap& map = *mapReference;
    std::shared_ptr<const World::LotFoundation> lotFoundation;
    if (level == 1 && world.LotFoundation && world.LotFoundation->Any()) lotFoundation = world.LotFoundation;
    if (const auto* found = world.RouteWallRectCache.Find(level)) {
        const RouteWallRects& entry = **found;
        if (entry.Map == mapReference && entry.MapRevision == map.WallRevision && entry.Foundation == lotFoundation &&
            entry.FoundationRevision == (lotFoundation ? lotFoundation->Revision() : 0))
            return entry.Rects;
    }

    std::vector<RouteCostRect> rects;
    constexpr int roomWallClearanceInflate = 7;
    const auto addRouteCostRect = [&](int minX, int minY, int maxX, int maxY) {
        AddClampedRouteCostRect(rects, map, minX, minY, maxX, maxY, 10'000, World::RoomMap::NoRoom,
                                roomWallClearanceInflate, roomWallClearanceInflate);
    };
    const auto dividing = [](std::uint16_t category) {
        return !(category == 3 || category == 5 || category == 6 || category == 15 || category == 23);
    };
    for (int tileY = 0; tileY < map.Height; tileY++)
        for (int tileX = 0; tileX < map.Width; tileX++) {
            const auto walls = map.ExpandedWallAt(tileX, tileY);
            if (!walls) continue;
            const std::uint32_t mask = walls->UInt32At(0);
            if ((mask & 0x33) == 0) continue;
            if ((mask & 1) != 0 && dividing(walls->WallCategory(1)))
                addRouteCostRect(tileX * 16, tileY * 16, tileX * 16, (tileY + 1) * 16);
            if ((mask & 2) != 0 && dividing(walls->WallCategory(2)))
                addRouteCostRect(tileX * 16, tileY * 16, (tileX + 1) * 16, tileY * 16);
            if ((mask & 0x10) != 0 && dividing(walls->WallCategory(0x10))) {
                addRouteCostRect(tileX * 16 + 4, tileY * 16 + 12, tileX * 16 + 4, tileY * 16 + 12);
                addRouteCostRect(tileX * 16 + 12, tileY * 16 + 4, tileX * 16 + 12, tileY * 16 + 4);
            }
            if ((mask & 0x20) != 0 && dividing(walls->WallCategory(0x20))) {
                addRouteCostRect(tileX * 16 + 4, tileY * 16 + 4, tileX * 16 + 4, tileY * 16 + 4);
                addRouteCostRect(tileX * 16 + 12, tileY * 16 + 12, tileX * 16 + 12, tileY * 16 + 12);
            }
        }

    if (lotFoundation)
        for (int tileY = 0; tileY < map.Height; tileY++)
            for (int tileX = 0; tileX < map.Width; tileX++) {
                if (tileX > 0 && lotFoundation->EdgeBlocked(tileX - 1, tileY, tileX, tileY))
                    addRouteCostRect(tileX * 16, tileY * 16, tileX * 16, (tileY + 1) * 16);
                if (tileY > 0 && lotFoundation->EdgeBlocked(tileX, tileY - 1, tileX, tileY))
                    addRouteCostRect(tileX * 16, tileY * 16, (tileX + 1) * 16, tileY * 16);
            }

    const int foundationRevision = lotFoundation ? lotFoundation->Revision() : 0;
    world.RouteWallRectCache.Set(level, std::make_shared<const RouteWallRects>(RouteWallRects{
                                            mapReference, map.WallRevision, lotFoundation, foundationRevision, rects}));
    return rects;
}

std::unique_ptr<RouteExecutor::FloorPartition> RouteExecutor::TryBuildFloorPartition(
    SimulationWorld& world, XPerson* person, XObject* anchor, bool allowCrossRoom, TreeStack* stack,
    std::optional<TilePoint> startTileOverride, std::optional<TilePoint> startCellCenterOverride) try {
    const auto* found = world.LotRoomMaps.Find(person->Position.Height);
    if (found == nullptr) return nullptr;
    const std::shared_ptr<const World::RoomMap> mapReference = *found;
    const World::RoomMap& map = *mapReference;
    int startPointX = person->Position.X;
    int startPointY = person->Position.Y;
    const TilePoint startTile =
        startTileOverride ? *startTileOverride : TilePoint{startPointX >> 4, startPointY >> 4};
    if (startTile.X < 0 || startTile.Y < 0 || startTile.X >= map.Width || startTile.Y >= map.Height) return nullptr;

    const std::uint16_t startRoom = map.RoomAt(startTile.X, startTile.Y);
    if (startRoom == World::RoomMap::NoRoom) return nullptr;

    std::vector<RouteCostRect> penaltyRects;
    constexpr int wallPenaltyInflate = 8;

    const bool ghostIgnoresWalls = ((*person)[PersonData::IsGhost] & 1) != 0;
    const std::vector<RouteCostRect> staticRects =
        ghostIgnoresWalls ? std::vector<RouteCostRect>{}
                          : StaticRouteCostRects(world, mapReference, person->Position.Height);

    if (startTileOverride && !startCellCenterOverride) {
        if (startPointX == (startTileOverride->X + 1) * 16) startPointX--;
        if (startPointY == (startTileOverride->Y + 1) * 16) startPointY--;
    }
    const int startLookupX = startCellCenterOverride ? startCellCenterOverride->X : startPointX;
    const int startLookupY = startCellCenterOverride ? startCellCenterOverride->Y : startPointY;
    const bool personIsGhost = (person->FootprintFlags614() & 1) != 0 || (person->FootprintFlags634() & 1) != 0;
    const int personHalfSpan = personIsGhost ? 0 : 3;
    const FootprintBounds actorBounds =
        person->FootprintBoundsAt(ObjectPosition{startLookupX, startLookupY, person->Position.Height});
    std::optional<Base::HashSet<std::int16_t>> startOverlappingObjectKeys;
    std::shared_ptr<std::vector<FootprintBounds>> startOverlappingBounds;

    const auto addRouteCostRect = [&](int minX, int minY, int maxX, int maxY, int cost, std::uint16_t room,
                                      int inflateX, int inflateY) {
        AddClampedRouteCostRect(penaltyRects, map, minX, minY, maxX, maxY, cost, room, inflateX, inflateY);
    };
    const auto addOverlappingBounds = [&](const FootprintBounds& bounds) {
        if (!startOverlappingBounds) startOverlappingBounds = std::make_shared<std::vector<FootprintBounds>>();
        startOverlappingBounds->push_back(FootprintBounds{bounds.MaxX + personHalfSpan, bounds.MaxY + personHalfSpan,
                                                          bounds.MinX - personHalfSpan, bounds.MinY - personHalfSpan});
    };

    // Snapshots the object list because routing check scripts can mutate the lot object collection
    // during evaluation.
    if (!personIsGhost) {
        const std::vector<XObject*> walkOrder = world.WalkOrder;
        for (XObject* item : walkOrder) {
            if (item->Id == person->Id || item->Position.Height != person->Position.Height) continue;
            if (world.ResolveParentContainer(item) != nullptr) continue;

            const std::int16_t routePenalty = (*item)[ObjectData::RoutePenalty];
            const auto objectFlags = static_cast<std::uint16_t>((*item)[ObjectData::Flags]);
            const bool ignoreZeroPenalty =
                (objectFlags & 0x0004) != 0 ? (objectFlags & 0x0002) == 0 : (objectFlags & 0x0010) != 0;
            if (routePenalty == 0 && ignoreZeroPenalty) continue;

            if (item->TypeRecord && item->TypeRecord->ObjectType == 2) {
                if (item->Id == anchor->Id || GetDistanceToPrimitive::DistanceBetween(person, item) > 3.0) continue;
            } else {
                const std::int16_t checkTree = SimulationWorld::FunctionTreeId(item, 5);
                if (checkTree != 0 && item->TypeRecord && item->TypeRecord->BehaviorScope) {
                    const auto scope = item->TypeRecord->BehaviorScope;
                    if (TreeRunner::RunWithParameters(world, item, scope, checkTree, person->StackObjectKey(), {}))
                        continue;
                }
            }

            const int routeCost = routePenalty == 0 ? IntMax : 10;
            FootprintBounds bounds;
            if (auto* itemPerson = dynamic_cast<XPerson*>(item)) {
                itemPerson->RefreshFootprintBounds();
                bounds = itemPerson->FootprintBounds;
            } else {
                bounds = SimulationWorld::PlacementFootprintBounds(item, item->Position);
            }
            const auto itemRoom = static_cast<std::uint16_t>(item->RoomWord84());
            const bool intersectsActor = bounds.MinX < actorBounds.MaxX && actorBounds.MinX < bounds.MaxX &&
                                         bounds.MinY < actorBounds.MaxY && actorBounds.MinY < bounds.MaxY;
            if (!intersectsActor) {
                const int obstacleInflate =
                    (item->TypeRecord && item->TypeRecord->ObjectType == 2) || routeCost == IntMax || routeCost > 7
                        ? personHalfSpan
                        : 0;
                addRouteCostRect(bounds.MinX, bounds.MinY, bounds.MaxX, bounds.MaxY, routeCost, itemRoom,
                                 obstacleInflate, obstacleInflate);
            } else if (item->ClockManagerIndex > 0) {
                if (!startOverlappingObjectKeys) startOverlappingObjectKeys.emplace();
                startOverlappingObjectKeys->Add(item->ClockManagerIndex);
                addOverlappingBounds(bounds);
            }
            if (!(item->TypeRecord && item->TypeRecord->ObjectType == 8)) continue;
            const std::uint32_t wallFlags = RotatedWallMask(item);
            if ((wallFlags & 0x0001) != 0)
                addRouteCostRect(bounds.MinX, bounds.MinY, bounds.MaxX + 1, bounds.MaxY, 10'000, itemRoom,
                                 wallPenaltyInflate, wallPenaltyInflate);
            if ((wallFlags & 0x0004) != 0)
                addRouteCostRect(bounds.MinX, bounds.MaxY - 1, bounds.MaxX, bounds.MaxY, 10'000, itemRoom,
                                 wallPenaltyInflate, wallPenaltyInflate);
            if ((wallFlags & 0x0010) != 0)
                addRouteCostRect(bounds.MaxX - 1, bounds.MinY, bounds.MaxX, bounds.MaxY, 10'000, itemRoom,
                                 wallPenaltyInflate, wallPenaltyInflate);
            if ((wallFlags & 0x0040) != 0)
                addRouteCostRect(bounds.MinX, bounds.MinY, bounds.MaxX, bounds.MinY + 1, 10'000, itemRoom,
                                 wallPenaltyInflate, wallPenaltyInflate);
        }

        if ((*person)[PersonData::Sitting] == 1) {
            XObject* seatedContainer = ResolveSeatedContainer(world, person);
            if (seatedContainer != nullptr && seatedContainer->ClockManagerIndex > 0) {
                if (!startOverlappingObjectKeys) startOverlappingObjectKeys.emplace();
                if (startOverlappingObjectKeys->Add(seatedContainer->ClockManagerIndex))
                    addOverlappingBounds(
                        SimulationWorld::PlacementFootprintBounds(seatedContainer, seatedContainer->Position));
            }
        }
    }

    const int mapWidth = map.Width;
    const int mapHeight = map.Height;
    const int tileCount = mapWidth * mapHeight;
    std::vector<PartitionCell> singleTileCells(static_cast<std::size_t>(tileCount));
    std::vector<std::uint8_t> tilePresent(static_cast<std::size_t>(tileCount));
    // An empty list is the C#'s null; a split tile always has cells.
    std::vector<std::vector<PartitionCell>> splitTileCells(static_cast<std::size_t>(tileCount));

    for (int tileY = 0; tileY < mapHeight; tileY++)
        for (int tileX = 0; tileX < mapWidth; tileX++) {
            const std::uint16_t room = map.RoomAt(tileX, tileY);
            if (room == World::RoomMap::NoRoom || (!allowCrossRoom && room != startRoom)) continue;
            const int minX = tileX * 16;
            const int minY = tileY * 16;
            const int maxX = minX + 16;
            const int maxY = minY + 16;
            const auto tileIdx = static_cast<std::size_t>(tileY * mapWidth + tileX);
            singleTileCells[tileIdx] = PartitionCell{minX, minY, maxX, maxY, minX + 8, minY + 8, room, 0};
            tilePresent[tileIdx] = 1;
        }

    const int rectCount = static_cast<int>(staticRects.size() + penaltyRects.size());
    if (rectCount > 0) {
        std::vector<PartitionCell> nextTileCells;
        nextTileCells.reserve(16);
        std::array<int, 4> xValues{};
        std::array<int, 4> yValues{};
        const int staticCount = static_cast<int>(staticRects.size());
        for (int rectIndex = 0; rectIndex < rectCount; rectIndex++) {
            const RouteCostRect rect = rectIndex < staticCount
                                           ? staticRects[static_cast<std::size_t>(rectIndex)]
                                           : penaltyRects[static_cast<std::size_t>(rectIndex - staticCount)];
            const int txMin = std::max(0, rect.MinX >> 4);
            const int txMax = std::min(mapWidth - 1, (rect.MaxX - 1) >> 4);
            const int tyMin = std::max(0, rect.MinY >> 4);
            const int tyMax = std::min(mapHeight - 1, (rect.MaxY - 1) >> 4);
            const auto outside = [&](const PartitionCell& cell) {
                return (rect.Room != World::RoomMap::NoRoom && cell.Room != rect.Room) || rect.MinX >= cell.MaxX ||
                       rect.MaxX <= cell.MinX || rect.MinY >= cell.MaxY || rect.MaxY <= cell.MinY;
            };
            // Cuts a cell along the rectangle's edges.
            const auto split = [&](const PartitionCell& cell, int xCount, int yCount,
                                   std::vector<PartitionCell>& into) {
                for (int y = 0; y < yCount - 1; y++)
                    for (int x = 0; x < xCount - 1; x++) {
                        const int minX = xValues[x];
                        const int maxX = xValues[x + 1];
                        const int minY = yValues[y];
                        const int maxY = yValues[y + 1];
                        const int centerX = minX + (maxX - minX) / 2;
                        const int centerY = minY + (maxY - minY) / 2;
                        const bool inside = centerX >= rect.MinX && centerX < rect.MaxX && centerY >= rect.MinY &&
                                            centerY < rect.MaxY;
                        into.push_back(PartitionCell{minX, minY, maxX, maxY, centerX, centerY, cell.Room,
                                                     inside ? std::max(cell.Cost, rect.Cost) : cell.Cost});
                    }
            };
            for (int ty = tyMin; ty <= tyMax; ty++)
                for (int tx = txMin; tx <= txMax; tx++) {
                    const auto tileIdx = static_cast<std::size_t>(ty * mapWidth + tx);
                    if (!tilePresent[tileIdx]) continue;
                    std::vector<PartitionCell>& existingList = splitTileCells[tileIdx];
                    if (existingList.empty()) {
                        const PartitionCell cell = singleTileCells[tileIdx];
                        if (outside(cell)) continue;

                        const int xCount = SortedUnique4(cell.MinX, cell.MaxX,
                                                         std::clamp(rect.MinX, cell.MinX, cell.MaxX),
                                                         std::clamp(rect.MaxX, cell.MinX, cell.MaxX), xValues);
                        const int yCount = SortedUnique4(cell.MinY, cell.MaxY,
                                                         std::clamp(rect.MinY, cell.MinY, cell.MaxY),
                                                         std::clamp(rect.MaxY, cell.MinY, cell.MaxY), yValues);
                        if (xCount == 2 && yCount == 2) {
                            const bool inside = cell.CenterX >= rect.MinX && cell.CenterX < rect.MaxX &&
                                                cell.CenterY >= rect.MinY && cell.CenterY < rect.MaxY;
                            if (inside && rect.Cost > cell.Cost) singleTileCells[tileIdx].Cost = rect.Cost;
                            continue;
                        }

                        existingList.reserve(static_cast<std::size_t>((xCount - 1) * (yCount - 1)));
                        split(cell, xCount, yCount, existingList);
                    } else {
                        nextTileCells.clear();
                        bool changed = false;
                        for (std::size_t i = 0; i < existingList.size(); i++) {
                            const PartitionCell cell = existingList[i];
                            if (outside(cell)) {
                                nextTileCells.push_back(cell);
                                continue;
                            }

                            changed = true;
                            const int xCount = SortedUnique4(cell.MinX, cell.MaxX,
                                                             std::clamp(rect.MinX, cell.MinX, cell.MaxX),
                                                             std::clamp(rect.MaxX, cell.MinX, cell.MaxX), xValues);
                            const int yCount = SortedUnique4(cell.MinY, cell.MaxY,
                                                             std::clamp(rect.MinY, cell.MinY, cell.MaxY),
                                                             std::clamp(rect.MaxY, cell.MinY, cell.MaxY), yValues);
                            split(cell, xCount, yCount, nextTileCells);
                        }
                        if (changed) existingList = nextTileCells;
                    }
                }
        }
    }

    std::vector<PartitionCell> cells;
    std::size_t total = 0;  // counted first: growing by doubling takes a small heap past its end
    for (std::size_t tileIdx = 0; tileIdx < static_cast<std::size_t>(tileCount); tileIdx++)
        if (tilePresent[tileIdx]) total += std::max<std::size_t>(splitTileCells[tileIdx].size(), 1);
    cells.reserve(total);
    for (std::size_t tileIdx = 0; tileIdx < static_cast<std::size_t>(tileCount); tileIdx++) {
        if (!tilePresent[tileIdx]) continue;
        const std::vector<PartitionCell>& list = splitTileCells[tileIdx];
        if (!list.empty())
            cells.insert(cells.end(), list.begin(), list.end());
        else
            cells.push_back(singleTileCells[tileIdx]);
    }
    const int cellCount = static_cast<int>(cells.size());

    int startId = -1;
    for (int id = 0; id < cellCount; id++) {
        const PartitionCell& cell = cells[static_cast<std::size_t>(id)];
        if (startLookupX >= cell.MinX && startLookupX < cell.MaxX && startLookupY >= cell.MinY &&
            startLookupY < cell.MaxY) {
            startId = id;
            break;
        }
    }
    if (startId < 0) return nullptr;

    struct Link {
        int First = 0;
        int Second = 0;
        int X = 0;
        int Y = 0;
    };
    std::vector<Link> links;
    links.reserve(static_cast<std::size_t>(cellCount) * 2);
    Base::Dictionary<int, std::vector<int>> minXEdges;
    Base::Dictionary<int, std::vector<int>> maxXEdges;
    Base::Dictionary<int, std::vector<int>> minYEdges;
    Base::Dictionary<int, std::vector<int>> maxYEdges;
    for (int id = 0; id < cellCount; id++) {
        const PartitionCell& cell = cells[static_cast<std::size_t>(id)];
        AddEdge(minXEdges, cell.MinX, id);
        AddEdge(maxXEdges, cell.MaxX, id);
        AddEdge(minYEdges, cell.MinY, id);
        AddEdge(maxYEdges, cell.MaxY, id);
    }
    const auto at = [&](int id) -> const PartitionCell& { return cells[static_cast<std::size_t>(id)]; };
    const auto connect = [&](int firstId, int secondId) {
        const TilePoint point = FindPartitionInterface(at(firstId), at(secondId));
        links.push_back(Link{firstId, secondId, point.X, point.Y});
    };
    // Cells along one edge line do not overlap, so these sorts have no ties.
    const auto compareByMinY = [&](int a, int b) { return at(a).MinY < at(b).MinY; };
    const auto compareByMinX = [&](int a, int b) { return at(a).MinX < at(b).MinX; };
    for (auto& edge : maxXEdges) {
        std::vector<int>* rightCells = minXEdges.Find(edge.first);
        if (rightCells == nullptr) continue;
        std::vector<int>& leftCells = edge.second;
        std::sort(leftCells.begin(), leftCells.end(), compareByMinY);
        std::sort(rightCells->begin(), rightCells->end(), compareByMinY);
        std::size_t li = 0;
        std::size_t ri = 0;
        while (li < leftCells.size() && ri < rightCells->size()) {
            const int leftId = leftCells[li];
            const int rightId = (*rightCells)[ri];
            const PartitionCell& left = at(leftId);
            const PartitionCell& right = at(rightId);
            if (std::max(left.MinY, right.MinY) < std::min(left.MaxY, right.MaxY)) connect(leftId, rightId);
            if (left.MaxY <= right.MaxY)
                li++;
            else
                ri++;
        }
    }
    for (auto& edge : maxYEdges) {
        std::vector<int>* lowerCells = minYEdges.Find(edge.first);
        if (lowerCells == nullptr) continue;
        std::vector<int>& upperCells = edge.second;
        std::sort(upperCells.begin(), upperCells.end(), compareByMinX);
        std::sort(lowerCells->begin(), lowerCells->end(), compareByMinX);
        std::size_t ui = 0;
        std::size_t li = 0;
        while (ui < upperCells.size() && li < lowerCells->size()) {
            const int upperId = upperCells[ui];
            const int lowerId = (*lowerCells)[li];
            const PartitionCell& upper = at(upperId);
            const PartitionCell& lower = at(lowerId);
            if (std::max(upper.MinX, lower.MinX) < std::min(upper.MaxX, lower.MaxX)) connect(upperId, lowerId);
            if (upper.MaxX <= lower.MaxX)
                ui++;
            else
                li++;
        }
    }

    std::vector<int> neighborStart(static_cast<std::size_t>(cellCount) + 1);
    for (const Link& link : links) {
        neighborStart[static_cast<std::size_t>(link.First) + 1]++;
        neighborStart[static_cast<std::size_t>(link.Second) + 1]++;
    }
    for (std::size_t id = 0; id < static_cast<std::size_t>(cellCount); id++) neighborStart[id + 1] += neighborStart[id];
    std::vector<PartitionNeighbor> neighbors(links.size() * 2);
    std::vector<int> neighborFill(neighborStart.begin(), neighborStart.begin() + cellCount);
    for (const Link& link : links) {
        neighbors[static_cast<std::size_t>(neighborFill[static_cast<std::size_t>(link.First)]++)] =
            PartitionNeighbor{link.Second, link.X, link.Y};
        neighbors[static_cast<std::size_t>(neighborFill[static_cast<std::size_t>(link.Second)]++)] =
            PartitionNeighbor{link.First, link.X, link.Y};
    }

    auto partition = std::make_unique<FloorPartition>();
    partition->World = &world;
    partition->Person = person;
    partition->Anchor = anchor;
    partition->Stack = stack;
    partition->Map = mapReference;
    partition->StartTile = startTile;
    partition->StartPointX = startPointX;
    partition->StartPointY = startPointY;
    partition->StartRoom = startRoom;
    partition->StartId = startId;
    partition->AllowCrossRoom = allowCrossRoom;
    partition->Cells = std::move(cells);
    partition->CellCount = cellCount;
    partition->NeighborStart = std::move(neighborStart);
    partition->Neighbors = std::move(neighbors);
    partition->StartOverlappingObjectKeys = std::move(startOverlappingObjectKeys);
    partition->StartOverlappingBounds = std::move(startOverlappingBounds);
    partition->PlacementCache = FloorPartition::RentClearedPlacementCache(cellCount);
    return partition;
} catch (const std::bad_alloc&) {
    // Short of memory (the PS2): the walk is given up, as when there is no way, and tried again later.
    std::fputs("route: out of memory, no path this time\n", stderr);
    if (Base::RecoveredFromShortage) Base::RecoveredFromShortage();
    return nullptr;
}

bool RouteExecutor::TryPath(SimulationWorld& world, XPerson* person, ObjectPosition destination, XObject* anchor,
                            Path& path, double& pathCost, bool, const RoutingSlotRequest*, TreeStack* stack,
                            std::optional<TilePoint> startTileOverride,
                            std::optional<TilePoint> startCellCenterOverride, bool allowCrossRoom) {
    path.clear();
    pathCost = std::numeric_limits<double>::infinity();
    if (destination.Height != person->Position.Height) return false;
    const auto* found = world.LotRoomMaps.Find(person->Position.Height);
    if (found == nullptr) return false;
    const std::shared_ptr<const World::RoomMap> map = *found;
    const TilePoint endTile{destination.X >> 4, destination.Y >> 4};
    if (endTile.X < 0 || endTile.Y < 0 || endTile.X >= map->Width || endTile.Y >= map->Height) return false;
    const std::uint16_t endRoom = map->RoomAt(endTile.X, endTile.Y);
    if (endRoom == World::RoomMap::NoRoom) return false;
    const TilePoint startTile =
        startTileOverride ? *startTileOverride : TilePoint{person->Position.X >> 4, person->Position.Y >> 4};
    if (startTile.X < 0 || startTile.Y < 0 || startTile.X >= map->Width || startTile.Y >= map->Height) return false;
    if (!allowCrossRoom && map->RoomAt(startTile.X, startTile.Y) != endRoom) return false;
    const auto partition = TryBuildFloorPartition(world, person, anchor, allowCrossRoom, stack, startTileOverride,
                                                  startCellCenterOverride);
    if (!partition) return false;
    const Finally release{[&] { partition->Release(); }};
    return TryPathWithPartition(*partition, destination, path, pathCost);
}

bool RouteExecutor::TryPathWithPartition(FloorPartition& partition, ObjectPosition destination, Path& path,
                                         double& pathCost) try {
    path.clear();
    pathCost = std::numeric_limits<double>::infinity();
    SimulationWorld& world = *partition.World;
    XPerson* person = partition.Person;
    if (destination.Height != person->Position.Height) return false;
    const World::RoomMap& map = *partition.Map;
    const TilePoint endTile{destination.X >> 4, destination.Y >> 4};
    if (endTile.X < 0 || endTile.Y < 0 || endTile.X >= map.Width || endTile.Y >= map.Height) return false;
    const std::uint16_t endRoom = map.RoomAt(endTile.X, endTile.Y);
    if (endRoom == World::RoomMap::NoRoom) return false;
    if (!partition.AllowCrossRoom && partition.StartRoom != endRoom) return false;

    const std::vector<PartitionCell>& cells = partition.Cells;
    const auto at = [&](int id) -> const PartitionCell& { return cells[static_cast<std::size_t>(id)]; };
    const int startId = partition.StartId;
    int endId = -1;
    for (int id = 0; id < partition.CellCount; id++) {
        const PartitionCell& cell = at(id);
        if (destination.X >= cell.MinX && destination.X < cell.MaxX && destination.Y >= cell.MinY &&
            destination.Y < cell.MaxY) {
            endId = id;
            break;
        }
    }
    if (endId < 0) return false;

    XObject* anchor = partition.Anchor;
    TreeStack* stack = partition.Stack;
    const TilePoint startTile = partition.StartTile;
    const int startPointX = partition.StartPointX;
    const int startPointY = partition.StartPointY;
    const std::uint16_t startRoom = partition.StartRoom;

    const int nodeCount = partition.CellCount;
    // (Estimate, Cost, Sequence, id). The sequence makes every priority distinct.
    using QueueEntry = std::tuple<float, float, std::int64_t, int>;
    std::priority_queue<QueueEntry, std::vector<QueueEntry>, std::greater<QueueEntry>> queue;
    // Floats: the PS2 has no double arithmetic, and these loops are most of a long route search.
    std::vector<float> costs(static_cast<std::size_t>(nodeCount), std::numeric_limits<float>::infinity());
    std::vector<int> previous(static_cast<std::size_t>(nodeCount));
    std::vector<std::uint8_t> visited(static_cast<std::size_t>(nodeCount));
    world.EnterPersonCollisionScope();
    const Finally scope{[&] { world.ExitPersonCollisionScope(); }};

    costs[static_cast<std::size_t>(startId)] = 0.0f;
    int visitedCount = 0;
    std::int64_t sequence = 0;
    int rejectedPlacements = 0;
    int rejectedEdges = 0;
    std::vector<std::int8_t>& placementCache = partition.PlacementCache;
    auto* anchorPerson = dynamic_cast<XPerson*>(anchor);
    const FootprintBounds anchorRawBounds =
        anchorPerson != nullptr ? anchorPerson->FootprintBoundsAt(anchor->Position)
                                : SimulationWorld::PlacementFootprintBounds(anchor, anchor->Position);
    const int anchorInflate =
        (person->FootprintFlags614() & 1) != 0 || (person->FootprintFlags634() & 1) != 0 ? 0 : 3;
    const bool ghostIgnoresWalls = ((*person)[PersonData::IsGhost] & 1) != 0;
    const int anchorInfMinX = anchorRawBounds.MinX - anchorInflate;
    const int anchorInfMinY = anchorRawBounds.MinY - anchorInflate;
    const int anchorInfMaxX = anchorRawBounds.MaxX + anchorInflate;
    const int anchorInfMaxY = anchorRawBounds.MaxY + anchorInflate;
    const bool destinationInAnchorCollar = destination.X >= anchorInfMinX && destination.X < anchorInfMaxX &&
                                           destination.Y >= anchorInfMinY && destination.Y < anchorInfMaxY;
    const auto isAnchorCollarForGoal = [&](int id) {
        if (!destinationInAnchorCollar) return false;
        const PartitionCell& c = at(id);
        return c.CenterX >= anchorInfMinX && c.CenterX < anchorInfMaxX && c.CenterY >= anchorInfMinY &&
               c.CenterY < anchorInfMaxY;
    };
    const auto isStartOverlapCollar = [&](int id) {
        if (!partition.StartOverlappingBounds || partition.StartOverlappingBounds->empty()) return false;
        const PartitionCell& c = at(id);
        for (const FootprintBounds& b : *partition.StartOverlappingBounds)
            if (c.CenterX >= b.MinX && c.CenterX < b.MaxX && c.CenterY >= b.MinY && c.CenterY < b.MaxY) return true;
        return false;
    };
    const auto canVisit = [&](int id) {
        if (id == startId || id == endId) return true;
        if (isAnchorCollarForGoal(id)) {
            const PartitionCell& collarCell = at(id);
            const ObjectPosition collarCandidate{collarCell.CenterX, collarCell.CenterY, person->Position.Height};
            if (Walkable(world, person, anchor, collarCandidate, nullptr, false, stack)) return true;
            return world.LastPlacementFailureCode == 0x0b &&
                   world.LastPlacementBlockingObjectId == anchor->ClockManagerIndex;
        }
        if (placementCache[static_cast<std::size_t>(id)] != 0)
            return placementCache[static_cast<std::size_t>(id)] > 0;
        const PartitionCell& cell = at(id);
        const ObjectPosition candidate{cell.CenterX, cell.CenterY, person->Position.Height};
        bool allowed = Walkable(world, person, anchor, candidate, nullptr, false, stack);
        if (!allowed && partition.StartOverlappingObjectKeys && partition.StartOverlappingObjectKeys->Count() > 0 &&
            isStartOverlapCollar(id) && world.LastPlacementFailureCode == 0x0b &&
            partition.StartOverlappingObjectKeys->Contains(world.LastPlacementBlockingObjectId)) {
            allowed = ghostIgnoresWalls ||
                      (static_cast<std::uint16_t>((*person)[ObjectData::PlacementFlags]) & 0x0400) != 0 ||
                      !world.FootprintIntersectsWall(person->FootprintBoundsAt(candidate), candidate.Height);
        }
        placementCache[static_cast<std::size_t>(id)] = allowed ? std::int8_t{1} : std::int8_t{-1};
        if (!allowed) rejectedPlacements++;
        return allowed;
    };
    queue.emplace(DistanceBetweenNodeCenters(at(startId), at(endId)), 0.0f, sequence++, startId);

    while (!queue.empty()) {
        const auto [queuedEstimate, queuedCost, queuedSequence, currentId] = queue.top();
        queue.pop();
        if (queuedCost != costs[static_cast<std::size_t>(currentId)] ||
            visited[static_cast<std::size_t>(currentId)] != 0)
            continue;
        visited[static_cast<std::size_t>(currentId)] = 1;
        visitedCount++;
        const float currentCost = costs[static_cast<std::size_t>(currentId)];
        if (currentId == endId) {
            pathCost = currentCost;
            break;
        }
        const PartitionCell current = at(currentId);
        for (const auto& [nextId, interfaceX, interfaceY] : partition.NeighborsOf(currentId)) {
            if (nextId < 0 || visited[static_cast<std::size_t>(nextId)] != 0) continue;
            const PartitionCell next = at(nextId);
            if (nextId != endId && !isAnchorCollarForGoal(nextId) && next.Cost == IntMax) {
                rejectedEdges++;
                continue;
            }
            if (!canVisit(nextId)) continue;
            const TilePoint fromTile{current.CenterX >> 4, current.CenterY >> 4};
            const TilePoint toTile{next.CenterX >> 4, next.CenterY >> 4};
            if (!ghostIgnoresWalls) {
                if (fromTile == toTile) {
                    if (current.Room != next.Room) {
                        rejectedEdges++;
                        continue;
                    }
                } else if (!CanStep(world, map, fromTile, toTile)) {
                    rejectedEdges++;
                    continue;
                }
            }

            const int dx1 = interfaceX - current.CenterX;
            const int dy1 = interfaceY - current.CenterY;
            const int dx2 = next.CenterX - interfaceX;
            const int dy2 = next.CenterY - interfaceY;
            const float edgeDistance = std::sqrt(static_cast<float>(dx1 * dx1 + dy1 * dy1)) +
                                       std::sqrt(static_cast<float>(dx2 * dx2 + dy2 * dy2));
            const float edgeCost =
                static_cast<float>((current.Cost + std::int64_t{2} + next.Cost) >> 1) * edgeDistance;
            const float nextCost = currentCost + edgeCost;
            if (costs[static_cast<std::size_t>(nextId)] <= nextCost) continue;
            costs[static_cast<std::size_t>(nextId)] = nextCost;
            previous[static_cast<std::size_t>(nextId)] = currentId;
            queue.emplace(nextCost + DistanceBetweenNodeCenters(next, at(endId)), nextCost, sequence++, nextId);
        }
    }

    if (world.CaptureExecutionTrace) {
        std::map<std::uint16_t, int> roomCounts;
        for (int id = 0; id < nodeCount; id++) {
            if (visited[static_cast<std::size_t>(id)] == 0) continue;
            roomCounts[at(id).Room]++;
        }
        std::string visitedRooms;
        for (const auto& [room, count] : roomCounts) {
            if (!visitedRooms.empty()) visitedRooms += ",";
            visitedRooms += std::format("{}:{}", room, count);
        }
        world.RouteSearchTrace.push_back(SimulationRouteSearchTrace{person->Id, destination, startTile, endTile,
                                                                    startRoom, endRoom, visitedCount,
                                                                    rejectedPlacements, rejectedEdges, visitedRooms});
    }
    if (!std::isfinite(pathCost)) return false;

    const auto toWaypoint = [](TilePoint point, const PartitionCell& cell) {
        return RouteWaypoint{
            std::clamp(point.X >> 4, cell.MinX >> 4, std::max(cell.MinX >> 4, (cell.MaxX - 1) >> 4)),
            std::clamp(point.Y >> 4, cell.MinY >> 4, std::max(cell.MinY >> 4, (cell.MaxY - 1) >> 4)),
            point.X,
            point.Y,
            cell.CenterX,
            cell.CenterY,
            false};
    };

    std::vector<int> reverse{endId};
    while (reverse.back() != startId) reverse.push_back(previous[static_cast<std::size_t>(reverse.back())]);
    std::reverse(reverse.begin(), reverse.end());
    const int reverseCount = static_cast<int>(reverse.size());
    if (reverseCount == 1) {
        const bool singlePoint = startPointX == destination.X && startPointY == destination.Y;
        path.push_back(RouteWaypoint{startTile.X, startTile.Y, startPointX, startPointY, at(startId).CenterX,
                                     at(startId).CenterY, singlePoint});
        if (!singlePoint)
            path.push_back(RouteWaypoint{endTile.X, endTile.Y, destination.X, destination.Y, at(endId).CenterX,
                                         at(endId).CenterY, true});
    } else {
        std::vector<TilePoint> smoothedPoints;
        smoothedPoints.reserve(reverse.size());
        smoothedPoints.push_back(TilePoint{startPointX, startPointY});
        for (int i = 1; i < reverseCount - 1; i++) {
            const PartitionCell& cell = at(reverse[static_cast<std::size_t>(i)]);
            smoothedPoints.push_back(TilePoint{cell.CenterX, cell.CenterY});
        }
        smoothedPoints.push_back(TilePoint{destination.X, destination.Y});
        SmoothPartitionPath(cells, reverse, smoothedPoints);
        path.push_back(RouteWaypoint{startTile.X, startTile.Y, startPointX, startPointY, at(startId).CenterX,
                                     at(startId).CenterY, false});
        for (int i = 1; i < reverseCount - 1; i++) {
            const PartitionCell& cell = at(reverse[static_cast<std::size_t>(i)]);
            path.push_back(toWaypoint(smoothedPoints[static_cast<std::size_t>(i)], cell));
        }
        const PartitionCell prevCell = at(reverse[reverse.size() - 2]);
        const PartitionCell endCell = at(endId);
        const TilePoint prevPt = smoothedPoints[smoothedPoints.size() - 2];
        TilePoint entryPoint;
        if (TryClampFinalCellEntry(prevCell, endCell, prevPt, TilePoint{destination.X, destination.Y}, entryPoint) &&
            (entryPoint.X != prevPt.X || entryPoint.Y != prevPt.Y) &&
            (entryPoint.X != destination.X || entryPoint.Y != destination.Y))
            path.push_back(toWaypoint(entryPoint, endCell));
        if (path.back().X == destination.X && path.back().Y == destination.Y && path.back().TileX == endTile.X &&
            path.back().TileY == endTile.Y)
            path.back().IsDestination = true;
        else
            path.push_back(RouteWaypoint{endTile.X, endTile.Y, destination.X, destination.Y, at(endId).CenterX,
                                         at(endId).CenterY, true});
    }
    if (world.CaptureExecutionTrace) {
        std::string crossings;
        std::uint16_t previousRoom = World::RoomMap::NoRoom;
        for (const RouteWaypoint& point : path) {
            const std::uint16_t room = map.RoomAt(point.TileX, point.TileY);
            if (crossings.empty())
                crossings = std::format("{}@{},{}", room, point.TileX, point.TileY);
            else if (room != previousRoom)
                crossings += std::format("->{}@{},{}", room, point.TileX, point.TileY);
            previousRoom = room;
        }
        world.NativeRouteTrace.push_back(
            SimulationNativeRouteTrace{person->Id, anchor->Id, destination, "path-rooms", crossings});
    }
    return true;
} catch (const std::bad_alloc&) {
    // Short of memory (the PS2): the walk is given up, as when there is no way, and tried again later.
    std::fputs("route: out of memory, no path this time\n", stderr);
    if (Base::RecoveredFromShortage) Base::RecoveredFromShortage();
    return false;
}

bool RouteExecutor::TryClampFinalCellEntry(const PartitionCell& previousCell, const PartitionCell& endCell,
                                           TilePoint previousPoint, TilePoint destination, TilePoint& entryPoint) {
    entryPoint = TilePoint{};
    if (previousCell.MaxX == endCell.MinX || endCell.MaxX == previousCell.MinX) {
        const int sharedX = previousCell.MaxX == endCell.MinX ? previousCell.MaxX : previousCell.MinX;
        const int minY = std::max(previousCell.MinY, endCell.MinY);
        const int maxY = std::min(previousCell.MaxY, endCell.MaxY);
        if (maxY <= minY || destination.X == previousPoint.X) return false;
        const double crossY = previousPoint.Y + static_cast<double>(sharedX - previousPoint.X) *
                                                    (destination.Y - previousPoint.Y) /
                                                    (destination.X - previousPoint.X);
        if (crossY >= minY && crossY < maxY) return false;
        const int clampedX = std::clamp(sharedX, endCell.MinX, std::max(endCell.MinX, endCell.MaxX - 1));
        const int clampedY = std::clamp(LotSupport::ToInt32(RoundEven(crossY)), minY, maxY - 1);
        entryPoint = TilePoint{clampedX, clampedY};
        return true;
    }
    if (previousCell.MaxY == endCell.MinY || endCell.MaxY == previousCell.MinY) {
        const int sharedY = previousCell.MaxY == endCell.MinY ? previousCell.MaxY : previousCell.MinY;
        const int minX = std::max(previousCell.MinX, endCell.MinX);
        const int maxX = std::min(previousCell.MaxX, endCell.MaxX);
        if (maxX <= minX || destination.Y == previousPoint.Y) return false;
        const double crossX = previousPoint.X + static_cast<double>(sharedY - previousPoint.Y) *
                                                    (destination.X - previousPoint.X) /
                                                    (destination.Y - previousPoint.Y);
        if (crossX >= minX && crossX < maxX) return false;
        const int clampedX = std::clamp(LotSupport::ToInt32(RoundEven(crossX)), minX, maxX - 1);
        const int clampedY = std::clamp(sharedY, endCell.MinY, std::max(endCell.MinY, endCell.MaxY - 1));
        entryPoint = TilePoint{clampedX, clampedY};
        return true;
    }
    return false;
}

void RouteExecutor::SmoothPartitionPath(const std::vector<PartitionCell>& cells, const std::vector<int>& nodeIds,
                                        std::vector<TilePoint>& points) {
    const int nodeCount = static_cast<int>(nodeIds.size());
    if (nodeCount < 3) return;

    for (int pass = 0;; pass++) {
        const std::int64_t divisor = static_cast<std::int64_t>(pass + 1) * (pass + 1);
        const int radius = static_cast<int>(std::max(std::int64_t{1}, 100 / divisor));
        bool moved = false;
        for (int index = 1; index < nodeCount - 1; index++) {
            const PartitionCell& previousCell =
                cells[static_cast<std::size_t>(nodeIds[static_cast<std::size_t>(index - 1)])];
            const PartitionCell& currentCell =
                cells[static_cast<std::size_t>(nodeIds[static_cast<std::size_t>(index)])];
            const int left = std::max(previousCell.MinX, currentCell.MinX - 1);
            const int top = std::max(previousCell.MinY, currentCell.MinY - 1);
            const int right = std::min(previousCell.MaxX, currentCell.MaxX + 1);
            const int bottom = std::min(previousCell.MaxY, currentCell.MaxY + 1);
            const TilePoint point = LotSupport::At(points, index);
            const TilePoint previous = points[static_cast<std::size_t>(index - 1)];
            const TilePoint next = index + 1 < static_cast<int>(points.size())
                                       ? points[static_cast<std::size_t>(index + 1)]
                                       : point;
            TilePoint best = point;
            float bestCost = PointDistance(previous, point) + PointDistance(point, next);

            const auto consider = [&](int x, int y) {
                const TilePoint candidate{x, y};
                const float cost = PointDistance(previous, candidate) + PointDistance(candidate, next);
                if (cost >= bestCost) return;
                bestCost = cost;
                best = candidate;
            };

            if (right - left > 2 && point.X < right - radius) consider(point.X + radius, point.Y);
            if (right - left > 2 && point.X > left + radius) consider(point.X - radius, point.Y);
            if (bottom - top > 2 && point.Y < bottom - radius) consider(point.X, point.Y + radius);
            if (bottom - top > 2 && point.Y > top + radius) consider(point.X, point.Y - radius);

            if (best == point) continue;
            points[static_cast<std::size_t>(index)] = best;
            moved = true;
        }

        if (moved) continue;
        if (radius > 1) continue;
        return;
    }
}

TilePoint RouteExecutor::FindPartitionInterface(const PartitionCell& first, const PartitionCell& second) {
    if (first.MaxX == second.MinX || second.MaxX == first.MinX) {
        const int sharedX = first.MaxX == second.MinX ? first.MaxX : first.MinX;
        const int minY = std::max(first.MinY - 1, second.MinY - 1);
        const int maxY = std::min(first.MaxY + 1, second.MaxY + 1);
        return TilePoint{sharedX, (minY + maxY) / 2};
    }
    const int sharedY = first.MaxY == second.MinY ? first.MaxY : first.MinY;
    const int minX = std::max(first.MinX - 1, second.MinX - 1);
    const int maxX = std::min(first.MaxX + 1, second.MaxX + 1);
    return TilePoint{(minX + maxX) / 2, sharedY};
}

float RouteExecutor::DistanceBetweenNodeCenters(const PartitionCell& first, const PartitionCell& second) {
    const int deltaX = second.CenterX - first.CenterX;
    const int deltaY = second.CenterY - first.CenterY;
    return std::sqrt(static_cast<float>(deltaX * deltaX + deltaY * deltaY));
}

bool RouteExecutor::CanCaptureRouteSnapshot(SimulationWorld& world, const RouteState& route) {
    return world.CaptureExecutionTrace && route.DiagnosticSnapshotCount < 3;
}

RouteState RouteExecutor::TracePortalCallbackSnapshot(SimulationWorld& world, XPerson* person,
                                                      const RouteState& original) {
    if (!CanCaptureRouteSnapshot(world, original)) return original;
    RouteState route = original;
    route.DiagnosticSnapshotCount = route.DiagnosticSnapshotCount + 1;
    person->NativeRoute = route;
    const std::uint16_t currentRoom = RoomKeyAt(world, person->Position);
    const std::uint16_t destinationRoom = RoomKeyAt(world, route.Destination);
    const std::string head =
        std::format("portal={}; function={}; ", route.OpenedPortalId, route.OpenedPortalFunctionObjectId) +
        std::format("position=({},{},{}); roomWord={}; ", person->Position.X, person->Position.Y,
                    person->Position.Height, person->RoomWord84()) +
        std::format("tileRoom={}; destinationRoom={}; ", currentRoom, destinationRoom);
    Trace(world, person, route.AnchorObjectId, route.Destination, "portal-callback-world",
          head + RouteWorldSnapshot(world, person, person->Position, route.Destination));
    return route;
}

std::string RouteExecutor::RouteWorldSnapshot(SimulationWorld& world, XPerson* person, ObjectPosition source,
                                              ObjectPosition destination) {
    XObject* parent = person->ObjectTableEntry((*person)[ObjectData::ParentId]);
    const std::string self = DescribeObject(person);
    const std::string parentText = DescribeObject(parent);
    const std::string sourceTile = TileRootDescription(world, source.X >> 4, source.Y >> 4, source.Height);
    const std::string destinationTile =
        TileRootDescription(world, destination.X >> 4, destination.Y >> 4, destination.Height);
    return std::format("person={} parent={}; sourceTile={}; destinationTile={}", self, parentText, sourceTile,
                       destinationTile);
}

std::string RouteExecutor::TileRootDescription(SimulationWorld& world, int x, int y, int level) {
    const int rootKey = world.TileValueAt(x, y, level);
    XObject* root = rootKey > 0 && rootKey <= std::numeric_limits<std::int16_t>::max()
                        ? world.ObjectTableEntry(static_cast<std::int16_t>(rootKey))
                        : nullptr;
    return std::format("({},{},{})={}:{}", x, y, level, rootKey, DescribeObject(root));
}

std::string RouteExecutor::DescribeObject(const XObject* item) {
    if (item == nullptr) return "null";
    std::string slots;
    for (std::size_t i = 0; i < item->Slots.size() && i < 4; i++) {
        if (i != 0) slots += ",";
        slots += std::to_string(item->Slots[i]);
    }
    return std::format("id={}/key={}/parent={}/", item->Id, item->ClockManagerIndex, (*item)[ObjectData::ParentId]) +
           std::format("container={}/slot={}/slots=[{}]", (*item)[ObjectData::ContainerId],
                       (*item)[ObjectData::SlotHierNumber], slots);
}

std::string RouteExecutor::RejectedEdgeDescription(SimulationWorld& world, const World::RoomMap& map, TilePoint from,
                                                   TilePoint to) {
    const std::int16_t direction = DirectionToWaypoint(from, to);
    const std::uint16_t fromRoom = map.RoomAt(from.X, from.Y);
    const std::uint16_t toRoom = map.RoomAt(to.X, to.Y);
    const bool fromBlocked = world.BlocksRouteDirectionAt(map, from.X, from.Y, direction);
    const int toDirection = (direction + 4) & 7;
    const bool toBlocked = world.BlocksRouteDirectionAt(map, to.X, to.Y, toDirection);
    const std::string fromDetails = RouteBlockDetails(world, map, from.X, from.Y, direction, fromBlocked);
    const std::string toDetails = RouteBlockDetails(world, map, to.X, to.Y, toDirection, toBlocked);
    std::string reason;
    if (fromRoom != toRoom) {
        reason = "cross-room portal authorization rejected";
    } else if (fromBlocked || toBlocked) {
        reason = "endpoint route-block mask";
    } else {
        const std::string horizontal = CardinalEdgeDescription(world, map, from, TilePoint{to.X, from.Y});
        const std::string vertical = CardinalEdgeDescription(world, map, from, TilePoint{from.X, to.Y});
        reason = std::format("diagonal corner blocked; horizontal={}; vertical={}", horizontal, vertical);
    }
    const std::string root = TileRootDescription(world, to.X, to.Y, map.Level);
    return std::format("edge reason={}; direction={}; from=({},{}) room={} {} ", reason, direction, from.X, from.Y,
                       fromRoom, fromDetails) +
           std::format("to=({},{}) room={} {}; root={}", to.X, to.Y, toRoom, toDetails, root);
}

std::string RouteExecutor::CardinalEdgeDescription(SimulationWorld& world, const World::RoomMap& map, TilePoint from,
                                                   TilePoint to) {
    const std::int16_t direction = DirectionToWaypoint(from, to);
    const int reverse = (direction + 4) & 7;
    const bool fromBlocked = world.BlocksRouteDirectionAt(map, from.X, from.Y, direction);
    const bool toBlocked = world.BlocksRouteDirectionAt(map, to.X, to.Y, reverse);
    const std::string fromDetails = RouteBlockDetails(world, map, from.X, from.Y, direction, fromBlocked);
    const std::string toDetails = RouteBlockDetails(world, map, to.X, to.Y, reverse, toBlocked);
    return std::format("from=({},{}) {}; to=({},{}) {}", from.X, from.Y, fromDetails, to.X, to.Y, toDetails);
}

std::uint16_t RouteExecutor::RoomKeyAt(SimulationWorld& world, ObjectPosition position) {
    const auto* map = world.LotRoomMaps.Find(position.Height);
    return map != nullptr &&
                   static_cast<std::uint32_t>(position.X >> 4) < static_cast<std::uint32_t>((*map)->Width) &&
                   static_cast<std::uint32_t>(position.Y >> 4) < static_cast<std::uint32_t>((*map)->Height)
               ? (*map)->RoomAtPosition(position.X, position.Y)
               : World::RoomMap::NoRoom;
}

bool RouteExecutor::CanStep(SimulationWorld& world, const World::RoomMap& map, TilePoint from, TilePoint to) {
    const std::int16_t direction = DirectionToWaypoint(from, to);
    const std::uint16_t fromRoom = map.RoomAt(from.X, from.Y);
    const std::uint16_t toRoom = map.RoomAt(to.X, to.Y);
    if (fromRoom != toRoom) {
        // Room transitions require routing through a portal because static wall blocker masks remain
        // active at door locations.
        return fromRoom != World::RoomMap::NoRoom && toRoom != World::RoomMap::NoRoom &&
               HasPortalForStep(world, map.Level, fromRoom, toRoom, from, to);
    }
    if (world.BlocksRouteDirectionAt(map, from.X, from.Y, direction) ||
        world.BlocksRouteDirectionAt(map, to.X, to.Y, (direction + 4) & 7))
        return false;

    // Avoids one-sided cardinal corner gating to prevent valid diagonal entries from becoming one-way
    // when the reverse side has a blocked orthogonal edge.
    return fromRoom != World::RoomMap::NoRoom;
}

std::vector<XObject*> RouteExecutor::Portals(SimulationWorld& world) {
    std::vector<XObject*> portals;
    for (XObject* item : world.WalkOrder)
        if (item->RuntimeClass == Formats::ObjectClass::Portal && SimulationWorld::FunctionTreeId(item, 0x0f) != 0)
            portals.push_back(item);
    return portals;
}

}  // namespace SimsEngine::Simulation
