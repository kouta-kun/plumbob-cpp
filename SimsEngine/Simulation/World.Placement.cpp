#include "SimsEngine/Simulation/SimulationWorld.hpp"

#include <algorithm>
#include <limits>
#include <unordered_set>

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/Simulation/FindLocationParams.hpp"
#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/Simulation/INeighborhoodFamilies.hpp"
#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

namespace {

bool IsMultiTileClass(const XObject* item) {
    return item->RuntimeClass == Formats::ObjectClass::MultiTileObject ||
           item->RuntimeClass == Formats::ObjectClass::Portal;
}

bool IsPortal(const XObject* item) { return item->RuntimeClass == Formats::ObjectClass::Portal; }

int Objd(const XObject* item, Formats::ObjdField field) { return item->Definition[static_cast<int>(field)]; }

std::uint16_t Word(const XObject* item, ObjectData field) { return static_cast<std::uint16_t>((*item)[field]); }

template <typename T>
bool Has(const std::vector<T>& values, const T& value) {
    return std::ranges::find(values, value) != values.end();
}

// A C# `foreach` over a List<T> throws when the list is changed under it.
void CheckUnchanged(const std::vector<XObject*>& list, std::size_t count) {
    if (list.size() != count)
        throw Base::InvalidOperationException("Collection was modified; enumeration operation may not execute.");
}

bool IsInsideLotTile(int x, int y) {
    return x > 0 && y > 0 && x < LotGeometry::LotDimension - 1 && y < LotGeometry::LotDimension - 1;
}

std::vector<XObject*> Portals(const std::vector<XObject*>& walkOrder) {
    std::vector<XObject*> portals;
    for (auto* item : walkOrder)
        if (IsPortal(item)) portals.push_back(item);
    return portals;
}

std::uint32_t WallBitFor(const XObject* member) {
    const int localMask = (*member)[ObjectData::WallPlacementFlags] & 5;
    const std::uint32_t wallBit = localMask == 1 ? 2u : localMask == 4 ? 8u : 0u;
    if (wallBit == 0) return 0;
    return SimulationWorld::RotatePlacementWallBit(wallBit, ((*member)[ObjectData::Direction] & 7) / 2);
}

int RelationshipValue(const Base::Dictionary<int, std::vector<int>>& relationships, int target, bool& present) {
    const auto* values = relationships.Find(target);
    present = values && !values->empty();
    return present ? (*values)[0] : 0;
}

}  // namespace

bool SimulationWorld::FindLocation(XObject* stackObject, const FindLocationParams& parameters,
                                   ObjectPosition& found, TreeStack* checkStack) {
    if (!stackObject) throw Base::ArgumentNullException("stackObject");
    constexpr int size = LotGeometry::LotDimension;
    const int height = parameters.Height >= 1 && parameters.Height <= MaxIndexedLevel ? parameters.Height : 1;
    ObjectPosition centerPosition{parameters.CenterX, parameters.CenterY, height};
    if (parameters.RandomizeCenter) {
        if (!parameters.HasTarget || ((centerPosition.X >> 4) == 1 && (centerPosition.Y >> 4) == 1)) {
            const int randY = static_cast<int>(NextRandom() % static_cast<std::uint32_t>(size));
            const int randX = static_cast<int>(NextRandom() % static_cast<std::uint32_t>(size));
            centerPosition = {randX * 16 + 8, randY * 16 + 8, height};
        } else {
            const int baseTileX = centerPosition.X >> 4;
            const int baseTileY = centerPosition.Y >> 4;
            int scatteredX = baseTileX;
            int scatteredY = baseTileY;
            for (int scatterTry = 0; scatterTry < 32; scatterTry++) {
                const int dy = static_cast<int>(NextRandom() % 10) - 5;
                const int dx = static_cast<int>(NextRandom() % 10) - 5;
                const int candX = baseTileX + dx;
                const int candY = baseTileY + dy;
                if (candX >= 1 && candX < size - 1 && candY >= 1 && candY < size - 1) {
                    scatteredX = candX;
                    scatteredY = candY;
                    break;
                }
            }
            centerPosition = {scatteredX * 16 + 8, scatteredY * 16 + 8, height};
        }
    }
    const auto transformedCenter = LotGeometry::TransformSearchCenter(centerPosition, LotTransformParameter);
    const int centerX = std::clamp(transformedCenter.X >> 4, 1, size - 2);
    const int centerY = std::clamp(transformedCenter.Y >> 4, 1, size - 2);
    std::int16_t centerRoom = 0;
    const bool hasCenterRoom = TryGetRoomAtTile(centerX, centerY, height, centerRoom);
    int offsetX = 0;
    int offsetY = 0;
    int consecutiveOffLot = 0;
    for (int attempt = 0; attempt < 0x1000; attempt++) {
        const int x = centerX + offsetX;
        const int y = centerY + offsetY;
        const bool insideLot = x >= 1 && y >= 1 && x < size - 1 && y < size - 1;
        consecutiveOffLot = insideLot ? 0 : consecutiveOffLot + 1;
        std::int16_t candidateRoom = 0;
        const bool hasCandidateRoom = insideLot && TryGetRoomAtTile(x, y, height, candidateRoom);
        const std::int16_t candidateRoomKey = hasCandidateRoom ? RoomAtTile(x, y, height) : std::int16_t{0};
        if (insideLot && !TileHasDiagonalWall(x, y, height) &&
            (parameters.ContinueFlag == 0 || !hasCenterRoom || !hasCandidateRoom || candidateRoomKey == centerRoom) &&
            (parameters.FlagB == 0 || TileValueAt(x, y, height) == 0) &&
            PassesFindLocationWaterChecks(x, y, height, parameters.FlagC)) {
            const ObjectPosition candidate{x * 16 + 8, y * 16 + 8, height};
            if (CanPlaceObject(stackObject, candidate, checkStack)) {
                found = candidate;
                return true;
            }
        }

        if (consecutiveOffLot >= size * 8) break;

        AdvanceFindLocationOffset(parameters.Direction, offsetX, offsetY);
    }
    found = {};
    return false;
}

bool SimulationWorld::FindGoodLocation(XObject* item, int centerX, int centerY, ObjectPosition& found) {
    if (!item) throw Base::ArgumentNullException("item");
    constexpr int size = LotGeometry::LotDimension;
    const auto transformedCenter = LotGeometry::TransformSearchCenter(
        ObjectPosition{centerX * 16 + 8, centerY * 16 + 8, 1}, LotTransformParameter);
    centerX = transformedCenter.X >> 4;
    centerY = transformedCenter.Y >> 4;
    int dx = 0;
    int dy = 0;
    int consecutiveOffLot = 0;
    for (int attempt = 0; attempt < 0x1000; attempt++) {
        const int x = centerX + dx;
        const int y = centerY + dy;
        const bool insideLot = x >= 1 && y >= 1 && x < size - 1 && y < size - 1;
        consecutiveOffLot = insideLot ? 0 : consecutiveOffLot + 1;
        if (insideLot) {
            const ObjectPosition candidate{x * 16 + 8, y * 16 + 8, 1};
            if (CanPlaceObject(item, candidate)) {
                found = candidate;
                return true;
            }
        }

        if (consecutiveOffLot >= size * 8) break;

        const int negativeDx = -dx;
        if (dy > negativeDx || dy > dx) {
            if (dy > dx) {
                if (dy < negativeDx)
                    dy++;
                else
                    dx++;
            } else if (dy <= negativeDx) {
                if (dy < negativeDx) dy++;
            } else {
                dy--;
            }
        } else {
            dx--;
        }
    }

    found = {};
    return false;
}

bool SimulationWorld::PassesFindLocationWaterChecks(int x, int y, int height, std::uint8_t flagC) {
    bool waterOk = true;
    std::uint8_t value = 0;
    if (const auto* map = LotRoomMaps.Find(height); map && (*map)->TryGetWaterGridByte(x, y, value) && value < 0x10)
        waterOk = false;
    if (!waterOk) return false;
    return flagC == 0 || FindLocationWaterOverride || !LotTileFlags || LotTileFlags->InsideLot(x, y);
}

bool SimulationWorld::IsPoolTile(ObjectPosition position) {
    if (position.Height != 1) return false;
    const auto* map = LotRoomMaps.Find(1);
    if (!map) return false;
    const int x = position.X >> 4;
    const int y = position.Y >> 4;
    std::uint8_t value = 0;
    return x > 0 && y > 0 && x < (*map)->Width - 1 && y < (*map)->Height - 1 &&
           (*map)->TryGetWaterGridByte(x, y, value) && value < 0x10;
}

void SimulationWorld::AdvanceFindLocationOffset(std::int16_t direction, int& offsetX, int& offsetY) {
    if (direction == -1) {
        if (-offsetX < offsetY) {
            if (offsetX >= offsetY) {
                offsetY--;
                return;
            }
        } else if (offsetX >= offsetY) {
            offsetX--;
            return;
        }

        if (offsetY < -offsetX) {
            if (offsetX < offsetY) offsetY++;
        } else {
            offsetX++;
        }
        return;
    }

    if (direction == 0 || direction == 4)
        offsetY = offsetY < 1 ? 1 - offsetY : -offsetY;
    else if (direction == 2 || direction == 6)
        offsetX = offsetX < 1 ? 1 - offsetX : -offsetX;
}

bool SimulationWorld::CanPlaceObject(XObject* item, ObjectPosition at, TreeStack* checkStack) {
    if (!item) throw Base::ArgumentNullException("item");
    LastPortalPlacementFailureCode = 0;
    LastPlacementFailureCode = 0;
    if (IsMultiTileClass(item)) {
        if (!PassesMultiTileMemberPlacementChecks(item, at, checkStack)) return false;
    } else if (!PassesCommonPlacementChecks(item, at, false, checkStack) || !PassesUpperFloorPlacementCheck(item, at)) {
        return false;
    }
    if (!PassesPortalWallStyleCheck(item, at)) {
        LastPortalPlacementFailureCode = 0x16;
        return false;
    }
    if (!PassesPortalPlacementAlignmentCheck(item, at)) {
        LastPortalPlacementFailureCode = 3;
        return false;
    }
    return true;
}

bool SimulationWorld::PassesMultiTileMemberPlacementChecks(XObject* item, ObjectPosition requested,
                                                           TreeStack* checkStack, bool hasRelativeObject,
                                                           std::int16_t relativeObjectClockManagerIndex) {
    const auto itemOffset = MultiTileOffset(item);
    const ObjectPosition rootTarget{requested.X - itemOffset.X, requested.Y - itemOffset.Y,
                                    LotGeometry::OffsetLevel(requested.Height, -itemOffset.Height)};
    auto* lead = item->MultiTileMasterId == 0 ? item : ObjectById(item->MultiTileMasterId);
    if (!lead) lead = item;
    std::unordered_set<std::int16_t> visited;
    std::optional<bool> raised;
    const bool straddlesWall = Objd(lead, Formats::ObjdField::WallStyle) != 0;
    for (auto* member = lead; member && visited.insert(member->Id).second;
         member = member->MultiTileNextId == 0 ? nullptr : ObjectById(member->MultiTileNextId)) {
        const auto offset = MultiTileOffset(member);
        const ObjectPosition memberTarget{rootTarget.X + offset.X, rootTarget.Y + offset.Y,
                                          LotGeometry::OffsetLevel(rootTarget.Height, offset.Height)};
        if (memberTarget.Height == 1 && LotFoundation && LotFoundation->Any()) {
            const bool memberRaised = LotFoundation->IsFoundation(memberTarget.X >> 4, memberTarget.Y >> 4);
            if (!straddlesWall && raised && *raised != memberRaised) {
                LastPlacementFailureCode = 0x1d;
                return false;
            }
            raised = memberRaised;
        }
        if (!PassesCommonPlacementChecks(member, memberTarget, hasRelativeObject, checkStack,
                                         relativeObjectClockManagerIndex) ||
            !PassesUpperFloorPlacementCheck(member, memberTarget))
            return false;
    }
    return true;
}

void SimulationWorld::ResetPlacementFailure() {
    LastPlacementFailureCode = 0;
    LastPlacementBlockingObjectId = 0;
}

bool SimulationWorld::PassesPortalPlacementAlignmentCheck(XObject* item, ObjectPosition requested) {
    return !IsPortal(item) || ((requested.X & 0x0f) == 8 && (requested.Y & 0x0f) == 8);
}

bool SimulationWorld::PassesPortalWallStyleCheck(XObject* item, ObjectPosition requested) {
    if (!IsPortal(item)) return true;
    auto* lead = item->MultiTileMasterId == 0 ? item : ObjectById(item->MultiTileMasterId);
    if (!lead) return true;
    const auto requestedOffset = MultiTileOffset(item);
    const auto leadOffset = MultiTileOffset(lead);
    const int leadTargetX = requested.X - requestedOffset.X + leadOffset.X;
    const int leadTargetY = requested.Y - requestedOffset.Y + leadOffset.Y;
    const int leadTargetLevel = LotGeometry::OffsetLevel(requested.Height, leadOffset.Height - requestedOffset.Height);
    for (auto* member : MultiTileMembers(lead)) {
        if (Objd(member, Formats::ObjdField::WallStyle) == 0) continue;
        const auto wallBit = WallBitFor(member);
        if (wallBit == 0) continue;

        const auto memberOffset = MultiTileOffset(member);
        const int tileX = (leadTargetX - leadOffset.X + memberOffset.X) >> 4;
        const int tileY = (leadTargetY - leadOffset.Y + memberOffset.Y) >> 4;
        const int level = LotGeometry::OffsetLevel(leadTargetLevel, memberOffset.Height - leadOffset.Height);
        if (!IsInsideLotTile(tileX, tileY)) continue;
        const auto* map = LotRoomMaps.Find(level);
        if (!map) return false;
        const auto walls = (*map)->ExpandedWallAt(tileX, tileY);
        if (!walls) return false;
        if (walls->WallCategory(wallBit) != 1) return false;
    }
    return true;
}

bool SimulationWorld::CanPlaceRouteCandidate(XObject* item, ObjectPosition at, XObject* referenceObject,
                                             int referenceSlotIndex, TreeStack* checkStack) {
    LastPlacementFailureCode = 0;
    if (!referenceObject) return CanPlaceObject(item, at, checkStack);
    return CanPlaceReferencedSlot(item, at, referenceObject, referenceSlotIndex);
}

bool SimulationWorld::CanUserPlaceReferencedSlot(XObject* item, ObjectPosition at, XObject* referenceObject,
                                                 int referenceSlotIndex) {
    if (!CanPlaceReferencedSlot(item, at, referenceObject, referenceSlotIndex)) return false;
    if (referenceSlotIndex >= 0 && (at.X & 0x0f) == 8 && (at.Y & 0x0f) == 8) {
        const int heightCode = referenceObject->FootprintSlots.at(referenceSlotIndex)->HeightCode;
        if (heightCode > 4 && heightCode < 8) {
            LastPlacementFailureCode = 0x0b;
            return false;
        }
    }
    return true;
}

bool SimulationWorld::CanPlaceRelativeObject(XObject* item, ObjectPosition at, XObject* referenceObject,
                                             int referenceSlotIndex) {
    if (!item) throw Base::ArgumentNullException("item");
    if (!referenceObject) throw Base::ArgumentNullException("referenceObject");
    return CanPlaceReferencedSlot(item, at, referenceObject, referenceSlotIndex);
}

bool SimulationWorld::CanPlaceReferencedSlot(XObject* item, [[maybe_unused]] ObjectPosition at, XObject* referenceObject,
                                             int referenceSlotIndex) {
    LastPlacementFailureCode = 0;
    if (((Word(item, ObjectData::Flags) | Word(referenceObject, ObjectData::Flags)) & 0x0004) != 0) {
        LastPlacementFailureCode = 0x0c;
        return false;
    }
    if (referenceSlotIndex >= 0) {
        if (referenceSlotIndex >= static_cast<int>(referenceObject->FootprintSlots.size())) {
            LastPlacementFailureCode = 0x0d;
            return false;
        }
        const auto& slot = referenceObject->FootprintSlots[referenceSlotIndex];
        const auto occupant = slot->OccupantObjectId;
        if (occupant != 0 && occupant != item->ClockManagerIndex) {
            LastPlacementFailureCode = 0x0b;
            return false;
        }
        if (!dynamic_cast<XPerson*>(item) && Objd(item, Formats::ObjdField::Type) != XPerson::PersonType) {
            const bool itemCenteredAndBlocking =
                slot->X == 0.0f && slot->Y == 0.0f && (Word(item, ObjectData::Flags) & 0x2000) == 0;
            for (const auto& otherSlot : referenceObject->FootprintSlots) {
                if (otherSlot->HeightCode != slot->HeightCode || otherSlot->OccupantObjectId == 0 ||
                    otherSlot->OccupantObjectId == item->ClockManagerIndex)
                    continue;
                if (otherSlot->X == 0.0f && otherSlot->Y == 0.0f) {
                    auto* otherObj = item->ObjectTableEntry(otherSlot->OccupantObjectId);
                    if (!otherObj) otherObj = ObjectTableEntry(otherSlot->OccupantObjectId);
                    if (!otherObj || (Word(otherObj, ObjectData::Flags) & 0x2000) == 0) {
                        LastPlacementFailureCode = 0x0b;
                        return false;
                    }
                }
                if (itemCenteredAndBlocking) {
                    LastPlacementFailureCode = 0x0b;
                    return false;
                }
            }
        }
        const int heightCode = slot->HeightCode;
        const auto allowedHeightFlags = Word(item, ObjectData::AllowedHeightFlags);
        if (heightCode == 0 || (allowedHeightFlags & (1 << ((heightCode - 1) & 0x1f))) == 0) {
            LastPlacementFailureCode = 0x18;
            return false;
        }
        if ((*item)[ObjectData::Weight] > (*referenceObject)[ObjectData::SupportStrength]) {
            LastPlacementFailureCode = 0x0e;
            return false;
        }
        if (HasRelativePlacementCycle(item, referenceObject)) {
            LastPlacementFailureCode = 0x0b;
            return false;
        }
    }
    const auto relativePosition = referenceObject->Position;
    if (!PassesCommonPlacementChecks(item, relativePosition, true, nullptr, referenceObject->ClockManagerIndex) ||
        !PassesUpperFloorPlacementCheck(item, relativePosition))
        return false;
    return true;
}

bool SimulationWorld::HasRelativePlacementCycle(XObject* item, XObject* referenceObject) {
    auto* current = referenceObject;
    std::unordered_set<std::int16_t> visited;
    while (visited.insert(current->ClockManagerIndex).second) {
        if (current == item) return true;
        auto* overlap = current;
        std::unordered_set<std::int16_t> overlapVisited{overlap->ClockManagerIndex};
        while ((*overlap)[ObjectData::SlotHierNumber] == 0 && (*overlap)[ObjectData::ParentId] > 0) {
            auto* next = overlap->ObjectTableEntry((*overlap)[ObjectData::ParentId]);
            if (!next) next = ObjectTableEntry((*overlap)[ObjectData::ParentId]);
            if (!next) break;
            if (next->Slots.empty() || next->Slots[0] != overlap->ClockManagerIndex) break;
            if (!overlapVisited.insert(next->ClockManagerIndex).second) return true;
            overlap = next;
        }
        const auto parentKey = (*overlap)[ObjectData::ParentId];
        if (parentKey <= 0) return false;
        auto* parent = overlap->ObjectTableEntry(parentKey);
        if (!parent) parent = ObjectTableEntry(parentKey);
        if (!parent) return false;
        current = parent;
    }
    return true;
}

bool SimulationWorld::IsBasementStairLanding(XObject* item, int tileX, int tileY) {
    return item->TypeRecord && item->TypeRecord->AutonomyAlternativeTypeFlag == 3 && LotTileFlags &&
           LotTileFlags->Dug(tileX, tileY);
}

bool SimulationWorld::PassesUpperFloorPlacementCheck(XObject* item, ObjectPosition at) {
    if (at.Height <= 1) return true;
    if (LotGeometry::IsBasement(at.Height) && !(LotTileFlags && LotTileFlags->Dug(at.X >> 4, at.Y >> 4))) {
        LastPlacementFailureCode = 0x12;
        return false;
    }
    const auto flags = Word(item, ObjectData::PlacementFlags);
    const auto* roomMap = LotRoomMaps.Find(at.Height);
    const std::uint16_t floorWord =
        roomMap ? (*roomMap)->FloorGridWordOrZeroAt(at.X >> 4, at.Y >> 4) : std::uint16_t{0};
    if ((flags & 0x0200) != 0 || floorWord != 0) return true;
    LastPlacementFailureCode = 0x12;
    return false;
}

std::int16_t SimulationWorld::InitializePortalRouteCosts(XObject* routeOwner) {
    auto current = (*routeOwner)[ObjectData::RouteId];
    if (current == 0) {
        std::unordered_set<std::int16_t> used;
        for (const auto& entry : ClockManager.Entries)
            if (auto* item = entry->Object; item && (*item)[ObjectData::RouteId] > 0)
                used.insert((*item)[ObjectData::RouteId]);
        for (auto* portal : Portals(WalkOrder))
            if ((*portal)[ObjectData::RouteId] > 0) used.insert((*portal)[ObjectData::RouteId]);

        for (std::int16_t candidate = 1; candidate <= 9999; candidate++) {
            if (used.contains(candidate)) continue;
            (*routeOwner)[ObjectData::RouteId] = candidate;
            current = candidate;
            break;
        }
    }

    if (current > 0)
        for (auto* portal : Portals(WalkOrder))
            portal->SetPortalRouteCost(current, XObject::UninitializedPortalRouteCost);
    return current;
}

int SimulationWorld::ActiveLotDimension() const {
    const int configured = (*this)[SimulationGlobal::LotSize];
    return configured > 3 && configured <= LotGeometry::LotDimension ? configured : LotGeometry::LotDimension;
}

bool SimulationWorld::PassesCommonPlacementChecks(XObject* item, ObjectPosition at, bool hasRelativeObject,
                                                  TreeStack* checkStack,
                                                  std::int16_t relativeObjectClockManagerIndex) {
    const int tileX = at.X >> 4;
    const int tileY = at.Y >> 4;
    const int size = ActiveLotDimension();
    if (tileX <= 0 || tileY <= 0 || tileX >= size - 1 || tileY >= size - 1) {
        LastPlacementFailureCode = 1;
        return false;
    }
    if (at.Height < 1 || at.Height > MaxIndexedLevel + 1) {
        LastPlacementFailureCode = 2;
        return false;
    }

    const auto placementFlags = Word(item, ObjectData::PlacementFlags);
    if (at.Height >= 2 && (placementFlags & 0x1000) != 0) {
        LastPlacementFailureCode = 0x1f;
        return false;
    }

    // RequireWater rejects dry tiles; AllowOnWater is needed on water.
    if (!hasRelativeObject) {
        const bool hasWaterAtTile = HasPlacementEligibilityAt(tileX, tileY, at.Height);
        if (!hasWaterAtTile) {
            if ((placementFlags & 0x2020) != 0) {
                LastPlacementFailureCode = 0x2f;
                return false;
            }
        } else if ((placementFlags & 0x2007) != 0 && (placementFlags & 0x0004) == 0) {
            const auto there = ObjectsAtTile(tileX, tileY, at.Height);
            if (std::ranges::none_of(there, [item](XObject* obj) {
                    return obj != item && (Word(obj, ObjectData::Flags) & 0x1000) != 0;
                })) {
                LastPlacementFailureCode = 0x1d;
                return false;
            }
        }
    }

    const bool isPersonType = Objd(item, Formats::ObjdField::Type) == XPerson::PersonType;
    if (!hasRelativeObject && !isPersonType && (at.Height == 1 || (placementFlags & 0x1000) == 0) &&
        !PassesWallPlacementCheck(item, tileX, tileY, at.Height))
        return false;

    if (at.Height == 1 && !isPersonType && LotFoundation && LotFoundation->IsSteps(tileX, tileY)) {
        LastPlacementFailureCode = 0x1d;
        return false;
    }

    // Level 1 pool tiles are identified by an Arry 9 grid value below 0x10.
    if (const auto* roomMap = at.Height == 1 ? LotRoomMaps.Find(1) : nullptr) {
        const auto groundClass = (*roomMap)->WaterGridByteAt(tileX, tileY);
        if ((placementFlags & 0x0800) == 0 && groundClass < 0x10) {
            LastPlacementFailureCode = 0x1d;
            return false;
        }
        if ((placementFlags & 0x1000) != 0 && groundClass >= 0x10) {
            LastPlacementFailureCode = 0x1e;
            return false;
        }
    }

    const bool isPersonObject = dynamic_cast<XPerson*>(item) != nullptr;
    if (!hasRelativeObject && !isPersonObject && !isPersonType && (placementFlags & 0x0103) != 0 &&
        (placementFlags & 0x0100) == 0 && LotTerrain) {
        const auto corners = LotTerrain->Corners(tileX, tileY);
        if (!(corners[0] == corners[1] && corners[0] == corners[2] && corners[0] == corners[3])) {
            LastPlacementFailureCode = 0x11;
            return false;
        }
    }

    // AllowOnFloor (0x01) covers floors and pool deck (Arry 9 == 0x10).
    if (!hasRelativeObject && !isPersonObject && !isPersonType && (placementFlags & 0x0003) != 0) {
        const auto* floorRoomMap = LotRoomMaps.Find(at.Height);
        std::uint16_t rawFloorWord = 0;
        if (floorRoomMap && (*floorRoomMap)->HasAuthoritativeOutsideRooms &&
            (*floorRoomMap)->TryGetFloorGridWord(tileX, tileY, rawFloorWord)) {
            const std::uint16_t floorWord = rawFloorWord >= 65534 ? std::uint16_t{0} : rawFloorWord;
            const std::uint8_t groundByte =
                at.Height == 1 ? (*floorRoomMap)->WaterGridByteAt(tileX, tileY) : std::uint8_t{0xff};
            const bool isPoolOrWater =
                (at.Height == 1 && groundByte < 0x10) || HasPlacementEligibilityAt(tileX, tileY, at.Height);
            if (!isPoolOrWater) {
                if ((placementFlags & 0x0001) == 0 && (floorWord != 0 || (at.Height == 1 && groundByte == 0x10))) {
                    LastPlacementFailureCode = 0x13;
                    return false;
                }
                if ((placementFlags & 0x0002) == 0 && at.Height == 1 && floorWord == 0 &&
                    !IsBasementStairLanding(item, tileX, tileY)) {
                    LastPlacementFailureCode = 0x14;
                    return false;
                }
            }
        }
    }

    if (!hasRelativeObject) {
        const auto roomPlacement = (*item)[ObjectData::RoomPlacement];
        bool managerBit = (BuildModeType6PlacementFlagsAt(tileX, tileY, at.Height) & 0x04) != 0;
        if (!managerBit) {
            const auto* rpMap = LotRoomMaps.Find(at.Height);
            managerBit = rpMap && (*rpMap)->HasAuthoritativeOutsideRooms &&
                         RoomIsOutside(RoomAtTile(tileX, tileY, at.Height));
        }
        if (roomPlacement == 1 && !managerBit) {
            LastPlacementFailureCode = 9;
            return false;
        }
        if (roomPlacement == 2 && managerBit) {
            LastPlacementFailureCode = 10;
            return false;
        }
    }

    const int key = TileValueAt(tileX, tileY, at.Height);
    if (!hasRelativeObject && (placementFlags & 1) == 0 && key != 0 && key != item->ClockManagerIndex &&
        key != relativeObjectClockManagerIndex) {
        auto* rootObj = key > std::numeric_limits<std::int16_t>::max()
                            ? nullptr
                            : ObjectTableEntry(static_cast<std::int16_t>(key));
        if (!rootObj || !PlacementNeighborCallbackFilters(item, rootObj)) {
            LastPlacementFailureCode = 0x0b;
            return false;
        }
    }
    if (!hasRelativeObject && !PassesFootprintCollisionCheck(item, at, checkStack)) return false;

    if (!hasRelativeObject && ((*item)[ObjectData::AllowedHeightFlags] & 1) == 0) {
        LastPlacementFailureCode = 0x18;
        return false;
    }
    return true;
}

bool SimulationWorld::PassesFootprintCollisionCheck(XObject* candidate, ObjectPosition at, TreeStack* checkStack) {
    XPerson* candidatePerson = nullptr;
    if (Objd(candidate, Formats::ObjdField::Type) == XPerson::PersonType) {
        candidatePerson = dynamic_cast<XPerson*>(candidate);
        if (!candidatePerson) throw Base::InvalidOperationException("Person placement requires an XPerson instance.");
    }
    if (candidatePerson && (((*candidatePerson)[PersonData::IsGhost] & 1) != 0 ||
                            ((*candidatePerson)[PersonData::IsLivingGhost] & 1) != 0)) {
        const bool hasSecondSlotObject = candidatePerson->Slots.size() > 1 &&
                                         candidatePerson->ObjectTableEntry(candidatePerson->Slots[1]) != nullptr;
        const bool hasParentObject = HasGhostPlacementParentContext(candidatePerson);
        if (!hasSecondSlotObject && !hasParentObject) return true;
    }

    const auto bounds = candidatePerson ? candidatePerson->FootprintBoundsAt(at)
                                        : PlacementFootprintBounds(candidate, at);
    if (at.Height <= MaxIndexedLevel) {
        std::optional<std::vector<std::int16_t>> candidateChain;
        if (!candidatePerson && !dynamic_cast<XPerson*>(candidate)) candidateChain = MultiTileChainIds(candidate);
        if (candidatePerson && PersonCollisionIndexScopes > 0 && bounds.MinX < bounds.MaxX &&
            bounds.MinY < bounds.MaxY) {
            if (CollidesWithIndexedObject(candidate, candidatePerson, at, bounds, checkStack)) return false;
        } else {
            const auto count = WalkOrder.size();
            for (std::size_t index = 0; index < count; index++) {
                CheckUnchanged(WalkOrder, count);
                if (CollidesWithObject(candidate, candidatePerson, candidateChain ? &*candidateChain : nullptr, at,
                                       bounds, WalkOrder[index], checkStack))
                    return false;
            }
            CheckUnchanged(WalkOrder, count);
        }
    }
    if ((Word(candidate, ObjectData::PlacementFlags) & 0x0400) == 0 && FootprintIntersectsWall(bounds, at.Height)) {
        LastPlacementFailureCode = 7;
        return false;
    }
    return true;
}

bool SimulationWorld::CollidesWithObject(XObject* candidate, XPerson* candidatePerson,
                                         const std::vector<std::int16_t>* candidateChain, ObjectPosition at,
                                         const FootprintBounds& bounds, XObject* other, TreeStack* checkStack) {
    if (candidate == other || other->Position.Height != at.Height) return false;
    if ((*other)[ObjectData::ParentId] > 0 && (*other)[ObjectData::SlotHierNumber] > 0) return false;
    if (candidateChain && Has(*candidateChain, other->Id)) return false;

    FootprintBounds otherBounds;
    if (candidatePerson) {
        const auto otherFlags = (*other)[ObjectData::Flags];
        const bool checksOverlap = (otherFlags & 4) == 0 ? (otherFlags & 0x10) == 0 : (otherFlags & 2) != 0;
        if (!checksOverlap) return false;
        if (auto* neighborPerson = dynamic_cast<XPerson*>(other)) {
            neighborPerson->RefreshFootprintBounds();
            otherBounds = neighborPerson->FootprintBounds;
        } else {
            otherBounds = PlacementFootprintBounds(other, other->Position);
        }
    } else if (Objd(other, Formats::ObjdField::Type) == XPerson::PersonType) {
        auto& person = dynamic_cast<XPerson&>(*other);
        const auto candidateFlags = (*candidate)[ObjectData::Flags];
        const bool checksPersonOverlap =
            (candidateFlags & 4) == 0 ? (candidateFlags & 0x10) == 0 : (candidateFlags & 2) != 0;
        if ((person[PersonData::IsGhost] & 1) != 0 || !checksPersonOverlap) return false;
        person.RefreshFootprintBounds();
        otherBounds = person.FootprintBounds;
    } else {
        const auto candidateFlags = (*candidate)[ObjectData::Flags];
        const auto otherFlags = (*other)[ObjectData::Flags];
        const bool sharesRootTile = (other->Position.X >> 4) == (at.X >> 4) &&
                                    (other->Position.Y >> 4) == (at.Y >> 4) &&
                                    ((candidateFlags | otherFlags) & 4) != 0;
        if (sharesRootTile && ((*candidate)[ObjectData::ExclusivePlacementFlags] &
                               (*other)[ObjectData::ExclusivePlacementFlags] & 1) != 0) {
            LastPlacementFailureCode = 0x0b;
            return true;
        }
        const auto buildModeType = [](const XObject* item) -> int {
            if (item->TypeRecord && item->TypeRecord->AutonomyAlternativeTypeFlag > 0)
                return item->TypeRecord->AutonomyAlternativeTypeFlag;
            return Objd(item, Formats::ObjdField::BuildModeType);
        };
        const int candidateBuildModeType = buildModeType(candidate);
        const int otherBuildModeType = buildModeType(other);
        if (sharesRootTile && (candidateFlags & 4) != 0 && (otherFlags & 4) != 0 &&
            (candidateBuildModeType == 2) == (otherBuildModeType == 2)) {
            const bool useLegacyObjectIdField =
                (*candidate)[ObjectData::WallPlacementFlags] == 0 && (*other)[ObjectData::WallPlacementFlags] == 0 &&
                ((*candidate)[ObjectData::ObjectId] != candidate->ClockManagerIndex ||
                 (*other)[ObjectData::ObjectId] != other->ClockManagerIndex);
            const int candidateManagerState = PlacementManagerState(candidate, useLegacyObjectIdField);
            const int otherManagerState = PlacementManagerState(other, useLegacyObjectIdField);
            if (candidateManagerState != 0 && candidateManagerState == otherManagerState) {
                LastPlacementFailureCode = 0x16;
                return true;
            }
        }
        if ((candidateFlags & 4) != 0 || (otherFlags & 4) != 0) return false;
        otherBounds = PlacementFootprintBounds(other, other->Position);
    }

    if (otherBounds.MinX < bounds.MaxX && bounds.MinX < otherBounds.MaxX && otherBounds.MinY < bounds.MaxY &&
        bounds.MinY < otherBounds.MaxY && !PlacementFunctionFiveAllowsOverlap(candidate, other, checkStack)) {
        LastPlacementFailureCode = 0x0b;
        LastPlacementBlockingObjectId = other->ClockManagerIndex;
        return true;
    }
    return false;
}

bool SimulationWorld::CollidesWithIndexedObject(XObject* candidate, XPerson* candidatePerson, ObjectPosition at,
                                                const FootprintBounds& bounds, TreeStack* checkStack) {
    const auto count = WalkOrder.size();
    if (!personCollisionIndex_) personCollisionIndex_ = std::make_unique<PersonCollisionIndex>();
    auto& index = *personCollisionIndex_;
    if (!index.IsCurrent(*this, at.Height)) index.Build(*this, at.Height);
    const auto query = index.Query(bounds);
    // A callback can run another query, which reuses the index's buffer.
    const std::vector<int> hits(query.begin(), query.end());
    const int stamp = PlacementMutationStamp;
    for (const int walkIndex : hits) {
        if (CollidesWithObject(candidate, candidatePerson, nullptr, at, bounds, index.Objects[walkIndex], checkStack))
            return true;
        if (PlacementMutationStamp == stamp) continue;
        for (auto rest = static_cast<std::size_t>(walkIndex) + 1; rest < count; rest++) {
            CheckUnchanged(WalkOrder, count);
            if (CollidesWithObject(candidate, candidatePerson, nullptr, at, bounds, WalkOrder[rest], checkStack))
                return true;
        }
        CheckUnchanged(WalkOrder, count);
        return false;
    }
    return false;
}

bool SimulationWorld::PlacementNeighborCallbackFilters(XObject* candidate, XObject* other) {
    if (dynamic_cast<XPerson*>(candidate)) return candidate == other;
    return Has(MultiTileChainIds(candidate), other->Id);
}

std::vector<std::int16_t> SimulationWorld::MultiTileChainIds(XObject* item) {
    if (item->MultiTileMasterId == 0 && item->MultiTileNextId == 0) return {item->Id};
    std::vector<std::int16_t> chain;
    std::int16_t nextId = item->MultiTileMasterId == 0 ? item->Id : item->MultiTileMasterId;
    while (nextId != 0 && !Has(chain, nextId)) {
        chain.push_back(nextId);
        auto* next = ObjectById(nextId);
        nextId = next ? next->MultiTileNextId : std::int16_t{0};
    }
    return chain;
}

int SimulationWorld::PlacementManagerState(XObject* item, bool useLegacyObjectIdField) {
    const auto flags = useLegacyObjectIdField ? (*item)[ObjectData::ObjectId] : (*item)[ObjectData::WallPlacementFlags];
    const int state = (flags & 5) == 1 ? 2 : (flags & 5) == 4 ? 8 : 0;
    if (state == 0) return 0;

    const int rotation = ((*item)[ObjectData::Direction] & 7) >> 1;
    return ((state << rotation) & 0xf) | (state >> (4 - rotation));
}

bool SimulationWorld::HasGhostPlacementParentContext(XPerson* person) {
    XObject* current = person;
    std::unordered_set<std::int16_t> visited;
    while ((*current)[ObjectData::SlotHierNumber] == 0 && visited.insert(current->ClockManagerIndex).second) {
        auto* parent = person->ObjectTableEntry((*current)[ObjectData::ParentId]);
        if (!parent) break;
        current = parent;
    }

    return person->ObjectTableEntry((*current)[ObjectData::ParentId]) != nullptr;
}

bool SimulationWorld::PlacementFunctionFiveAllowsOverlap(XObject* candidate, XObject* other, TreeStack* checkStack) {
    if (!checkStack) return false;

    NotePlacementMutation();
    struct Restore {
        SimulationWorld& World;
        bool Previous;
        ~Restore() { World.SelfRemovalEndsRun = Previous; }
    } restore{*this, SelfRemovalEndsRun};
    SelfRemovalEndsRun = false;
    const auto failed = [&](const Base::Exception& error) {
        ThreadError entry;
        entry.ObjectId = candidate->Id;
        entry.Message = std::string("Allow-intersection check error: ") + error.what() + " (" +
                        CurrentExecutionLocation().value_or("unknown") + ")";
        ThreadErrors.push_back(std::move(entry));
        return false;
    };
    try {
        const auto candidateTree = FunctionTreeId(candidate, 5);
        if (candidateTree != 0 && candidate->TypeRecord && candidate->TypeRecord->BehaviorScope &&
            checkStack->RunToReturn(candidate->TypeRecord->BehaviorScope, {}, true, candidateTree,
                                    other->StackObjectKey()))
            return true;
        const auto otherTree = FunctionTreeId(other, 5);
        return otherTree != 0 && other->TypeRecord && other->TypeRecord->BehaviorScope &&
               TreeRunner::RunWithParameters(*this, other, other->TypeRecord->BehaviorScope, otherTree,
                                             candidate->StackObjectKey(), other->Temporaries);
    } catch (const SimulationException& error) {
        return failed(error);
    } catch (const TreeRunException& error) {
        return failed(error);
    }
}

FootprintBounds SimulationWorld::PlacementFootprintBounds(XObject* item, ObjectPosition at) {
    int span = Objd(item, Formats::ObjdField::TileWidth);
    if (span == 0) span = 16;
    const int half = span / 2;
    const int mask = item->TypeRecord ? item->TypeRecord->FootprintMask : 0;
    int extents[4];
    for (int index = 0; index < 4; index++) extents[index] = (mask >> (index * 4)) & 0xf;
    const int direction = (*item)[ObjectData::Direction] & 7;
    const int rotation = (8 - direction) / 2;
    FootprintBounds bounds;
    // The C# record's positional order is (MaxX, MaxY, MinX, MinY).
    bounds.MaxX = at.X + half - extents[(rotation + 1) % 4];
    bounds.MaxY = at.Y + half - extents[(rotation + 2) % 4];
    bounds.MinX = at.X - half + extents[(rotation + 3) % 4];
    bounds.MinY = at.Y - half + extents[rotation % 4];
    return bounds;
}

bool SimulationWorld::FootprintIntersectsWall(const FootprintBounds& bounds, int level) {
    const auto* roomMap = LotRoomMaps.Find(level);
    if (!roomMap) return false;
    const auto strictlyBetween = [](int value, int first, int second) {
        return (first < value && value < second) || (second < value && value < first);
    };
    for (int tileY = std::max(0, bounds.MinY >> 4); tileY <= (bounds.MaxY - 1) >> 4; tileY++)
        for (int tileX = std::max(0, bounds.MinX >> 4); tileX <= (bounds.MaxX - 1) >> 4; tileX++) {
            const auto walls = (*roomMap)->ExpandedWallAt(tileX, tileY);
            if (!walls) continue;
            const auto mask = walls->UInt32At(0);
            for (const std::uint32_t segment : {1u, 2u, 0x10u, 0x20u}) {
                if ((mask & segment) == 0) continue;
                const int category = walls->WallCategory(segment);
                if (category == 3 || category == 5 || category == 6 || category == 15 || category == 23) continue;
                bool crosses;
                if (segment == 1)
                    crosses = strictlyBetween(tileX * 16, bounds.MinX, bounds.MaxX);
                else if (segment == 2)
                    crosses = strictlyBetween(tileY * 16, bounds.MinY, bounds.MaxY);
                else if (segment == 0x10)
                    crosses = strictlyBetween((tileX + tileY + 1) * 16, bounds.MinX + bounds.MinY,
                                              bounds.MaxX + bounds.MaxY);
                else
                    crosses = strictlyBetween((tileY - tileX) * 16, bounds.MinY - bounds.MaxX,
                                              bounds.MaxY - bounds.MinX);
                if (crosses) return true;
            }
        }
    if (level == 1 && LotFoundation && LotFoundation->Any()) {
        for (int tileY = std::max(0, bounds.MinY >> 4); tileY <= (bounds.MaxY - 1) >> 4; tileY++)
            for (int tileX = std::max(0, bounds.MinX >> 4); tileX <= (bounds.MaxX - 1) >> 4; tileX++) {
                if (LotFoundation->EdgeBlocked(tileX - 1, tileY, tileX, tileY) &&
                    strictlyBetween(tileX * 16, bounds.MinX, bounds.MaxX))
                    return true;
                if (LotFoundation->EdgeBlocked(tileX, tileY - 1, tileX, tileY) &&
                    strictlyBetween(tileY * 16, bounds.MinY, bounds.MaxY))
                    return true;
            }
    }
    return false;
}

bool SimulationWorld::PassesWallPlacementCheck(XObject* item, int tileX, int tileY, int level) {
    const auto* roomMap = LotRoomMaps.Find(level);
    if (!roomMap) return true;
    const auto walls = (*roomMap)->ExpandedWallAt(tileX, tileY);
    if (!walls) return true;
    const auto wallSegments = walls->UInt32At(0);
    const auto flags = Word(item, ObjectData::WallPlacementFlags);
    const int direction = (*item)[ObjectData::Direction] & 7;
    const int rotation = direction >> 1;

    static constexpr std::uint32_t localMasks[] = {2, 1, 4, 8};
    static constexpr std::uint16_t requiredFlags[] = {0x0001, 0x0008, 0x0002, 0x0004};
    static constexpr std::uint16_t clearFlags[] = {0x0100, 0x0800, 0x0200, 0x0400};
    for (std::size_t index = 0; index < std::size(localMasks); index++) {
        const auto wallBit = RotatePlacementWallBit(localMasks[index], rotation);
        if ((flags & clearFlags[index]) != 0 && (wallSegments & wallBit) != 0) return false;
        if ((flags & requiredFlags[index]) == 0) continue;
        if ((wallSegments & wallBit) == 0) return false;
        const int category = walls->WallCategory(wallBit);
        if (category == 2 || category == 12 || category == 13 || category == 14) return false;
    }

    const bool hasDiagonal = (wallSegments & 0x30) != 0;
    if ((flags & 0x40) != 0 && !hasDiagonal) return false;
    if ((flags & 0x80) == 0 && hasDiagonal) return false;
    return true;
}

std::uint32_t SimulationWorld::RotatePlacementWallBit(std::uint32_t bit, int turns) {
    for (int turn = 0; turn < turns; turn++) bit = bit == 8 ? 1u : bit << 1;
    return bit;
}

void SimulationWorld::PlaceObject(XObject* item, ObjectPosition at, TreeStack* checkStack,
                                  XObject* placementContainer, std::int16_t placementSlotNumber,
                                  MultiTilePlacementCursorGroup* cursorGroup) {
    PlaceObjectCore(item, at, checkStack, placementContainer, placementSlotNumber, false, cursorGroup);
}

std::shared_ptr<MultiTilePlacementCursorGroup> SimulationWorld::CreatePlacementCursorGroup(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    return MultiTilePlacementCursorGroup::Create(item, MultiTileMembers(item));
}

EditorPlacementResult SimulationWorld::PreviewEditorMove(XObject* item, ObjectPosition at,
                                                         std::uint8_t directionFlag, TreeStack* checkStack) {
    if (!item) throw Base::ArgumentNullException("item");
    const auto members = MultiTileMembers(item);
    Base::Dictionary<XObject*, EditorFacing> original;
    for (auto* member : members)
        original.Add(member, EditorFacing{(*member)[ObjectData::Direction], member->SavedMultiTileState});
    struct Restore {
        SimulationWorld& World;
        const Base::Dictionary<XObject*, EditorFacing>& Original;
        ~Restore() { World.RestoreEditorFacing(Original); }
    } restore{*this, original};
    ApplyEditorFacing(item, members, directionFlag);
    auto tiles = EditorTiles(item, at, members);
    XObject* referenceObject = nullptr;
    int referenceSlot = -1;
    const bool valid = CanPlaceObjectFromEditor(item, at, referenceObject, referenceSlot, checkStack);
    return {valid, valid ? "Success" : "Blocked", std::move(tiles), referenceObject, referenceSlot};
}

bool SimulationWorld::MoveObjectFromEditor(XObject* item, ObjectPosition at, std::uint8_t directionFlag,
                                           TreeStack& checkStack) {
    if (!item) throw Base::ArgumentNullException("item");
    if (!CanPickUpObject(item)) return false;
    const auto members = MultiTileMembers(item);
    Base::Dictionary<XObject*, EditorFacing> original;
    for (auto* member : members)
        original.Add(member, EditorFacing{(*member)[ObjectData::Direction], member->SavedMultiTileState});
    bool placed = false;
    struct Restore {
        SimulationWorld& World;
        const Base::Dictionary<XObject*, EditorFacing>& Original;
        const bool& Placed;
        ~Restore() {
            if (!Placed) World.RestoreEditorFacing(Original);
        }
    } restore{*this, original, placed};

    ApplyEditorFacing(item, members, directionFlag);
    XObject* referenceObject = nullptr;
    int referenceSlot = -1;
    if (!CanPlaceObjectFromEditor(item, at, referenceObject, referenceSlot, &checkStack)) return false;
    const auto cursorGroup = MultiTilePlacementCursorGroup::Create(item, members);
    const auto slotNumber = static_cast<std::int16_t>(
        referenceObject && referenceSlot >= 0 ? referenceSlot + 1 : 0);
    std::vector<XObject*> detachedContainers;
    for (auto* member : members) {
        auto* oldContainer = ResolveParentContainer(member);
        if (!oldContainer) {
            std::int16_t key = 0;
            if ((*member)[ObjectData::ContainerId] > 0)
                key = (*member)[ObjectData::ContainerId];
            else if ((*member)[ObjectData::ParentId] > 0 && (*member)[ObjectData::SlotHierNumber] != 0)
                key = (*member)[ObjectData::ParentId];
            if (key > 0) {
                oldContainer = member->ObjectTableEntry(key);
                if (!oldContainer) oldContainer = ObjectTableEntry(key);
                if (!oldContainer) oldContainer = ObjectById(key);
            }
        }
        RunFunctionToCompletion(member, 10);
        if (oldContainer && oldContainer != member) {
            UnplaceObjectFromGridOrSlot(member);
            (*member)[ObjectData::ContainerId] = 0;
            (*member)[ObjectData::SlotNumber] = -1;
            (*member)[ObjectData::ParentId] = 0;
            (*member)[ObjectData::SlotHierNumber] = -1;
            if (!Has(detachedContainers, oldContainer)) detachedContainers.push_back(oldContainer);
        }
    }
    for (auto* oldContainer : detachedContainers) RunFunctionToCompletion(oldContainer, 9);
    if (IsPortal(item)) {
        RestoreEditorFacing(original);
        for (auto* member : members) RefreshPortalWallStyleOverlay(member, true);
        ApplyEditorFacing(item, members, directionFlag);
    }
    PlaceObject(item, at, &checkStack, referenceObject, slotNumber, cursorGroup.get());
    RunEditorUserPlacementCallbacks(members);
    WakeSimulateOnPauseObjects();
    placed = true;
    return true;
}

bool SimulationWorld::CanPlaceObjectFromEditor(XObject* item, ObjectPosition at, XObject*& referenceObject,
                                               int& referenceSlot, TreeStack* checkStack) {
    if (!item) throw Base::ArgumentNullException("item");
    referenceObject = nullptr;
    referenceSlot = -1;
    std::shared_ptr<TreeStack> transient;
    if (!checkStack) {
        transient = TreeRunner::CreateTransientStack(*this, item);
        checkStack = transient.get();
    }
    if (CanPlaceObject(item, at, checkStack)) return true;
    if (LastPlacementFailureCode != 0x0b || Objd(item, Formats::ObjdField::MasterId) != 0) return false;

    const int tileX = at.X >> 4;
    const int tileY = at.Y >> 4;
    for (auto* candidate : ObjectsAtTile(tileX, tileY, at.Height)) {
        if (candidate == item) continue;
        for (int slotIndex = 0; slotIndex < static_cast<int>(candidate->FootprintSlots.size()); slotIndex++) {
            const int heightCode = candidate->FootprintSlots[slotIndex]->HeightCode;
            const auto allowedHeightFlags = Word(item, ObjectData::AllowedHeightFlags);
            if (heightCode == 0 || (allowedHeightFlags & (1 << ((heightCode - 1) & 0x1f))) == 0) continue;

            if (!CanUserPlaceReferencedSlot(item, at, candidate, slotIndex)) continue;

            referenceObject = candidate;
            referenceSlot = slotIndex;
            return true;
        }
    }
    const auto allowedMask = Word(item, ObjectData::AllowedHeightFlags);
    LastPlacementFailureCode = allowedMask != 0 && (allowedMask & 0xfff7) == 0 ? 0x24 : 0x0b;
    return false;
}

void SimulationWorld::ApplyEditorFacing(XObject* item, const std::vector<XObject*>& members,
                                        std::uint8_t directionFlag) {
    int targetDirection;
    switch (directionFlag) {
        case 1: targetDirection = 0; break;
        case 4: targetDirection = 2; break;
        case 16: targetDirection = 4; break;
        case 64: targetDirection = 6; break;
        default:
            throw Base::ArgumentOutOfRangeException("Direction must be 1, 4, 16 or 64. (Parameter 'directionFlag')");
    }
    const int delta = (targetDirection - (*item)[ObjectData::Direction] + 8) & 7;
    for (auto* member : members) {
        (*member)[ObjectData::Direction] = static_cast<std::int16_t>(((*member)[ObjectData::Direction] + delta) & 7);
        RotateContainedSlotChildren(member, delta);
    }
    if (delta != 0 && IsMultiTileClass(item)) RefreshMultiTileOffsetsAfterRotation(item);
}

void SimulationWorld::FaceCreatedObject(XObject* root, const std::vector<XObject*>& members, std::int16_t direction) {
    const int delta = (direction - (*root)[ObjectData::Direction] + 8) & 7;
    if (delta == 0) return;
    for (auto* member : members) {
        (*member)[ObjectData::Direction] = static_cast<std::int16_t>(((*member)[ObjectData::Direction] + delta) & 7);
        RotateContainedSlotChildren(member, delta);
    }
    if (IsMultiTileClass(root)) RefreshMultiTileOffsetsAfterRotation(root);
}

void SimulationWorld::RotateObjectForPlacement(XObject* item, int quarterSteps) {
    const auto notches = (*item)[ObjectData::RotationNotches];
    const int delta = ((quarterSteps * notches) % 8 + 8) & 7;
    if (delta == 0) return;
    for (auto* member : MultiTileMembers(item)) {
        (*member)[ObjectData::Direction] = static_cast<std::int16_t>(((*member)[ObjectData::Direction] + delta) & 7);
        RotateContainedSlotChildren(member, delta);
    }
    auto* lead = item->MultiTileMasterId == 0 ? item : ObjectById(item->MultiTileMasterId);
    if (!lead) lead = item;
    if (IsMultiTileClass(lead)) RefreshMultiTileOffsetsAfterRotation(lead);
}

void SimulationWorld::RestoreEditorFacing(const Base::Dictionary<XObject*, EditorFacing>& original) {
    for (const auto& [member, saved] : original) {
        const int delta = (saved.Direction - (*member)[ObjectData::Direction] + 8) & 7;
        (*member)[ObjectData::Direction] = saved.Direction;
        member->SavedMultiTileState = saved.State;
        if (delta != 0) RotateContainedSlotChildren(member, delta);
    }
}

void SimulationWorld::RotateContainedSlotChildren(XObject* member, int delta) {
    if (delta == 0) return;
    constexpr auto masterId = static_cast<std::size_t>(Formats::ObjdField::MasterId);
    for (auto* child : EnumerateContainedSlotChildren(member)) {
        if (child->Definition.size() <= masterId || child->Definition[masterId] == 0) {
            const auto notches = (*child)[ObjectData::RotationNotches];
            if (notches == 0 || notches == 2)
                (*child)[ObjectData::Direction] =
                    static_cast<std::int16_t>(((*child)[ObjectData::Direction] + delta) & 7);
        }
        RotateContainedSlotChildren(child, delta);
    }
}

std::vector<XObject*> SimulationWorld::EnumerateContainedSlotChildren(XObject* member) {
    std::vector<XObject*> children;
    const auto add = [&](std::int16_t slotKey) {
        if (slotKey <= 0) return;
        auto* child = member->ObjectTableEntry(slotKey);
        if (!child) child = ObjectTableEntry(slotKey);
        if (!child) child = ObjectById(slotKey);
        if (child && child != member && !Has(children, child)) children.push_back(child);
    };
    for (std::size_t slotIndex = 1; slotIndex < member->Slots.size(); slotIndex++) add(member->Slots[slotIndex]);
    for (const auto& slot : member->FootprintSlots) add(slot->OccupantObjectId);
    return children;
}

XObject* SimulationWorld::ResolveParentContainer(XObject* item) {
    auto* current = item;
    std::unordered_set<XObject*> visited{current};
    while ((*current)[ObjectData::SlotHierNumber] == 0 && (*current)[ObjectData::ParentId] > 0) {
        auto* next = current->ObjectTableEntry((*current)[ObjectData::ParentId]);
        if (!next) next = ObjectTableEntry((*current)[ObjectData::ParentId]);
        if (!next || !visited.insert(next).second) break;
        current = next;
    }
    const auto containerKey = (*current)[ObjectData::SlotHierNumber] > 0 && (*current)[ObjectData::ParentId] > 0
                                  ? (*current)[ObjectData::ParentId]
                                  : (*item)[ObjectData::ContainerId];
    if (containerKey <= 0) return nullptr;
    auto* container = current->ObjectTableEntry(containerKey);
    if (!container) container = ObjectTableEntry(containerKey);
    if (!container) container = ObjectById(containerKey);
    return container && container != item ? container : nullptr;
}

std::vector<EditorPlacementTile> SimulationWorld::EditorTiles(XObject* item, ObjectPosition requested,
                                                             const std::vector<XObject*>& members) {
    auto* lead = item->MultiTileMasterId == 0 ? item : ObjectById(item->MultiTileMasterId);
    if (!lead) lead = item;
    const auto requestedOffset = MultiTileOffset(item);
    const auto leadOffset = MultiTileOffset(lead);
    const auto delegated =
        item == lead ? requested
                     : ObjectPosition{requested.X - requestedOffset.X, requested.Y - requestedOffset.Y,
                                      LotGeometry::OffsetLevel(requested.Height, -requestedOffset.Height)};
    const ObjectPosition root{delegated.X - leadOffset.X, delegated.Y - leadOffset.Y,
                              LotGeometry::OffsetLevel(delegated.Height, -leadOffset.Height)};
    std::vector<EditorPlacementTile> tiles;
    for (auto* member : members) {
        const auto offset = MultiTileOffset(member);
        tiles.push_back({(root.X + offset.X) >> 4, (root.Y + offset.Y) >> 4,
                         LotGeometry::OffsetLevel(root.Height, offset.Height)});
    }
    return tiles;
}

void SimulationWorld::PlaceObjectCore(XObject* item, ObjectPosition at, TreeStack* checkStack,
                                      XObject* placementContainer, std::int16_t placementSlotNumber,
                                      bool directClassCallback, MultiTilePlacementCursorGroup* cursorGroup) {
    if (!item) throw Base::ArgumentNullException("item");
    const bool multiTileCallback = item->RuntimeClass == Formats::ObjectClass::MultiTileObject;
    const bool groupCallback = IsMultiTileClass(item);
    if (!multiTileCallback && placementContainer && placementSlotNumber > 0 &&
        placementSlotNumber <= static_cast<int>(placementContainer->FootprintSlots.size())) {
        while (static_cast<int>(placementContainer->Slots.size()) <= placementSlotNumber)
            placementContainer->Slots.push_back(0);
    }
    if (!multiTileCallback && placementContainer &&
        (placementSlotNumber < 0 || placementSlotNumber >= static_cast<int>(placementContainer->Slots.size())))
        throw Base::InvalidOperationException("The accepted placement request names no allocated parent slot.");
    const std::vector<XObject*> members = groupCallback ? MultiTileMembers(item) : std::vector<XObject*>{item};
    Base::Dictionary<XObject*, ObjectPosition> originalPositions;
    for (auto* member : members) originalPositions.Add(member, member->Position);
    const auto placementPosition =
        !multiTileCallback && placementContainer ? placementContainer->Position : at;
    const std::int16_t containerTree =
        multiTileCallback || !placementContainer ? std::int16_t{0} : FunctionTreeId(placementContainer, 9);
    const auto scopeOf = [](const XObject* object) -> TreeStack::Table {
        return object && object->TypeRecord ? object->TypeRecord->BehaviorScope : nullptr;
    };
    const auto containerScope = scopeOf(placementContainer);
    for (auto* member : members) {
        const auto tree = FunctionTreeId(member, 9);
        const auto scope = scopeOf(member);
        const bool runsMemberFunctionNine = tree != 0 && Objd(member, Formats::ObjdField::MasterId) == 0;
        const bool runsTrailingFunctionNine = groupCallback && tree != 0;
        const bool runsFunctionSix = FunctionTreeId(member, 6) != 0;
        if (((runsMemberFunctionNine || runsTrailingFunctionNine || runsFunctionSix) && !scope) ||
            (placementContainer && containerTree != 0 && !containerScope) ||
            ((runsMemberFunctionNine || runsTrailingFunctionNine || runsFunctionSix ||
              (placementContainer && containerTree != 0)) &&
             !checkStack))
            throw Base::NotSupportedException("Placing this object requires its placement BHAV and active stack.");
    }

    std::vector<XObject*> priorContainers;
    XObject* memberContainer = multiTileCallback ? nullptr : placementContainer;
    const std::int16_t memberSlot = multiTileCallback ? std::int16_t{0} : placementSlotNumber;
    const auto recordPriorContainer = [&priorContainers](XObject* oldContainer) {
        if (!Has(priorContainers, oldContainer)) priorContainers.push_back(oldContainer);
    };
    const auto externalStack = [checkStack] { return checkStack && !TreeRunner::IsRunnerStack(*checkStack); };

    const auto applyMemberCallbacks = [&](XObject* member) {
        RefreshPlacementWallAdjacency(member, checkStack);
        const auto tree = FunctionTreeId(member, 9);
        if (tree != 0 && Objd(member, Formats::ObjdField::MasterId) == 0) {
            if (IsPortal(item) && placementContainer)
                TreeRunner::RunWithParameters(*this, placementContainer, scopeOf(member), tree, 0, {});
            else if (externalStack())
                checkStack->RunToReturn(scopeOf(member), {}, false, tree, 0);
            else
                TreeRunner::RunWithParameters(*this, member, scopeOf(member), tree, 0, {});
        }
        if (!multiTileCallback && placementContainer && containerTree != 0)
            TreeRunner::RunWithParameters(*this, placementContainer, containerScope, containerTree, 0, {});
        if (const auto* original = originalPositions.Find(member);
            original && (original->X != member->Position.X || original->Y != member->Position.Y))
            member->PositionRefreshPending = true;
    };

    const auto placedMembers = PlaceObjectOrMultiTileGroup(
        item, placementPosition, groupCallback ? std::function<void(XObject*)>(applyMemberCallbacks) : nullptr,
        placementSlotNumber, checkStack, directClassCallback, cursorGroup, memberContainer, memberSlot,
        recordPriorContainer);
    if (groupCallback) {
        for (auto* member : placedMembers) {
            const auto tree = FunctionTreeId(member, 9);
            if (tree == 0) continue;
            if (externalStack())
                checkStack->RunToReturn(scopeOf(member), {}, false, tree, 0);
            else
                TreeRunner::RunWithParameters(*this, member, scopeOf(member), tree, 0, {});
        }
    } else {
        applyMemberCallbacks(item);
    }
    for (auto* oldContainer : priorContainers) RunFunctionToCompletion(oldContainer, 9);
    if (IsPortal(item)) {
        for (auto* member : placedMembers) RefreshPortalWallStyleOverlay(member);
        for (auto* portal : Portals(WalkOrder)) portal->ResetAllocatedPortalRouteCosts();
    }
}

void SimulationWorld::RefreshSavedPortalWallStyles() {
    for (auto* portal : Portals(WalkOrder)) RefreshPortalWallStyleOverlay(portal);
}

void SimulationWorld::RefreshPortalWallStyleOverlay(XObject* member, bool resetToDefault) {
    const auto sourceWallStyle = Objd(member, Formats::ObjdField::WallStyle);
    if (sourceWallStyle == 0) return;
    const std::uint16_t wallStyle =
        resetToDefault ? std::uint16_t{1} : static_cast<std::uint16_t>(sourceWallStyle);
    const auto wallBit = WallBitFor(member);
    if (wallBit == 0) return;
    const int tileX = member->Position.X >> 4;
    const int tileY = member->Position.Y >> 4;
    if (tileX <= 0 || tileY <= 0) return;
    const auto* found = LotRoomMaps.Find(member->Position.Height);
    if (!found) return;
    const auto roomMap = *found;
    if (tileX >= roomMap->Width - 1 || tileY >= roomMap->Height - 1) return;
    const auto walls = roomMap->ExpandedWallAt(tileX, tileY);
    if (!walls) return;
    const auto refreshedWall = walls->WithWallStyleOverlay(wallStyle, wallBit);
    roomMap->ApplyWallStyleOverlay(tileX, tileY, wallStyle, wallBit, refreshedWall);
    if (resetToDefault)
        MarkPortalWallRefreshRequested(member->Position.Height, tileX, tileY);
    else
        MarkPortalGeometryRefreshRequested(member->Position.Height);
}

void SimulationWorld::RefreshPlacementWallAdjacency(XObject* item, TreeStack* checkStack) {
    const auto tree = FunctionTreeId(item, 6);
    if (tree == 0) return;
    int flags = Word(item, ObjectData::WallAdjacencyFlags) & 0xffc0;
    const auto position = item->Position;
    const auto* current = LotRoomMaps.Find(position.Height);
    if (current && (position.X >> 4) > 0 && (position.Y >> 4) > 0 && (position.X >> 4) < (*current)->Width - 1 &&
        (position.Y >> 4) < (*current)->Height - 1) {
        const int tileX = position.X >> 4;
        const int tileY = position.Y >> 4;
        const int direction = (*item)[ObjectData::Direction] & 7;
        const int rotation = (-direction / 2) & 3;
        const auto walls = (*current)->ExpandedWallAt(tileX, tileY);
        if (walls) {
            const auto apply = [&flags](const World::RoomExpandedWallRecord& record,
                                        std::initializer_list<std::pair<std::uint32_t, int>> bits) {
                for (const auto& [localBit, resultFlag] : bits) {
                    if ((record.UInt32At(0) & localBit) == 0) continue;
                    const int category = record.WallCategory(localBit);
                    if (category != 2 && category != 12 && category != 13 && category != 14) flags |= resultFlag;
                }
            };
            apply(walls->WithRotatedSides(rotation), {{1, 1}, {2, 4}, {4, 2}, {8, 8}});

            const auto* above = position.Height < 1 ? LotRoomMaps.Find(position.Height + 1) : nullptr;
            if (above) {
                if (const auto upperWalls = (*above)->ExpandedWallAt(tileX, tileY))
                    apply(upperWalls->WithRotatedSides(rotation), {{1, 0x10}, {4, 0x20}});
            }
        }
    }

    if (flags == Word(item, ObjectData::WallAdjacencyFlags)) return;
    if (!checkStack)
        throw Base::NotSupportedException("Placement wall-adjacency refresh requires the active tree stack.");
    (*item)[ObjectData::WallAdjacencyFlags] = static_cast<std::int16_t>(flags);
    checkStack->RunToReturn(item->TypeRecord ? item->TypeRecord->BehaviorScope : nullptr, {}, false, tree, 0);
}

void SimulationWorld::PlaceCreatedObject(XObject* created, ObjectPosition at) {
    if (!created) throw Base::ArgumentNullException("created");
    PlaceObjectOrMultiTileGroup(created, at);
}

void SimulationWorld::PlaceCreatedObjectFromEditor(XObject* created, ObjectPosition at, XObject* referenceObject,
                                                   int referenceSlot) {
    if (!created) throw Base::ArgumentNullException("created");
    const auto members = MultiTileMembers(created);
    const auto checkStack = TreeRunner::CreateTransientStack(*this, created);
    const auto cursorGroup = MultiTilePlacementCursorGroup::Create(created, members);
    const auto slotNumber = static_cast<std::int16_t>(
        referenceObject && referenceSlot >= 0 ? referenceSlot + 1 : 0);
    PlaceObject(created, at, checkStack.get(), referenceObject, slotNumber, cursorGroup.get());
    RunEditorUserPlacementCallbacks(members);
    WakeSimulateOnPauseObjects();
}

void SimulationWorld::RunEditorUserPlacementCallbacks(const std::vector<XObject*>& members) {
    struct Restore {
        SimulationWorld& World;
        ExecutionLocationState CallerLocation;
        ~Restore() { World.RestoreExecutionLocation(CallerLocation); }
    } restore{*this, CaptureExecutionLocation()};

    const auto runUserPlacementCallbackOnObject = [this](XObject* target) {
        const auto tree = FunctionTreeId(target, 11);
        if (tree == 0 || !target->TypeRecord || !target->TypeRecord->BehaviorScope) return;
        TreeRunner::RunWithParameters(*this, target, target->TypeRecord->BehaviorScope, tree, 0, {});
    };
    for (auto* member : members) {
        runUserPlacementCallbackOnObject(member);
        for (auto* child : EnumerateContainedSlotChildren(member)) runUserPlacementCallbackOnObject(child);
    }
}

void SimulationWorld::WakeSimulateOnPauseObjects() {
    constexpr std::int16_t sleepOpcode = 0;
    constexpr std::int16_t idleForInputOpcode = 0x11;
    const auto count = WalkOrder.size();
    for (std::size_t index = 0; index < count; index++) {
        CheckUnchanged(WalkOrder, count);
        auto* item = WalkOrder[index];
        if (item->ClockManagerIndex <= 0) continue;
        const bool simulateOnPause = (*item)[ObjectData::SimulateOnPause] != 0 ||
                                     (static_cast<std::uint32_t>(ClockManager.FlagsAt(item->ClockManagerIndex)) &
                                      0x00020000u) != 0;
        if (!simulateOnPause) continue;
        const auto opcode = WaitInstructionOpcode(item);
        if (opcode == sleepOpcode) {
            ClearWaitCounter(item);
            ClockManager.SetWaitTicksAt(item->ClockManagerIndex, 0);
        } else if (opcode == idleForInputOpcode) {
            ClearWaitCounter(item);
        }
    }
}

bool SimulationWorld::PlaceCreatedObjectInHand(XObject* holder, XObject* created) {
    if (!holder) throw Base::ArgumentNullException("holder");
    if (!created) throw Base::ArgumentNullException("created");
    if (holder == created || (*created)[ObjectData::ContainerId] != 0 ||
        (*holder)[ObjectData::ContainerId] == created->ClockManagerIndex)
        return false;
    return TryPlaceInFirstRealSlot(holder, created);
}

// Places into hierarchy slot 1 while intentionally leaving ObjectData.SlotNumber at 0.
bool SimulationWorld::TryPlaceInFirstRealSlot(XObject* holder, XObject* item) {
    if (!holder) throw Base::ArgumentNullException("holder");
    if (!item) throw Base::ArgumentNullException("item");
    if (holder == item || IsInSlotSubtree(holder, item)) return false;
    if (holder->Slots.size() <= 1) return false;

    const auto heldKey = item->ClockManagerIndex;
    if (holder->Slots[1] == heldKey && (*item)[ObjectData::ContainerId] == holder->ClockManagerIndex &&
        (*item)[ObjectData::ParentId] == holder->ClockManagerIndex && (*item)[ObjectData::SlotHierNumber] == 1)
        return true;
    if (holder->Slots[1] != 0) return false;

    std::unordered_set<std::int16_t> visited{holder->ClockManagerIndex};
    XObject* ancestor = holder;
    while (ancestor && (*ancestor)[ObjectData::ParentId] != 0) {
        auto* current = ancestor;
        const auto slotHier = (*current)[ObjectData::SlotHierNumber];
        ancestor = ObjectByStackObject(current, (*current)[ObjectData::ParentId]);
        const bool isTileOverlap = slotHier == 0 && ancestor && !ancestor->Slots.empty() &&
                                   ancestor->Slots[0] == current->ClockManagerIndex;
        if (!ancestor || !visited.insert(ancestor->ClockManagerIndex).second ||
            (!isTileOverlap && ancestor == item))
            return false;
    }

    if ((*item)[ObjectData::ParentId] != 0) {
        auto* priorContainer = ObjectByStackObject(item, (*item)[ObjectData::ParentId]);
        const auto priorSlot = (*item)[ObjectData::SlotHierNumber];
        if (!priorContainer || priorSlot < 0 || priorSlot >= static_cast<int>(priorContainer->Slots.size()) ||
            priorContainer->Slots[priorSlot] != heldKey)
            return false;
    }

    UnplaceObjectFromGridOrSlot(item);
    holder->Slots.at(1) = heldKey;
    (*item)[ObjectData::ContainerId] = holder->ClockManagerIndex;
    (*item)[ObjectData::ParentId] = holder->ClockManagerIndex;
    (*item)[ObjectData::SlotNumber] = 0;
    (*item)[ObjectData::SlotHierNumber] = 1;
    SetObjectPosition(item, holder->Position);
    return true;
}

std::vector<XObject*> SimulationWorld::PlaceObjectOrMultiTileGroup(
    XObject* item, ObjectPosition at, const std::function<void(XObject*)>& placementCallback,
    std::int16_t sourceParam5, TreeStack* checkStack, bool directClassCallback,
    MultiTilePlacementCursorGroup* cursorGroup, XObject* placementContainer, std::int16_t placementSlotNumber,
    const std::function<void(XObject*)>& onPriorContainerDetached) {
    XObject* lead = nullptr;
    if (IsMultiTileClass(item))
        lead = item->MultiTileMasterId == 0 ? item : ObjectById(item->MultiTileMasterId);
    if (!lead) {
        const bool single = !IsMultiTileClass(item);
        if (!single || !directClassCallback) UpdateMultiTileMoveRequest(item, at, sourceParam5);
        MoveTileRoot(item, at, placementContainer, placementSlotNumber, onPriorContainerDetached);
        if (placementCallback) placementCallback(item);
        return {item};
    }

    const bool wrapperRoot = !directClassCallback && item == lead;
    if (wrapperRoot) {
        UpdateMultiTileMoveRequest(lead, at, sourceParam5);
        lead->MultiTileMoveFlag1B0 = lead->MultiTileMoveAssociatedObject ? 0 : 1;
    }
    XObject* associatedMove = cursorGroup ? cursorGroup->AssociatedObjectFor(lead) : nullptr;
    if (!associatedMove) associatedMove = lead->MultiTileMoveAssociatedObject;
    if (wrapperRoot && !activeAssociatedPlacementCallbacks_.Contains(lead->Id) && associatedMove) {
        auto* associated = associatedMove;
        XObject* referenceObject = nullptr;
        int referenceSlot = -1;
        if (TryApplyAssociatedPlacement(lead, associated, at, checkStack, referenceObject, referenceSlot)) {
            const int associatedValue =
                Objd(associated, Formats::ObjdField::MasterId) == 0 || !associated->TypeRecord
                    ? 0
                    : associated->TypeRecord->AlternativeObjectPrice.value_or(0);
            const int placementContextValue = FamilyBudget ? FamilyBudget->ReadFamilyBudget() : 0;
            if (placementContextValue < associatedValue && associatedValue != 0 && cursorGroup &&
                cursorGroup->HasError15Gate(lead))
                LastPlacementFailureCode = 0x15;
            else
                lead->MultiTileMoveFlag1B0 = 1;
            activeAssociatedPlacementCallbacks_.Add(lead->Id);
            {
                struct Restore {
                    SimulationWorld& World;
                    std::int16_t Id;
                    ~Restore() { World.activeAssociatedPlacementCallbacks_.Remove(Id); }
                } restore{*this, lead->Id};
                const auto slotNumber = static_cast<std::int16_t>(
                    referenceObject && referenceSlot >= 0 ? referenceSlot + 1 : 0);
                if (dynamic_cast<XPerson*>(associated))
                    PlaceObjectCore(associated, at, checkStack, referenceObject, slotNumber, true, cursorGroup);
                else
                    PlaceObjectCore(associated, at, checkStack,
                                    referenceObject && referenceSlot >= 0 ? referenceObject : nullptr, slotNumber,
                                    IsMultiTileClass(associated), cursorGroup);
            }
            RefreshAssociatedPlacementHelper(associated);
        }
    }

    const auto requestedOffset = MultiTileOffset(item);
    const auto delegatedTarget =
        item == lead ? at
                     : ObjectPosition{at.X - requestedOffset.X, at.Y - requestedOffset.Y,
                                      LotGeometry::OffsetLevel(at.Height, -requestedOffset.Height)};
    const auto leadOffset = MultiTileOffset(lead);
    std::unordered_set<std::int16_t> visited;
    std::vector<XObject*> movedParts;
    const bool targetInLot = IsInsideLotTile(delegatedTarget.X >> 4, delegatedTarget.Y >> 4);
    for (auto* part = lead; part && visited.insert(part->Id).second;) {
        const auto nextId = part->MultiTileNextId;
        const auto partOffset = MultiTileOffset(part);
        const ObjectPosition destination{
            delegatedTarget.X - leadOffset.X + partOffset.X, delegatedTarget.Y - leadOffset.Y + partOffset.Y,
            LotGeometry::OffsetLevel(delegatedTarget.Height, partOffset.Height - leadOffset.Height)};
        if (targetInLot) {
            MoveTileRoot(part, destination, placementContainer, placementSlotNumber, onPriorContainerDetached);
            if (placementCallback) placementCallback(part);
        } else {
            BeginObjectRemoval(part, 1);
        }
        movedParts.push_back(part);
        part = nextId == 0 ? nullptr : ObjectById(nextId);
    }

    if (wrapperRoot)
        for (auto* part : movedParts) {
            part->MultiTileMovePositionState = part->Position;
            part->MultiTileMoveFlag1B0 = lead->MultiTileMoveFlag1B0;
            part->MultiTileMoveValue1C0 = -1.0f;
        }
    return movedParts;
}

bool SimulationWorld::TryApplyAssociatedPlacement(XObject* mover, XObject* associated, ObjectPosition requested,
                                                  TreeStack* checkStack, XObject*& referenceObject,
                                                  int& referenceSlot) {
    referenceObject = ObjectTableEntry(mover->MultiTileMoveValue1C4);
    referenceSlot = mover->MultiTileMoveValue1C6;
    const bool accepted = !referenceObject
                              ? CanPlaceObject(associated, requested, checkStack)
                              : CanUserPlaceReferencedSlot(associated, requested, referenceObject, referenceSlot);
    if (accepted) return true;

    if (LastPlacementFailureCode != 0x0b || Objd(associated, Formats::ObjdField::MasterId) != 0) return false;

    const int tileX = requested.X >> 4;
    const int tileY = requested.Y >> 4;
    for (auto* candidate : ObjectsAtTile(tileX, tileY, requested.Height)) {
        for (int slotIndex = 0; slotIndex < static_cast<int>(candidate->FootprintSlots.size()); slotIndex++) {
            const int heightCode = candidate->FootprintSlots[slotIndex]->HeightCode;
            const auto allowedHeightFlags = Word(associated, ObjectData::AllowedHeightFlags);
            if (heightCode == 0 || (allowedHeightFlags & (1 << ((heightCode - 1) & 0x1f))) == 0) continue;

            if (!CanUserPlaceReferencedSlot(associated, requested, candidate, slotIndex)) continue;

            mover->MultiTileMoveValue1C4 = candidate->ClockManagerIndex;
            mover->MultiTileMoveValue1C6 = static_cast<std::int16_t>(slotIndex);
            referenceObject = candidate;
            referenceSlot = slotIndex;
            if ((*associated)[ObjectData::RotationNotches] != 0) {
                const int candidateDirection = AssociatedPlacementDirection(candidate, requested);
                const int directionDelta = candidateDirection - (*associated)[ObjectData::Direction];
                const int adjustment = directionDelta / (*associated)[ObjectData::RotationNotches];
                ApplyAssociatedPlacementAdjustment(mover, adjustment, checkStack);
            }
            return true;
        }
    }
    const auto allowedMask = Word(associated, ObjectData::AllowedHeightFlags);
    LastPlacementFailureCode = allowedMask != 0 && (allowedMask & 0xfff7) == 0 ? 0x24 : 0x0b;
    return false;
}

int SimulationWorld::AssociatedPlacementDirection(XObject* candidate, ObjectPosition requested) {
    const int originalDirection = (*candidate)[ObjectData::Direction] & 7;
    if (Objd(candidate, Formats::ObjdField::MasterId) == 0) return originalDirection;
    int direction = originalDirection;
    int clearSteps = 0;
    static constexpr std::pair<int, int> offsets[8] = {{-1, 0}, {-1, 1}, {0, 1},  {1, 1},
                                                       {1, 0},  {1, -1}, {0, -1}, {-1, -1}};
    for (int attempt = 0; attempt < 4; attempt++) {
        const auto [x, y] = offsets[direction];
        const ObjectPosition adjacent{candidate->Position.X + (x << 4), candidate->Position.Y + (y << 4),
                                      requested.Height};
        if (!IsAssociatedOffsetTileClear(adjacent)) break;
        direction = (direction + 2) & 7;
        clearSteps++;
    }
    return clearSteps == 4 ? originalDirection : direction;
}

bool SimulationWorld::IsAssociatedOffsetTileClear(ObjectPosition position) {
    for (auto* item : ObjectsAtTile(position.X >> 4, position.Y >> 4, position.Height)) {
        const auto flags = Word(item, ObjectData::Flags);
        const bool clear = (flags & 0x0004) == 0 ? (flags & 0x0010) != 0 : (flags & 0x0002) == 0;
        if (!clear) return false;
    }
    return true;
}

void SimulationWorld::ApplyAssociatedPlacementAdjustment(XObject* mover, int directionDelta, TreeStack* checkStack) {
    const auto group = MultiTileMembers(mover);
    const auto savedPosition = mover->Position;
    constexpr const char* needsStack =
        "Associated multi-tile adjustment requires function 10's active tree stack.";

    for (auto* member : group) {
        const auto tree = FunctionTreeId(member, 10);
        if (tree == 0) continue;
        if (!checkStack || !member->TypeRecord || !member->TypeRecord->BehaviorScope)
            throw Base::NotSupportedException(needsStack);
        checkStack->RunToReturn(member->TypeRecord->BehaviorScope, {}, false, tree, 0);
    }
    for (auto* member : group) {
        if (Objd(member, Formats::ObjdField::MasterId) == 0 && FunctionTreeId(member, 10) != 0) {
            if (!checkStack || !member->TypeRecord || !member->TypeRecord->BehaviorScope)
                throw Base::NotSupportedException(needsStack);
        }
        BeginObjectRemoval(member, 1);
    }
    RefreshInteractionAfterObjectRemoval(mover);

    const int rotation = (static_cast<std::uint16_t>((*mover)[ObjectData::RotationNotches]) * directionDelta) & 7;
    if (rotation == 0) return;
    for (auto* member : group) {
        (*member)[ObjectData::Direction] =
            static_cast<std::int16_t>(((*member)[ObjectData::Direction] + rotation) & 7);
        SetObjectPosition(member, member->Position);
    }
    RefreshMultiTileOffsetsAfterRotation(mover);

    if (!CanPlaceObject(mover, savedPosition, checkStack) && !IsInsidePlacementLot(savedPosition)) {
        for (auto* member : group) {
            (*member)[ObjectData::Direction] =
                static_cast<std::int16_t>(((*member)[ObjectData::Direction] - rotation) & 7);
            SetObjectPosition(member, member->Position);
        }
        RefreshMultiTileOffsetsAfterRotation(mover);
    }
    if (CanPlaceObject(mover, savedPosition, checkStack))
        PlaceObjectCore(mover, savedPosition, checkStack, nullptr, 0, true);
}

void SimulationWorld::RefreshMultiTileOffsetsAfterRotation(XObject* item) {
    auto* lead = item->MultiTileMasterId == 0 ? item : ObjectById(item->MultiTileMasterId);
    if (!lead) lead = item;
    if (!lead->SavedMultiTileState) return;
    const auto leadState = *lead->SavedMultiTileState;
    const int direction = (*lead)[ObjectData::Direction] & 7;
    for (auto* member : MultiTileMembers(lead)) {
        if (!member->SavedMultiTileState) continue;
        auto state = *member->SavedMultiTileState;
        const int x = state.Value0x194 - leadState.Value0x194;
        const int y = state.Value0x198 - leadState.Value0x198;
        std::pair<int, int> rotated{0, 0};
        if (direction == 0) rotated = {x, y};
        else if (direction == 2) rotated = {-y, x};
        else if (direction == 4) rotated = {-x, -y};
        else if (direction == 6) rotated = {y, -x};
        state.Value0x1A0 = rotated.first;
        state.Value0x1A4 = rotated.second;
        state.Value0x1A8 = state.Value0x19C - leadState.Value0x19C;
        member->SavedMultiTileState = state;
    }
}

bool SimulationWorld::IsInsidePlacementLot(ObjectPosition position) {
    return IsInsideLotTile(position.X >> 4, position.Y >> 4);
}

void SimulationWorld::RefreshAssociatedPlacementHelper(XObject* associated) {
    if (associated->AssociatedPlacementHelper) associated->AssociatedPlacementHelper->RefreshAfterMove();
}

void SimulationWorld::UpdateMultiTileMoveRequest(XObject* item, ObjectPosition requested, std::int16_t sourceParam5) {
    if (item->MultiTileMovePositionState && *item->MultiTileMovePositionState == requested) {
        item->MultiTileMoveValue1C6 = sourceParam5;
    } else {
        item->MultiTileMoveValue1C4 = 0;
        item->MultiTileMoveValue1C6 = 0;
    }
}

std::vector<XObject*> SimulationWorld::MultiTileMembers(XObject* item) {
    auto* lead = item->MultiTileMasterId == 0 ? item : ObjectById(item->MultiTileMasterId);
    if (!lead) lead = item;
    std::vector<XObject*> members;
    std::unordered_set<std::int16_t> visited;
    for (auto* part = lead; part && visited.insert(part->Id).second;) {
        members.push_back(part);
        part = part->MultiTileNextId == 0 ? nullptr : ObjectById(part->MultiTileNextId);
    }
    return members;
}

ObjectPosition SimulationWorld::MultiTileOffset(XObject* part) {
    const auto& state = part->SavedMultiTileState;
    if (!state) return {0, 0, 0};
    return {state->Value0x1A0 << 4, state->Value0x1A4 << 4, state->Value0x1A8.value_or(0)};
}

void SimulationWorld::ClearExecutionTraces() {
    ExecutionTrace.clear();
    AutonomyAttemptTrace.clear();
    PrimitiveResultTrace.clear();
    RouteCandidateTrace.clear();
    LastRouteCandidateFailureReason.clear();
    NativeRouteTrace.clear();
    RouteSearchTrace.clear();
    TreeCallTrace.clear();
    NamedTreeLookupTrace.clear();
    InteractionTestTrace.clear();
    MissingAnimationTrace.clear();
}

std::optional<std::string> SimulationWorld::StringTableEntry(XObject* stackObject, XObject* me, std::int16_t table,
                                                             int index) {
    const TreeStack::Table candidates[] = {
        stackObject && stackObject->TypeRecord ? stackObject->TypeRecord->BehaviorScope : nullptr,
        me->TypeRecord ? me->TypeRecord->BehaviorScope : nullptr};
    for (const auto& candidate : candidates) {
        const auto* scope = dynamic_cast<const Content::BehaviorScope*>(candidate.get());
        if (!scope) continue;
        for (const auto& file : {scope->Private, scope->SemiGlobal, scope->Global}) {
            if (!file) continue;
            const auto* chunk = file->Find(Formats::ResourceType::Str, static_cast<std::uint16_t>(table));
            if (!chunk) continue;
            const auto strings = Formats::StringTable::Read(*file, *chunk).ForLanguage(Language);
            if (index >= 0 && index < static_cast<int>(strings.size())) return strings[index];
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::int16_t SimulationWorld::NeighborObjectKey(std::int16_t oneBasedIndex) {
    const auto neighbor = NeighborManagerEntry(oneBasedIndex);
    if (!neighbor || neighbor->TypeRecordKey == 0) return 0;
    for (auto* item : WalkOrder)
        if (item->TypeRecord && item->TypeRecord->Key == neighbor->TypeRecordKey) return item->ClockManagerIndex;
    return 0;
}

std::int16_t SimulationWorld::NeighborBelongsToHouse(std::int16_t oneBasedIndex) {
    const auto neighbor = NeighborManagerEntry(oneBasedIndex);
    if (!neighbor || NeighborInteractionManagerTypeKeys.empty()) return 0;
    return Has(NeighborInteractionManagerTypeKeys, neighbor->TypeRecordKey) ? 1 : 0;
}

std::int16_t SimulationWorld::NeighborWordE8(std::int16_t oneBasedIndex) {
    const auto neighbor = NeighborManagerEntry(oneBasedIndex);
    return neighbor ? neighbor->PersonData.at(58) : std::int16_t{0};
}

std::int16_t SimulationWorld::NeighborFriendCount(std::int16_t oneBasedIndex) {
    const auto subject = NeighborManagerEntry(oneBasedIndex);
    if (!subject) return 0;
    if (subject->RelationshipsChangedFlag24) {
        int count = 0;
        for (const auto& candidate : NeighborWalkOrder) {
            if (!candidate || candidate == subject) continue;
            const auto& flags = candidate->FriendEligibilityObjectFlagsB4;
            if (!flags || (*flags & 0xC) != 4) continue;
            if (candidate->PersonData.at(61) == 0) continue;
            if (subject->Relationships.Count(candidate->Id) == 0 || candidate->Relationships.Count(subject->Id) == 0)
                continue;
            if (subject->Relationships.Get(candidate->Id, 0) < FriendshipThreshold ||
                candidate->Relationships.Get(subject->Id, 0) < FriendshipThreshold)
                continue;
            count++;
        }
        subject->FriendCountWord20 = count;
    }
    return static_cast<std::int16_t>(subject->FriendCountWord20);
}

std::int16_t SimulationWorld::NeighborInteractionValue(std::int16_t oneBasedIndex) {
    if (NeighborhoodFamilies) {
        if (const auto neighborState = NeighborManagerEntry(oneBasedIndex))
            return NeighborhoodFamilies->HouseNumberForMember(neighborState->TypeRecordKey);
    }
    auto* neighbor = NeighborTableEntry(oneBasedIndex);
    if (!neighbor) return 0;
    for (auto* item : InteractionLookupOrder)
        if (item->HasNeighborSubobjectReference(neighbor)) return static_cast<std::int16_t>(item->Position.Height);
    return 0;
}

std::int16_t SimulationWorld::NeighborInteractionFlag(std::int16_t oneBasedIndex, int flagBit) {
    if (flagBit != 0 && flagBit != 1) throw Base::ArgumentOutOfRangeException("flagBit");
    const auto neighbor = NeighborManagerEntry(oneBasedIndex);
    if (!neighbor || neighbor->PersonData.at(61) == 0) return 0;
    const auto familyNumber = neighbor->PersonData.at(61);
    if (NeighborhoodFamilies && NeighborhoodFamilies->Exists(familyNumber))
        return NeighborhoodFamilies->HouseNumber(familyNumber) != 0
                   ? static_cast<std::int16_t>((NeighborhoodFamilies->Flags(familyNumber) >> flagBit) & 1)
                   : std::int16_t{0};
    auto* interactionObject = FindInteractionObjectByTableWord(familyNumber);
    if (!interactionObject || interactionObject->Position.Height == 0) return 0;
    return static_cast<std::int16_t>((interactionObject->NeighborInteractionFlagsWord138 >> flagBit) & 1);
}

std::int16_t SimulationWorld::NeighborInteractionCount(std::int16_t oneBasedIndex) {
    if (NeighborhoodFamilies) {
        if (const auto neighborState = NeighborManagerEntry(oneBasedIndex)) {
            const auto familyNumber = neighborState->PersonData.at(61);
            if (familyNumber == 0 || !NeighborhoodFamilies->Exists(familyNumber)) return 0;
            return static_cast<std::int16_t>(CountFamilyFriends(*NeighborhoodFamilies, familyNumber));
        }
    }
    auto* neighbor = NeighborTableEntry(oneBasedIndex);
    if (!neighbor || neighbor->NeighborInteractionTargetWordEE == 0) return 0;
    auto* interactionObject = FindInteractionObjectByTableWord(neighbor->NeighborInteractionTargetWordEE);
    if (!interactionObject) return 0;
    if (interactionObject->NeighborInteractionStateByte124 != 0) {
        interactionObject->NeighborInteractionCountWord120 = CountNeighborInteractions(interactionObject);
        interactionObject->NeighborInteractionStateByte124 = 0;
    }
    return static_cast<std::int16_t>(interactionObject->NeighborInteractionCountWord120);
}

int SimulationWorld::CountFamilyFriends(INeighborhoodFamilies& families, std::int16_t familyNumber) {
    const auto memberGuids = families.MemberGuids(familyNumber);
    if (memberGuids.empty()) return 0;
    int count = 0;
    for (const auto& candidate : NeighborWalkOrder) {
        if (!candidate || families.HasMember(familyNumber, candidate->TypeRecordKey) ||
            candidate->PersonData.at(61) == 0)
            continue;

        for (const auto memberGuid : memberGuids) {
            const auto member = std::ranges::find_if(NeighborWalkOrder, [memberGuid](const auto& item) {
                return item && item->TypeRecordKey == memberGuid;
            });
            if (member == NeighborWalkOrder.end()) continue;
            const auto& memberNeighbor = *member;
            if (candidate->Relationships.Count(memberNeighbor->Id) <= 0 ||
                memberNeighbor->Relationships.Count(candidate->Id) <= 0)
                continue;
            if (candidate->Relationships.Get(memberNeighbor->Id, 0) < FriendshipThreshold ||
                memberNeighbor->Relationships.Get(candidate->Id, 0) < FriendshipThreshold ||
                candidate->PersonData.at(65) >= 2)
                continue;

            count++;
            break;
        }
    }
    return count;
}

int SimulationWorld::CountFamilyFriends(const Formats::Family& family, const Formats::Neighbors& neighbors,
                                        int friendshipThreshold) {
    return CountFamilyFriends(family.Members(), neighbors.Entries(), friendshipThreshold);
}

int SimulationWorld::CountFamilyFriends(const std::vector<std::uint32_t>& familyMemberGuids,
                                        const std::vector<Formats::Neighbor>& neighbors, int friendshipThreshold) {
    if (familyMemberGuids.empty() || neighbors.empty()) return 0;

    const std::unordered_set<std::uint32_t> memberSet(familyMemberGuids.begin(), familyMemberGuids.end());
    std::unordered_map<std::uint32_t, const Formats::Neighbor*> membersByGuid;
    for (const auto& entry : neighbors)
        if (memberSet.contains(entry.Guid)) membersByGuid.try_emplace(entry.Guid, &entry);

    const auto dataAt = [](const Formats::Neighbor& entry, std::size_t field) -> std::optional<int> {
        if (!entry.PersonData || entry.PersonData->size() <= field) return std::nullopt;
        return (*entry.PersonData)[field];
    };
    const bool enforceFamilyNumber = std::ranges::any_of(
        neighbors, [&](const auto& entry) { return dataAt(entry, 61).value_or(0) != 0; });
    const bool hasMemberSideRelationships = std::ranges::any_of(neighbors, [&](const auto& entry) {
        return memberSet.contains(entry.Guid) && entry.Relationships.Count() > 0;
    });
    const bool hasCandidateSideRelationships = std::ranges::any_of(neighbors, [&](const auto& entry) {
        return !memberSet.contains(entry.Guid) && entry.Relationships.Count() > 0;
    });
    const bool requireMutual = hasMemberSideRelationships && hasCandidateSideRelationships;

    int count = 0;
    for (const auto& candidate : neighbors) {
        if (memberSet.contains(candidate.Guid)) continue;
        if (enforceFamilyNumber && dataAt(candidate, 61).value_or(0) == 0) continue;
        if (dataAt(candidate, 65).value_or(0) >= 2) continue;

        for (const auto memberGuid : familyMemberGuids) {
            const auto found = membersByGuid.find(memberGuid);
            if (found == membersByGuid.end()) continue;
            const auto& member = *found->second;
            bool present = false;
            const int toMember = RelationshipValue(candidate.Relationships, member.NeighborId, present);
            const bool hasCandidateToMember = present && toMember >= friendshipThreshold;
            const int toCandidate = RelationshipValue(member.Relationships, candidate.NeighborId, present);
            const bool hasMemberToCandidate = present && toCandidate >= friendshipThreshold;
            const bool isFriend = requireMutual ? hasCandidateToMember && hasMemberToCandidate
                                                : hasCandidateToMember || hasMemberToCandidate;
            if (!isFriend) continue;

            count++;
            break;
        }
    }

    return count;
}

int SimulationWorld::CountFamilyFriends(const Formats::Family& family) {
    if (family.Members().empty()) return 0;
    Base::HashSet<int> memberSet;
    for (const auto guid : family.Members()) memberSet.Add(static_cast<int>(guid));
    std::vector<std::shared_ptr<NeighborState>> roster;
    if (!NeighborWalkOrder.empty()) {
        for (const auto& neighbor : NeighborWalkOrder)
            if (neighbor) roster.push_back(neighbor);
    } else {
        for (const auto& [id, neighbor] : Neighbors) roster.push_back(neighbor);
    }
    if (roster.empty()) return 0;

    const bool enforceFamilyNumber =
        std::ranges::any_of(roster, [](const auto& n) { return n->PersonData.at(61) != 0; });
    const bool hasMemberSide = std::ranges::any_of(roster, [&](const auto& n) {
        return memberSet.Contains(n->TypeRecordKey) && n->Relationships.Snapshot().Count() > 0;
    });
    const bool hasCandidateSide = std::ranges::any_of(roster, [&](const auto& n) {
        return !memberSet.Contains(n->TypeRecordKey) && n->Relationships.Snapshot().Count() > 0;
    });
    const bool requireMutual = hasMemberSide && hasCandidateSide;
    const int threshold = FriendshipThreshold > 0 ? FriendshipThreshold : 50;

    int count = 0;
    for (const auto& candidate : roster) {
        if (memberSet.Contains(candidate->TypeRecordKey)) continue;
        if (enforceFamilyNumber && candidate->PersonData.at(61) == 0) continue;
        if (candidate->PersonData.at(65) >= 2) continue;

        for (const auto memberKey : memberSet) {
            const auto found =
                std::ranges::find_if(roster, [memberKey](const auto& n) { return n->TypeRecordKey == memberKey; });
            if (found == roster.end()) continue;
            const auto& member = *found;
            const bool toMember = candidate->Relationships.Count(member->Id) > 0 &&
                                  candidate->Relationships.Get(member->Id, 0) >= threshold;
            const bool toCandidate = member->Relationships.Count(candidate->Id) > 0 &&
                                     member->Relationships.Get(candidate->Id, 0) >= threshold;
            if (requireMutual ? (toMember && toCandidate) : (toMember || toCandidate)) {
                count++;
                break;
            }
        }
    }

    return count;
}

}  // namespace SimsEngine::Simulation
