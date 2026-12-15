#include "SimsEngine/Simulation/SimulationWorld.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <unordered_set>

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "Base/Number.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/LotObjects.hpp"
#include "SimsEngine/Simulation/BurnPrimitive.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/Simulation/FindLocationParams.hpp"
#include "SimsEngine/Simulation/InteractionMenus.hpp"
#include "SimsEngine/Simulation/InteractionScopeTable.hpp"
#include "SimsEngine/Simulation/PersonInteractionStack.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

namespace {

std::uint16_t Word(const XObject* item, ObjectData field) { return static_cast<std::uint16_t>((*item)[field]); }

int Objd(const XObject* item, Formats::ObjdField field) { return item->Definition[static_cast<int>(field)]; }

bool HasDefinition(const XObject* item, Formats::ObjdField field) {
    return item->Definition.size() > static_cast<std::size_t>(field);
}

bool IsMultiTileClass(const XObject* item) {
    return item->RuntimeClass == Formats::ObjectClass::MultiTileObject ||
           item->RuntimeClass == Formats::ObjectClass::Portal;
}

// C# `checked((short)value)`
std::int16_t CheckedShort(int value) {
    if (value < std::numeric_limits<std::int16_t>::min() || value > std::numeric_limits<std::int16_t>::max())
        throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<std::int16_t>(value);
}

bool IsInsideLotTile(int x, int y) {
    return x > 0 && y > 0 && x < LotGeometry::LotDimension - 1 && y < LotGeometry::LotDimension - 1;
}

bool IsPersonObject(XObject* item) {
    return dynamic_cast<XPerson*>(item) ||
           (item->TypeRecord && item->TypeRecord->ObjectType == XPerson::PersonType) ||
           (HasDefinition(item, Formats::ObjdField::Type) &&
            Objd(item, Formats::ObjdField::Type) == XPerson::PersonType);
}

template <typename T>
bool Has(const std::vector<T>& values, const T& value) {
    return std::ranges::find(values, value) != values.end();
}

bool ContainsOrdinalIgnoreCase(std::string_view text, std::string_view part) {
    for (std::size_t at = 0; at + part.size() <= text.size(); at++)
        if (Base::EqualsOrdinalIgnoreCase(text.substr(at, part.size()), part)) return true;
    return false;
}

TreeStack::Table ScopeOfType(const XObject* item) {
    return item->TypeRecord ? item->TypeRecord->BehaviorScope : nullptr;
}

std::string Hex(std::uint32_t value, int width) {
    char text[16];
    std::snprintf(text, sizeof text, "%0*X", width, value);
    return text;
}

}  // namespace

int SimulationWorld::ComputeSaveHouseInfo(bool& lotHasHouse, int& lotSize, int& transitFilterFlags,
                                          int& familyFlagsMask) {
    const int configured = (*this)[SimulationGlobal::LotSize];
    if (configured > 3 && configured <= LotGeometry::LotDimension) {
        lotSize = configured;
    } else {
        const int width = LotRoomMaps.Count() > 0 ? (*LotRoomMaps.begin()).second->Width : 0;
        lotSize = width > 0 ? width : LotGeometry::LotDimension;
    }
    (*this)[SimulationGlobal::LotSize] = static_cast<std::int16_t>(lotSize);

    lotHasHouse = ComputeLotHasHouse(lotSize);
    (*this)[SimulationGlobal::LotHasHouse] = lotHasHouse ? 1 : 0;

    familyFlagsMask = 0;
    transitFilterFlags = 0;
    bool hasCashRegister = false;
    bool hasCategoryBVar6 = false;
    bool hasCategoryBVar3 = false;
    bool hasCategoryBVar5 = false;
    bool hasCategoryBVar7 = false;

    for (auto* item : WalkOrder) {
        int category = (*item)[ObjectData::Category];
        if (category == 0 && item->TypeRecord && item->TypeRecord->Name && !item->TypeRecord->Name->empty()) {
            const auto& typeName = *item->TypeRecord->Name;
            if (Base::EqualsOrdinalIgnoreCase(typeName, "Baby"))
                category = 1;
            else if (ContainsOrdinalIgnoreCase(typeName, "Phone"))
                category = 9;
        }

        switch (category) {
            case 1:
                if (item->Position.X != -16 || item->Position.Y != -16) familyFlagsMask |= 0x1;
                break;
            case 4:
            case 0x2e:
            case 0x2f:
            case 0x30:
            case 0x47:
                transitFilterFlags |= 0x0001;
                break;
            case 9:
                familyFlagsMask |= 0x2;
                break;
            case 10:
                hasCashRegister = true;
                break;
            case 0x11:
            case 0x15:
            case 0x16:
            case 0x17:
            case 0x18:
            case 0x1e:
            case 0x27:
            case 0x28:
            case 0x3a:
            case 0x3b:
            case 0x4a:
                hasCategoryBVar6 = true;
                break;
            case 0x19:
            case 0x1a:
            case 0x32:
            case 0x48:
                transitFilterFlags |= 0x0002;
                break;
            case 0x2b:
            case 0x31:
            case 0x33:
            case 0x4d:
                transitFilterFlags |= 0x0040;
                break;
            case 0x49:
                transitFilterFlags |= 0x0004;
                break;
            case 0x4b:
                hasCategoryBVar3 = true;
                break;
            case 0x4c:
                hasCategoryBVar5 = true;
                break;
            case 0x50:
                transitFilterFlags |= 0x0080;
                break;
            case 0x53:
                transitFilterFlags |= 0x0400;
                break;
            case 0x54:
                transitFilterFlags |= 0x0100;
                break;
            case 0x55:
                transitFilterFlags |= 0x0200;
                break;
            case 0x5d:
            case 0x5e:
                transitFilterFlags |= 0x1000;
                break;
            case 0x5f:
                transitFilterFlags |= 0x0800;
                break;
            case 0x61:
                hasCategoryBVar7 = true;
                break;
        }
    }

    if (hasCategoryBVar6 && hasCashRegister) transitFilterFlags |= 0x0008;
    if (hasCategoryBVar3 && hasCashRegister) transitFilterFlags |= 0x0010;
    if ((hasCategoryBVar5 && hasCashRegister) || hasCategoryBVar7) transitFilterFlags |= 0x0020;

    (*this)[SimulationGlobal::FilterFlagsForTransitScreen] = static_cast<std::int16_t>(transitFilterFlags);
    return familyFlagsMask;
}

int SimulationWorld::ComputeSaveHouseInfo() {
    bool lotHasHouse = false;
    int lotSize = 0, transitFilterFlags = 0, familyFlagsMask = 0;
    return ComputeSaveHouseInfo(lotHasHouse, lotSize, transitFilterFlags, familyFlagsMask);
}

bool SimulationWorld::ComputeLotHasHouse(int lotSize) {
    const auto hasCatalogSort = [](const XObject* item) {
        return Objd(item, Formats::ObjdField::RoomSort) != 0 || Objd(item, Formats::ObjdField::FunctionSort) != 0 ||
               Objd(item, Formats::ObjdField::BuildModeType) != 0;
    };
    const bool anyObjectHasCatalogSort = std::ranges::any_of(WalkOrder, hasCatalogSort);

    for (auto* item : WalkOrder) {
        if (item->MultiTileMasterId != 0 && item->MultiTileMasterId != item->Id) continue;
        const int objectType = item->TypeRecord ? item->TypeRecord->ObjectType : Objd(item, Formats::ObjdField::Type);
        if (objectType == 7) continue;
        const int x = item->Position.X >> 4;
        const int y = item->Position.Y >> 4;
        if (x <= 0 || y <= 0 || x >= lotSize - 1 || y >= lotSize - 1) continue;
        if (LotTileFlags && !LotTileFlags->InsideLot(x, y)) continue;

        if (hasCatalogSort(item)) return true;

        if (!anyObjectHasCatalogSort && !SavedLotObjects && !dynamic_cast<XPerson*>(item) && objectType != 2 &&
            objectType != 7 && objectType != 8 && objectType != 9 && objectType != 11)
            return true;
    }

    std::vector<int> levels;
    for (const auto& [level, roomMap] : LotRoomMaps) levels.push_back(level);
    std::ranges::sort(levels);
    for (const int level : levels) {
        const auto& roomMap = **LotRoomMaps.Find(level);
        const int maxX = std::min(lotSize - 1, roomMap.Width - 1);
        const int maxY = std::min(lotSize - 1, roomMap.Height - 1);
        for (int x = 1; x < maxX; x++)
            for (int y = 1; y < maxY; y++) {
                if (LotTileFlags && !LotTileFlags->InsideLot(x, y)) continue;
                if (const auto stats = roomMap.StatisticsInputAt(x, y)) {
                    if (stats->Walls.UInt32At(0) != 0) return true;
                    if (stats->FloorGridWord && *stats->FloorGridWord != 0) return true;
                    if (level == 1 && stats->RawGroundWaterGridByte && *stats->RawGroundWaterGridByte != 0 &&
                        *stats->RawGroundWaterGridByte != 0xff)
                        return true;
                } else if (const auto wall = roomMap.RuntimeWallAt(x, y); wall && wall->Segments != 0) {
                    return true;
                }
            }
    }

    return false;
}

int SimulationWorld::CountNeighborInteractions(XObject* interactionObject) {
    int count = 0;
    for (auto* candidate : NeighborTableEntries) {
        if (!candidate || interactionObject->HasNeighborSubobjectReference(candidate) ||
            candidate->NeighborInteractionTargetWordEE == 0)
            continue;

        for (int position = 0; position < ActivePersonCount(); position++) {
            const int personRecordPosition = ActivePersonIndex(position);
            if (personRecordPosition < 0 || personRecordPosition >= static_cast<int>(PersonRecordKeys.size()))
                continue;
            const int personRecordKey = PersonRecordKeys[personRecordPosition];
            const auto found = std::ranges::find_if(NeighborTableEntries, [personRecordKey](XObject* item) {
                return item && item->TypeRecord && item->TypeRecord->Key == personRecordKey;
            });
            if (found == NeighborTableEntries.end()) continue;
            auto* activeNeighbor = *found;

            if (candidate->Relationships.Count(activeNeighbor->Id) == 0 ||
                activeNeighbor->Relationships.Count(candidate->Id) == 0)
                continue;
            if (candidate->Relationships.Get(activeNeighbor->Id, 0) < FriendshipThreshold ||
                activeNeighbor->Relationships.Get(candidate->Id, 0) < FriendshipThreshold ||
                candidate->NeighborInteractionWordF6 >= 2)
                continue;

            count++;
            break;
        }
    }
    return count;
}

std::optional<bool> SimulationWorld::AutonomyForced() const { return autonomyForced_; }

void SimulationWorld::SetAutonomyForced(std::optional<bool> value) {
    autonomyForced_ = value;
    if (value) {
        const std::int16_t sourceValue = *value ? 1 : 0;
        GlobalObjectTableEffectWords.Set(0x1e, sourceValue);
        (*this)[SimulationGlobal::FreeWill] = sourceValue;
    }
}

void SimulationWorld::StopObjectSounds(std::int16_t id) {
    PositionalSoundOwners.Remove(id);
    if (StopOwnerSounds) StopOwnerSounds(id);
    for (const auto& handler : ObjectSoundsStopped) handler(id);
}

void SimulationWorld::SetExecutionLocation(XObject* me, std::int16_t treeId, int instruction, std::uint16_t opcode,
                                           const std::array<std::uint8_t, 8>& operand, std::int16_t stackObjectKey,
                                           XObject* stackObject) {
    executionLocationOverride_.reset();
    executionLocationSnapshot_ =
        ExecutionLocationSnapshot{me, treeId, instruction, opcode, operand, stackObjectKey, stackObject};
}

void SimulationWorld::RestoreExecutionLocation(const ExecutionLocationState& state) {
    executionLocationSnapshot_ = state.Snapshot;
    executionLocationOverride_ = state.Override;
}

std::optional<std::string> SimulationWorld::CurrentExecutionLocation() const {
    if (executionLocationOverride_) return executionLocationOverride_;
    if (!executionLocationSnapshot_) return std::nullopt;
    const auto& snap = *executionLocationSnapshot_;
    auto* me = snap.Me;
    const int objectType = Objd(me, Formats::ObjdField::Type);
    const std::string guid = me->TypeRecord && me->TypeRecord->Key != 0
                                 ? "0x" + Hex(static_cast<std::uint32_t>(me->TypeRecord->Key), 8)
                                 : std::string("unknown");
    const int tileX = me->Position.X >> 4;
    const int tileY = me->Position.Y >> 4;
    const int tileValue = const_cast<SimulationWorld*>(this)->TileValueAt(tileX, tileY, me->Position.Height);
    std::string stack = "none";
    if (auto* stackObject = snap.StackObject) {
        const std::string stackType =
            stackObject->TypeRecord ? ", GUID 0x" + Hex(static_cast<std::uint32_t>(stackObject->TypeRecord->Key), 8)
                                    : std::string();
        stack = std::to_string(stackObject->Id) + " (OBJD type " +
                std::to_string(Objd(stackObject, Formats::ObjdField::Type)) + stackType + ")";
    }
    std::string operand;
    for (const auto value : snap.Operand) operand += Hex(value, 2);
    return "object " + std::to_string(me->Id) + " (OBJD type " + std::to_string(objectType) + ", GUID " + guid +
           "), BHAV " + std::to_string(snap.TreeId) + ", instruction " + std::to_string(snap.Instruction) +
           ", opcode 0x" + Hex(snap.Opcode, 1) + ", operand " + operand + ", stack key " +
           std::to_string(snap.StackObjectKey) + ", stack object " + stack + ", position ObjectPosition { X = " +
           std::to_string(me->Position.X) + ", Y = " + std::to_string(me->Position.Y) +
           ", Height = " + std::to_string(me->Position.Height) + " }, tile key " + std::to_string(tileValue);
}

void SimulationWorld::SetCurrentExecutionLocation(const std::optional<std::string>& value) {
    executionLocationOverride_ = value;
    executionLocationSnapshot_.reset();
}

// Handles GenericSimsCall 0x00, 0x08, and 0x09.
void SimulationWorld::RunGenericSimsCallInitialization(int mode) {
    if (mode == 0) {
        (*this)[SimulationGlobal::IsTutorialHouseNoYes] = 0;
        if (PersistLotSimulationStateImmediately) PersistLotSimulationStateImmediately();
    }
    NeighborhoodData.at(1) = CheckedShort(mode + 1);
    NeighborhoodData.at(2) = 0;
    PersistNeighborhoodState();
}

void SimulationWorld::PersistNeighborhoodState() {
    if (Host)
        Host->PersistNeighborhoodState();
    else if (PersistNeighborhoodStateImmediately)
        PersistNeighborhoodStateImmediately();
}

int SimulationWorld::TileValueAt(int tileX, int tileY, int level) {
    if (tileX < 0 || tileX >= 64 || tileY < 0 || tileY >= 64 || level < 1 || level > MaxIndexedLevel) return 0;
    return tileRoots_.GetValueOrDefault(TileKey{tileX, tileY, level});
}

std::uint8_t SimulationWorld::BuildModeType6PlacementFlagsAt(int tileX, int tileY, int level) {
    if (tileX < 0 || tileX >= 64 || tileY < 0 || tileY >= 64 || level < 1 || level > MaxIndexedLevel + 1) return 0;
    const auto* grid = BuildModeType6PlacementGrids.Find(level);
    return grid ? grid->at(tileX * 64 + tileY) : std::uint8_t{0};
}

bool SimulationWorld::HasPlacementEligibilityAt(int tileX, int tileY, int level) {
    if (level != 1 || tileX < 0 || tileX >= 64 || tileY < 0 || tileY >= 64) return false;
    const auto* grid = PlacementEligibilityGrids.Find(1);
    return grid && grid->at(tileX * 64 + tileY) != 0xff;
}

void SimulationWorld::SetPlacementEligibilityAt(int tileX, int tileY, std::uint8_t value) {
    if (tileX < 0 || tileX >= 64 || tileY < 0 || tileY >= 64)
        throw Base::ArgumentOutOfRangeException(
            "Placement eligibility cells must be inside the lot grid. (Parameter 'tileX')");
    if (!PlacementEligibilityGrids.ContainsKey(1))
        PlacementEligibilityGrids.Add(1, Base::Bytes(64 * 64, 0xff));
    PlacementEligibilityGrids.Find(1)->at(tileX * 64 + tileY) = value;
}

bool SimulationWorld::BlocksRouteDirectionAt(const World::RoomMap& map, int tileX, int tileY, int direction) {
    if (!IsInsideLotTile(tileX, tileY)) return false;
    auto mask = map.RouteBlockingMaskAt(tileX, tileY);
    for (auto* item : ObjectsAtTile(tileX, tileY, map.Level)) {
        const auto wallBlockFlags = (*item)[ObjectData::WallBlockFlags];
        if (wallBlockFlags == 0) continue;
        const int shift = static_cast<std::uint8_t>((*item)[ObjectData::Direction]) & 0x1f;
        auto objectMask = static_cast<std::uint32_t>(static_cast<int>(wallBlockFlags) << shift);
        objectMask = (objectMask & 0xff) | ((objectMask >> 8) & 0xff);
        mask |= objectMask;
    }
    return World::RoomMap::BlocksRouteDirection(mask, direction);
}

std::optional<TileKey> SimulationWorld::TileCell(ObjectPosition position) {
    const int x = position.X >> 4;
    const int y = position.Y >> 4;
    if (x >= 0 && x < 64 && y >= 0 && y < 64 && position.Height >= 1 && position.Height <= MaxIndexedLevel)
        return TileKey{x, y, position.Height};
    return std::nullopt;
}

void SimulationWorld::ReconcileObjectTileIndexAfterMapLoad() {
    for (auto* item : WalkOrder) {
        if (item->ClockManagerIndex <= 0) continue;
        const auto cell = TileCell(item->Position);
        if (!cell) continue;
        SetBuildModeType6PlacementFlag(item, item->Position, true);
        if ((*item)[ObjectData::ContainerId] == 0 && (*item)[ObjectData::ParentId] == 0 &&
            (*item)[ObjectData::SlotHierNumber] < 0 && !tileRoots_.ContainsKey(*cell))
            tileRoots_.Set(*cell, item->ClockManagerIndex);
    }
}

bool SimulationWorld::IsInSlotSubtree(XObject* target, XObject* root) {
    std::unordered_set<XObject*> visited;
    std::vector<XObject*> stack{root};
    while (!stack.empty()) {
        auto* current = stack.back();
        stack.pop_back();
        if (!visited.insert(current).second) continue;
        if (current == target) return true;
        for (std::size_t i = 0; i < current->Slots.size(); i++) {
            const auto key = current->Slots[i];
            if (key <= 0) continue;
            auto* child = current->ObjectTableEntry(key);
            if (!child) child = ObjectTableEntry(key);
            if (child) stack.push_back(child);
        }
    }
    return false;
}

void SimulationWorld::InsertTileRoot(XObject* item, std::optional<ObjectPosition> at) {
    if ((*item)[ObjectData::ParentId] != 0 || item->ClockManagerIndex <= 0) return;
    if (const auto cell = TileCell(at.value_or(item->Position))) tileRoots_.Set(*cell, item->ClockManagerIndex);
}

void SimulationWorld::RemoveTileRoot(XObject* item, std::optional<ObjectPosition> at) {
    if ((*item)[ObjectData::ParentId] == 0) UnplaceObjectFromGridOrSlot(item, at);
}

void SimulationWorld::DetachDirectPlacementLink(XObject* item, std::optional<ObjectPosition> at) {
    if (const auto cell = TileCell(at.value_or(item->Position))) {
        const auto* rootKey = tileRoots_.Find(*cell);
        if (rootKey && *rootKey == item->ClockManagerIndex) tileRoots_.Remove(*cell);
    }

    const auto parentIndex =
        (*item)[ObjectData::ParentId] > 0 ? (*item)[ObjectData::ParentId] : (*item)[ObjectData::ContainerId];
    auto slotIndex = (*item)[ObjectData::SlotHierNumber];
    if (slotIndex < 0 && (*item)[ObjectData::ContainerId] > 0 && (*item)[ObjectData::SlotNumber] > 0)
        slotIndex = (*item)[ObjectData::SlotNumber];
    XObject* parent = nullptr;
    if (parentIndex > 0) {
        parent = item->ObjectTableEntry(parentIndex);
        if (!parent) parent = ObjectTableEntry(parentIndex);
        if (!parent) parent = ObjectById(parentIndex);
    }
    if (parent) {
        if (slotIndex >= 0) {
            if (slotIndex < static_cast<int>(parent->Slots.size()) && parent->Slots[slotIndex] == item->ClockManagerIndex)
                parent->Slots[slotIndex] = 0;
            if (slotIndex > 0 && slotIndex - 1 < static_cast<int>(parent->FootprintSlots.size()) &&
                parent->FootprintSlots[slotIndex - 1]->OccupantObjectId == item->ClockManagerIndex)
                parent->FootprintSlots[slotIndex - 1]->OccupantObjectId = 0;
        } else {
            for (std::size_t i = 1; i < parent->Slots.size(); i++)
                if (parent->Slots[i] == item->ClockManagerIndex) parent->Slots[i] = 0;
            for (const auto& slot : parent->FootprintSlots)
                if (slot->OccupantObjectId == item->ClockManagerIndex) slot->OccupantObjectId = 0;
        }
    }
    (*item)[ObjectData::ParentId] = 0;
    (*item)[ObjectData::SlotHierNumber] = -1;
}

void SimulationWorld::UnplaceObjectFromGridOrSlot(XObject* item, std::optional<ObjectPosition> at) {
    const auto pos = at.value_or(item->Position);
    const auto oldCell = TileCell(pos);
    const int oldHeight = pos.Height;
    const auto oldParentKey = (*item)[ObjectData::ParentId];
    const auto oldSlotIndex = (*item)[ObjectData::SlotHierNumber];
    XObject* oldParent = nullptr;
    if (oldParentKey > 0) {
        oldParent = item->ObjectTableEntry(oldParentKey);
        if (!oldParent) oldParent = ObjectTableEntry(oldParentKey);
        if (!oldParent) oldParent = ObjectById(oldParentKey);
    }
    bool wasTileRoot = false;
    if (oldParentKey == 0 && oldCell) {
        const auto* currentKey = tileRoots_.Find(*oldCell);
        wasTileRoot = currentKey && *currentKey == item->ClockManagerIndex;
    }
    const bool wasParentSlotOccupant =
        oldParent && oldSlotIndex >= 0 &&
        ((oldSlotIndex < static_cast<int>(oldParent->Slots.size()) &&
          oldParent->Slots[oldSlotIndex] == item->ClockManagerIndex) ||
         (oldSlotIndex > 0 && oldSlotIndex - 1 < static_cast<int>(oldParent->FootprintSlots.size()) &&
          oldParent->FootprintSlots[oldSlotIndex - 1]->OccupantObjectId == item->ClockManagerIndex));

    DetachDirectPlacementLink(item, pos);

    if (item->Slots.empty() || item->Slots[0] <= 0) return;
    const auto displacedKey = item->Slots[0];
    item->Slots[0] = 0;
    auto* displaced = item->ObjectTableEntry(displacedKey);
    if (!displaced) displaced = ObjectTableEntry(displacedKey);
    if (!displaced || displaced == item) return;

    DetachDirectPlacementLink(displaced);
    if (wasParentSlotOccupant && oldParent && oldParent != displaced && !IsInSlotSubtree(oldParent, displaced) &&
        !IsInSlotSubtree(displaced, oldParent)) {
        if (oldSlotIndex < static_cast<int>(oldParent->Slots.size()))
            oldParent->Slots[oldSlotIndex] = displaced->ClockManagerIndex;
        if (oldSlotIndex > 0 && oldSlotIndex - 1 < static_cast<int>(oldParent->FootprintSlots.size()))
            oldParent->FootprintSlots[oldSlotIndex - 1]->OccupantObjectId = displaced->ClockManagerIndex;
        (*displaced)[ObjectData::ParentId] = oldParent->ClockManagerIndex;
        (*displaced)[ObjectData::SlotHierNumber] = oldSlotIndex;
        if (oldSlotIndex > 0) {
            (*displaced)[ObjectData::ContainerId] = oldParent->ClockManagerIndex;
            (*displaced)[ObjectData::SlotNumber] = oldSlotIndex;
        }
        auto moved = displaced->Position;
        moved.Height = oldParent->Position.Height;
        SetObjectPosition(displaced, moved);
    } else if (wasTileRoot && oldCell && displaced->ClockManagerIndex > 0) {
        const auto displacedCell = TileCell(displaced->Position);
        tileRoots_.Set(displacedCell ? *displacedCell : *oldCell, displaced->ClockManagerIndex);
        auto moved = displaced->Position;
        moved.Height = oldHeight;
        SetObjectPosition(displaced, moved);
    }
}

void SimulationWorld::DetachFromFootprintSlot(XObject* item) {
    if ((*item)[ObjectData::ParentId] > 0 || (*item)[ObjectData::ContainerId] > 0)
        UnplaceObjectFromGridOrSlot(item);
    else
        DetachDirectPlacementLink(item);
}

void SimulationWorld::MoveTileRoot(XObject* item, ObjectPosition destination, XObject* placementContainer,
                                   std::int16_t placementSlotNumber,
                                   const std::function<void(XObject*)>& onPriorContainerDetached) {
    const auto previous = item->Position;
    const std::int16_t previousDirection = item->FootprintBoundsDirection
                                               ? *item->FootprintBoundsDirection
                                               : (*item)[ObjectData::Direction];
    const bool isChair = HasFunction(item, 0x1a);
    auto* oldContainer = ResolveParentContainer(item);
    const bool wasFloorPlaced = !oldContainer && TileCell(previous).has_value();
    if (oldContainer && oldContainer != placementContainer && onPriorContainerDetached)
        onPriorContainerDetached(oldContainer);

    SetBuildModeType6PlacementFlag(item, previous, false);
    UnplaceObjectFromGridOrSlot(item, previous);
    if (wasFloorPlaced && isChair && (TileCell(previous) != TileCell(destination) || placementContainer)) {
        const auto oldOffset = LotGeometry::FootprintOffset(previousDirection);
        UpdateAdjacentChairFlag((previous.X >> 4) + (oldOffset.first >> 4),
                                (previous.Y >> 4) + (oldOffset.second >> 4), previous.Height);
    }

    std::int16_t destinationOccupantKey = 0;
    if (placementContainer) {
        if (placementSlotNumber > 0 &&
            placementSlotNumber - 1 < static_cast<int>(placementContainer->FootprintSlots.size()))
            destinationOccupantKey = placementContainer->FootprintSlots[placementSlotNumber - 1]->OccupantObjectId;
        else if (placementSlotNumber >= 0 && placementSlotNumber < static_cast<int>(placementContainer->Slots.size()))
            destinationOccupantKey = placementContainer->Slots[placementSlotNumber];
    } else if (const auto targetCell = TileCell(destination)) {
        destinationOccupantKey = CheckedShort(TileValueAt(targetCell->X, targetCell->Y, targetCell->Level));
    }

    XObject* displacedObject = nullptr;
    if (destinationOccupantKey > 0) {
        displacedObject = item->ObjectTableEntry(destinationOccupantKey);
        if (!displacedObject) displacedObject = ObjectTableEntry(destinationOccupantKey);
    }
    if (displacedObject && (displacedObject == item || IsInSlotSubtree(item, displacedObject) ||
                            IsInSlotSubtree(displacedObject, item)))
        displacedObject = nullptr;
    if (displacedObject) DetachDirectPlacementLink(displacedObject);

    const std::int16_t containerKey = placementContainer ? placementContainer->ClockManagerIndex : std::int16_t{0};
    (*item)[ObjectData::ContainerId] = containerKey;
    (*item)[ObjectData::SlotNumber] = !placementContainer ? std::int16_t{0} : placementSlotNumber;
    (*item)[ObjectData::ParentId] = containerKey;
    (*item)[ObjectData::SlotHierNumber] = !placementContainer ? std::int16_t{-1} : placementSlotNumber;
    if (placementContainer) {
        if (placementSlotNumber >= 0 && placementSlotNumber < static_cast<int>(placementContainer->Slots.size()))
            placementContainer->Slots[placementSlotNumber] = item->ClockManagerIndex;
        if (placementSlotNumber > 0 &&
            placementSlotNumber - 1 < static_cast<int>(placementContainer->FootprintSlots.size()))
            placementContainer->FootprintSlots[placementSlotNumber - 1]->OccupantObjectId = item->ClockManagerIndex;
    } else if (item->ClockManagerIndex > 0) {
        if (const auto destinationCell = TileCell(destination))
            tileRoots_.Set(*destinationCell, item->ClockManagerIndex);
    }

    const auto currentDirection = (*item)[ObjectData::Direction];
    SetObjectPosition(item, destination);
    if (displacedObject && item->ClockManagerIndex > 0) {
        if (item->Slots.empty()) item->Slots.push_back(0);
        item->Slots[0] = displacedObject->ClockManagerIndex;
        (*displacedObject)[ObjectData::ParentId] = item->ClockManagerIndex;
        (*displacedObject)[ObjectData::SlotHierNumber] = 0;
        auto moved = displacedObject->Position;
        moved.Height = destination.Height;
        SetObjectPosition(displacedObject, moved);
    }

    SetBuildModeType6PlacementFlag(item, destination, true);
    UpdateAdjacentChairFlag(destination.X >> 4, destination.Y >> 4, destination.Height);
    if (isChair) {
        if (TileCell(previous) == TileCell(destination) && !placementContainer && wasFloorPlaced &&
            previousDirection != currentDirection) {
            const auto oldOffset = LotGeometry::FootprintOffset(previousDirection);
            UpdateAdjacentChairFlag((previous.X >> 4) + (oldOffset.first >> 4),
                                    (previous.Y >> 4) + (oldOffset.second >> 4), previous.Height);
        }
        if (!placementContainer) {
            const auto newOffset = LotGeometry::FootprintOffset(currentDirection);
            UpdateAdjacentChairFlag((destination.X >> 4) + (newOffset.first >> 4),
                                    (destination.Y >> 4) + (newOffset.second >> 4), destination.Height);
        }
    }
    if ((Word(item, ObjectData::FlagField2) & 0x0400) != 0) DispatchNotice(0xf2, item->ClockManagerIndex);
}

void SimulationWorld::UpdateAdjacentChairFlag(int tileX, int tileY, int level) {
    constexpr int size = LotGeometry::LotDimension;
    if (tileX <= 0 || tileY <= 0 || tileX >= size - 1 || tileY >= size - 1) return;
    if (!RootObjectAtTile(tileX, tileY, level)) return;
    const auto tileObjects = ObjectsAtTile(tileX, tileY, level);

    bool hasAdjacentChair = false;
    for (std::int16_t dir = 0; dir < 8; dir += 2) {
        const auto offset = LotGeometry::FootprintOffset(dir);
        const int nx = tileX + (offset.first >> 4);
        const int ny = tileY + (offset.second >> 4);
        if (nx <= 0 || ny <= 0 || nx >= size - 1 || ny >= size - 1) continue;
        XObject* neighbor = nullptr;
        for (auto* candidate : ObjectsAtTile(nx, ny, level)) {
            if (!dynamic_cast<XPerson*>(candidate) &&
                ((*candidate)[ObjectData::ParentId] == 0 || (*candidate)[ObjectData::SlotHierNumber] == 0) &&
                (Word(candidate, ObjectData::Flags) & 4) == 0) {
                neighbor = candidate;
                break;
            }
        }
        if (neighbor && HasFunction(neighbor, 0x1a) &&
            ((*neighbor)[ObjectData::Direction] & 7) == ((dir + 4) & 7)) {
            hasAdjacentChair = true;
            break;
        }
    }

    for (auto* obj : tileObjects) {
        const auto oldFlags = Word(obj, ObjectData::Flags);
        const auto newFlags = static_cast<std::uint16_t>(hasAdjacentChair ? (oldFlags | 0x0100)
                                                                          : (oldFlags & ~0x0100));
        (*obj)[ObjectData::Flags] = static_cast<std::int16_t>(newFlags);
        if (((oldFlags ^ newFlags) & 0x0100) != 0 && HasFunction(obj, 0x19)) RunFunctionToCompletion(obj, 9);
    }
}

void SimulationWorld::SetBuildModeType6PlacementFlag(XObject* item, ObjectPosition position, bool present) {
    if (Objd(item, Formats::ObjdField::BuildModeType) != 6) return;
    const int x = position.X >> 4;
    const int y = position.Y >> 4;
    constexpr int size = LotGeometry::LotDimension;
    if (x <= 0 || y <= 0 || x >= size - 1 || y >= size - 1 || position.Height < 1 ||
        position.Height > MaxIndexedLevel + 1)
        return;
    if (!BuildModeType6PlacementGrids.ContainsKey(position.Height)) {
        if (!present) return;
        BuildModeType6PlacementGrids.Add(position.Height, Base::Bytes(size * size));
    }
    auto& cell = BuildModeType6PlacementGrids.Find(position.Height)->at(x * size + y);
    cell = static_cast<std::uint8_t>(present ? (cell | 0x08) : (cell & ~0x08));
}

std::vector<XObject*> SimulationWorld::ObjectsAtTile(int tileX, int tileY, int level) {
    auto* root = RootObjectAtTile(tileX, tileY, level);
    if (!root) return {};
    for (const auto slot : root->Slots) {
        if (auto* child = ObjectTableEntry(slot); child && child->Id != root->Id) {
            Base::HashSet<std::int16_t> activePath;
            return EnumerateSlotSubtree(root, activePath);
        }
    }
    return {root};
}

XObject* SimulationWorld::RootObjectAtTile(int tileX, int tileY, int level) {
    const int rootKey = TileValueAt(tileX, tileY, level);
    if (rootKey <= 0 || rootKey > std::numeric_limits<std::int16_t>::max()) return nullptr;
    return ObjectTableEntry(static_cast<std::int16_t>(rootKey));
}

std::vector<XObject*> SimulationWorld::EnumerateSlotSubtree(XObject* root, Base::HashSet<std::int16_t>& activePath) {
    std::vector<XObject*> found;
    if (!activePath.Add(root->Id)) return found;
    std::unordered_set<std::int16_t> visited{root->Id};
    std::vector<std::pair<XObject*, std::size_t>> stack{{root, 0}};
    found.push_back(root);
    while (!stack.empty()) {
        auto [node, nextSlot] = stack.back();
        stack.pop_back();
        bool descended = false;
        while (nextSlot < node->Slots.size()) {
            auto* child = ObjectTableEntry(node->Slots[nextSlot++]);
            if (!child) continue;
            if (!visited.insert(child->Id).second || !activePath.Add(child->Id)) continue;
            stack.emplace_back(node, nextSlot);
            stack.emplace_back(child, 0);
            descended = true;
            found.push_back(child);
            break;
        }
        if (!descended) activePath.Remove(node->Id);
    }
    activePath.Remove(root->Id);
    return found;
}

bool SimulationWorld::BurnSourceOnLot(XObject* source) {
    if (!source) throw Base::ArgumentNullException("source");
    const auto tileX = static_cast<std::int8_t>(source->Position.X >> 4);
    const auto tileY = static_cast<std::int8_t>(source->Position.Y >> 4);
    return IsInsideLotTile(tileX, tileY);
}

bool SimulationWorld::TryBurnTile(int tileX, int tileY, std::int16_t height, bool strictFlags, TreeStack* checkStack) {
    return TryBurnTile(ObjectPosition{tileX * 16 + 8, tileY * 16 + 8, height}, strictFlags, checkStack);
}

bool SimulationWorld::TryBurnTile(ObjectPosition position, bool strictFlags, TreeStack* checkStack) {
    const auto tileX = static_cast<std::int8_t>(position.X >> 4);
    const auto tileY = static_cast<std::int8_t>(position.Y >> 4);
    if (!IsInsideLotTile(tileX, tileY) || position.Height < 1 || position.Height > MaxIndexedLevel) return false;

    XObject* seed = nullptr;
    for (auto* item : ObjectsAtTile(tileX, tileY, position.Height)) {
        if ((Word(item, ObjectData::FlagField2) & 0x0020) != 0) seed = item;
        if ((Word(item, ObjectData::Flags) & 0x0800) != 0 ||
            (item->TypeRecord && item->TypeRecord->Key == BurnPrimitive::FireType))
            return false;
    }
    if (!seed) return TryCreateBurnFire(position, checkStack);

    std::vector<XObject*> burnable{seed};
    std::unordered_set<std::int16_t> burnableIds{seed->Id};
    const auto addUnique = [&](XObject* item) {
        if (burnableIds.insert(item->Id).second) burnable.push_back(item);
    };
    const auto overlapsCell = [](XObject* item, const FootprintBounds& bounds, int cellX, int cellY) {
        const int expansion = dynamic_cast<XPerson*>(item) ? 2 : 0;
        const int minX = bounds.MinX - expansion;
        const int maxX = bounds.MaxX + expansion;
        const int minY = bounds.MinY - expansion;
        const int maxY = bounds.MaxY + expansion;
        const int cellMinX = cellX * 16;
        const int cellMaxX = cellMinX + 16;
        const int cellMinY = cellY * 16;
        const int cellMaxY = cellMinY + 16;
        return minX < cellMaxX && cellMinX < maxX && minY < cellMaxY && cellMinY < maxY;
    };

    static constexpr std::pair<int, int> neighbors[] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0},
                                                        {1, 0},   {-1, 1}, {0, 1},  {1, 1}};
    for (std::size_t cursor = 0; cursor < burnable.size(); cursor++) {
        auto* candidate = burnable[cursor];
        if ((IsMultiTileClass(candidate) || candidate->MultiTileMasterId != 0 || candidate->MultiTileNextId != 0) &&
            (Word(candidate, ObjectData::FlagField2) & 0x0020) != 0 && !HasFunction(candidate, 8)) {
            for (auto* member : MultiTileMembers(candidate)) addUnique(member);
        }

        const auto candidateX = static_cast<std::int8_t>(candidate->Position.X >> 4);
        const auto candidateY = static_cast<std::int8_t>(candidate->Position.Y >> 4);
        for (auto* sameTile : ObjectsAtTile(candidateX, candidateY, candidate->Position.Height))
            if ((Word(sameTile, ObjectData::FlagField2) & 0x0020) != 0) addUnique(sameTile);

        for (const auto& [dx, dy] : neighbors) {
            for (auto* adjacent : ObjectsAtTile(candidateX + dx, candidateY + dy, candidate->Position.Height)) {
                const auto adjacentBounds = adjacent->FootprintBoundsDirection == (*adjacent)[ObjectData::Direction]
                                                ? adjacent->FootprintBounds
                                                : PlacementFootprintBounds(adjacent, adjacent->Position);
                if (overlapsCell(adjacent, adjacentBounds, candidateX, candidateY)) addUnique(adjacent);
            }
        }
    }

    for (auto* item : burnable) {
        const auto flags = Word(item, ObjectData::Flags);
        if ((flags & 0x0800) != 0 || (strictFlags && ((flags & 0x0020) != 0 || item->Data.at(62) > 0))) return false;
    }

    for (auto* item : burnable) {
        auto* person = dynamic_cast<XPerson*>(item);
        if (!person) continue;
        const auto pos = person->Position;
        ResetPersonForChangedCode(person);
        const ObjectPosition snappedPosition{(pos.X & ~0x7) | 8, (pos.Y & ~0xf) | 8, pos.Height};
        std::shared_ptr<TreeStack> transient;
        if (!checkStack) transient = TreeRunner::CreateTransientStack(*this, person);
        PlaceObject(person, snappedPosition, checkStack ? checkStack : transient.get());
        RefreshPersonPlacementCallbacksAfterMovement(person);
    }

    bool placed = false;
    for (auto* item : burnable) {
        const auto objectTileX = static_cast<std::int8_t>(item->Position.X >> 4);
        const auto objectTileY = static_cast<std::int8_t>(item->Position.Y >> 4);
        const auto there = ObjectsAtTile(objectTileX, objectTileY, item->Position.Height);
        if (std::ranges::any_of(there, [](XObject* occupant) {
                return occupant->TypeRecord && occupant->TypeRecord->Key == BurnPrimitive::FireType;
            }))
            continue;
        const ObjectPosition firePosition{(item->Position.X & ~0x7) | 8, (item->Position.Y & ~0xf) | 8,
                                          item->Position.Height};
        placed |= TryCreateBurnFire(firePosition, checkStack);
    }
    return placed;
}

bool SimulationWorld::TryCreateBurnFire(ObjectPosition position, TreeStack* checkStack) {
    XObject* fire = ObjectFactory ? ObjectFactory(BurnPrimitive::FireType) : nullptr;
    if (!fire) return false;
    AddObject(fire);
    InitializeCreatedObject(fire);
    std::shared_ptr<TreeStack> transient;
    if (!checkStack) transient = TreeRunner::CreateTransientStack(*this, fire);
    auto* effectiveStack = checkStack ? checkStack : transient.get();
    if (!CanPlaceCreatedObject(fire, position, nullptr, effectiveStack)) {
        Remove(fire->Id);
        return false;
    }
    PlaceObject(fire, position, effectiveStack);
    return true;
}

void SimulationWorld::BeginObjectRemoval(XObject* item, int argument) {
    if (!item) throw Base::ArgumentNullException("item");
    if (argument != 0 && argument != 1)
        throw Base::ArgumentOutOfRangeException(
            "The source +0x50 callback paths use arguments 0 or 1. (Parameter 'argument')");

    if (item->RuntimeClass == Formats::ObjectClass::Portal) {
        for (auto* member : MultiTileMembers(item)) RefreshPortalWallStyleOverlay(member, true);
        for (auto* routeOwner : WalkOrder) routeOwner->ResetAllocatedPortalRouteCosts();
    }

    if (HasDefinition(item, Formats::ObjdField::MasterId) && Objd(item, Formats::ObjdField::MasterId) == 0)
        RunFunctionToCompletion(item, 10);

    if ((Word(item, ObjectData::FlagField2) & 0x0400) != 0) DispatchNotice(0xf2, item->ClockManagerIndex);
    SetBuildModeType6PlacementFlag(item, item->Position, false);
    const auto oldPosition = item->Position;
    const auto oldDirection = (*item)[ObjectData::Direction];
    auto* oldContainer = ResolveParentContainer(item);
    UnplaceObjectFromGridOrSlot(item);
    SetObjectPosition(item, ObjectPosition{-16, -16, 1});
    if (HasFunction(item, 0x1a)) {
        const auto oldOffset = LotGeometry::FootprintOffset(oldDirection);
        UpdateAdjacentChairFlag((oldPosition.X >> 4) + (oldOffset.first >> 4),
                                (oldPosition.Y >> 4) + (oldOffset.second >> 4), oldPosition.Height);
    }
    item->RemovalCallbackWord14 = -1;
    item->Data.at(2) = 0;
    item->Data.at(8) = static_cast<std::int16_t>(item->Data.at(8) & 0xfeff);
    if (oldContainer) RunFunctionToCompletion(oldContainer, 9);
    DisplayRefreshRequested = true;
    if (argument != 0) RefreshInteractionAfterObjectRemoval(item);
}

void SimulationWorld::RefreshInteractionAfterObjectRemoval(XObject* removed) {
    if (!InteractionRefreshManagerEnabled) return;
    if (ActiveInteractionRefreshTarget == removed) InteractionContextsInvalidated = true;

    XObject* target = removed;
    if (removed->TypeRecord && removed->TypeRecord->ObjectType == XPerson::PersonType) {
        const std::int16_t occupantKey = removed->FootprintSlots.size() >= 2
                                             ? removed->FootprintSlots[1]->OccupantObjectId
                                             : std::int16_t{0};
        target = nullptr;
        if (occupantKey > 0) {
            target = ObjectTableEntry(occupantKey);
            if (!target) target = ObjectById(occupantKey);
        }
    }
    if (!target) return;

    if (InteractionRefreshTypeKey == static_cast<int>(0xe9337020u)) {
        const auto found = std::ranges::find(InteractionRefreshPendingObjects, target);
        if (found != InteractionRefreshPendingObjects.end()) {
            InteractionRefreshDeferredObjects.push_back(*found);
            InteractionRefreshPendingObjects.erase(found);
        }
    } else if (InteractionRefreshTypeKey != 0x0baa71c5 && InteractionRefreshTypeKey != 0x2f726fff) {
        return;
    }

    BeginObjectRemoval(target, 0);
}

void SimulationWorld::DetachMultiTilePart(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    auto* firstPart = item->MultiTileNextId == 0 ? nullptr : ObjectById(item->MultiTileNextId);
    if (item->MultiTileMasterId == 0) {
        auto* current = item;
        std::unordered_set<std::int16_t> visited;
        while (current && visited.insert(current->Id).second) {
            const auto nextId = current->MultiTileNextId;
            current->MultiTileMasterId = firstPart ? firstPart->Id : std::int16_t{0};
            current = nextId == 0 ? nullptr : ObjectById(nextId);
        }
        if (firstPart) firstPart->MultiTileMasterId = 0;
    } else {
        auto* previous = ObjectById(item->MultiTileMasterId);
        std::unordered_set<std::int16_t> visited;
        while (previous && visited.insert(previous->Id).second) {
            auto* next = previous->MultiTileNextId == 0 ? nullptr : ObjectById(previous->MultiTileNextId);
            if (next == item) {
                previous->MultiTileNextId = item->MultiTileNextId;
                break;
            }
            previous = next;
        }
    }

    item->MultiTileMasterId = 0;
    item->MultiTileNextId = 0;
}

SimulationWorld::ResetObjectSnapshot SimulationWorld::CaptureResetObjectSnapshot(XObject* item) {
    const auto previousPosition = item->Position;
    auto preservedData = PreservedInitializerData(item);
    auto* anchor = item;
    for (int visited = 0; visited < 64 && (*anchor)[ObjectData::SlotHierNumber] == 0; visited++) {
        auto* above = ObjectTableEntry((*anchor)[ObjectData::ParentId]);
        if (!above || above == anchor) break;
        anchor = above;
    }
    const auto parentKey = (*anchor)[ObjectData::ParentId];
    const auto parentSlot = (*anchor)[ObjectData::SlotHierNumber];
    auto* parent = ObjectTableEntry(parentKey);
    const bool validPriorTile = previousPosition.Height >= 1 && previousPosition.Height <= MaxIndexedLevel + 1 &&
                                IsInsideLotTile(previousPosition.X >> 4, previousPosition.Y >> 4);
    auto* directParent = ObjectTableEntry((*item)[ObjectData::ParentId]);
    const auto directSlot = (*item)[ObjectData::SlotHierNumber];
    const bool restoreParentSlot =
        parent && parentSlot >= 0 && parentSlot < static_cast<int>(parent->Slots.size());
    return ResetObjectSnapshot{item,   previousPosition,  std::move(preservedData), parent,
                               parentSlot, restoreParentSlot, validPriorTile,      directParent,
                               directSlot};
}

void SimulationWorld::DetachAndInitializeResetObject(const ResetObjectSnapshot& snapshot) {
    auto* item = snapshot.Item;
    BeginObjectRemoval(item, 1);

    if (auto* direct = snapshot.DirectParent;
        direct && snapshot.DirectSlot >= 0 && snapshot.DirectSlot < static_cast<int>(direct->Slots.size())) {
        if (direct->Slots[snapshot.DirectSlot] == item->ClockManagerIndex) direct->Slots[snapshot.DirectSlot] = 0;
        if (snapshot.DirectSlot > 0 && snapshot.DirectSlot - 1 < static_cast<int>(direct->FootprintSlots.size()) &&
            direct->FootprintSlots[snapshot.DirectSlot - 1]->OccupantObjectId == item->ClockManagerIndex)
            direct->FootprintSlots[snapshot.DirectSlot - 1]->OccupantObjectId = 0;
    }

    InitializeObjectData(item, snapshot.PreservedData);

    if (snapshot.RestoreParentSlot && snapshot.Parent) {
        auto* parent = snapshot.Parent;
        const int parentSlot = snapshot.ParentSlot;
        const std::int16_t existingSlotKey =
            parentSlot > 0 && parentSlot - 1 < static_cast<int>(parent->FootprintSlots.size())
                ? parent->FootprintSlots[parentSlot - 1]->OccupantObjectId
                : parent->Slots.at(parentSlot);
        XObject* displacedPeer = existingSlotKey > 0 && existingSlotKey != item->ClockManagerIndex
                                     ? ObjectTableEntry(existingSlotKey)
                                     : nullptr;
        if (displacedPeer && (displacedPeer == item || IsInSlotSubtree(item, displacedPeer) ||
                              IsInSlotSubtree(displacedPeer, item)))
            displacedPeer = nullptr;
        if (displacedPeer) DetachDirectPlacementLink(displacedPeer);
        parent->Slots.at(parentSlot) = item->ClockManagerIndex;
        if (parentSlot > 0 && parentSlot - 1 < static_cast<int>(parent->FootprintSlots.size()))
            parent->FootprintSlots[parentSlot - 1]->OccupantObjectId = item->ClockManagerIndex;
        (*item)[ObjectData::ParentId] = parent->ClockManagerIndex;
        (*item)[ObjectData::ContainerId] = parent->ClockManagerIndex;
        (*item)[ObjectData::SlotNumber] = snapshot.ParentSlot;
        (*item)[ObjectData::SlotHierNumber] = snapshot.ParentSlot;
        if (displacedPeer && item->ClockManagerIndex > 0) {
            if (item->Slots.empty()) item->Slots.push_back(0);
            item->Slots[0] = displacedPeer->ClockManagerIndex;
            (*displacedPeer)[ObjectData::ParentId] = item->ClockManagerIndex;
            (*displacedPeer)[ObjectData::SlotHierNumber] = 0;
        }
    }
}

void SimulationWorld::ResetObjectAfterScriptError(XObject* item, TreeStack* activeStack) {
    std::shared_ptr<TreeStack> transient;
    const auto stackFor = [&](XObject* target) -> TreeStack* {
        if (activeStack) return activeStack;
        transient = TreeRunner::CreateTransientStack(*this, target);
        return transient.get();
    };
    const auto placeBack = [this](XObject* target, const ResetObjectSnapshot& snapshot, TreeStack* stack) {
        PlaceObject(target, snapshot.PreviousPosition, stack, snapshot.RestoreParentSlot ? snapshot.Parent : nullptr,
                    snapshot.RestoreParentSlot ? snapshot.ParentSlot : std::int16_t{0});
    };
    if (item->MultiTileMasterId != 0 || item->MultiTileNextId != 0) {
        XObject* lead = item->MultiTileMasterId != 0 ? ObjectById(item->MultiTileMasterId) : nullptr;
        if (!lead) lead = item;
        const auto group = MultiTileMembers(lead);
        if (group.size() > 1) {
            // Matches Sims.exe cXMTObject::Reset (004231a8.c): unplace/initialize all parts,
            // run init (function 0) on every part, and re-place the group so cross-part
            // placement callbacks (e.g. stair BHAV 4122) see initialized sibling Attributes.
            std::vector<ResetObjectSnapshot> snapshots;
            snapshots.reserve(group.size());
            for (auto* member : group) {
                if (auto* resettingMember = dynamic_cast<XPerson*>(member)) {
                    InteractionLifecycle.FinalizeActor(resettingMember);
                    ResetPersonAnimatorForChangedCode(resettingMember);
                } else {
                    InteractionLifecycle.FinalizeRink(member);
                }
                snapshots.push_back(CaptureResetObjectSnapshot(member));
            }
            for (const auto& snapshot : snapshots) {
                SavedExecutionStacks.Remove(snapshot.Item->Id);
                DetachAndInitializeResetObject(snapshot);
            }
            for (const auto& snapshot : snapshots) FinishObjectInitializer(snapshot.Item, true, true);

            const auto& leadSnapshot = snapshots[0];
            if (IsMultiTileClass(lead)) {
                if (leadSnapshot.RestoreParentSlot || leadSnapshot.ValidPriorTile)
                    placeBack(lead, leadSnapshot, stackFor(lead));
            } else {
                for (const auto& snapshot : snapshots)
                    if (snapshot.RestoreParentSlot || snapshot.ValidPriorTile)
                        placeBack(snapshot.Item, snapshot, stackFor(snapshot.Item));
            }
            for (auto* member : group) StopObjectSounds(member->Id);
            return;
        }
    }

    if (auto* resettingPerson = dynamic_cast<XPerson*>(item)) {
        InteractionLifecycle.FinalizeActor(resettingPerson);
        ResetPersonAnimatorForChangedCode(resettingPerson);
    } else {
        InteractionLifecycle.FinalizeRink(item);
    }
    const auto singleSnapshot = CaptureResetObjectSnapshot(item);
    DetachAndInitializeResetObject(singleSnapshot);
    // Runs init (function 0) and the initial tick only for lead/single objects (cXObject::Reset 00431c90.c:70).
    FinishObjectInitializer(item, true, false);

    if (singleSnapshot.RestoreParentSlot || singleSnapshot.ValidPriorTile)
        placeBack(item, singleSnapshot, activeStack);
    StopObjectSounds(item->Id);
}

Base::Dictionary<ObjectData, std::int16_t> SimulationWorld::PreservedInitializerData(XObject* item) {
    Base::Dictionary<ObjectData, std::int16_t> data;
    for (const auto field :
         {ObjectData::Direction, ObjectData::BirthMinute, ObjectData::BirthHour, ObjectData::Room,
          ObjectData::CurrentValue, ObjectData::BirthYear, ObjectData::BirthMonth, ObjectData::BirthDay,
          ObjectData::SlotCount})
        data.Add(field, (*item)[field]);
    return data;
}

void SimulationWorld::InitializeObjectData(XObject* item,
                                           const Base::Dictionary<ObjectData, std::int16_t>& preservedData) {
    std::ranges::fill(item->Data, std::int16_t{0});
    (*item)[ObjectData::ObjectId] = item->ClockManagerIndex;
    (*item)[ObjectData::ObjectVersion] = item->TypeRecord ? item->TypeRecord->ObjectVersion : std::int16_t{0};
    for (const auto& [field, value] : preservedData)
        (*item)[field] = field == ObjectData::Direction ? static_cast<std::int16_t>(value & 7) : value;
    if (const auto currentDate = CurrentDate()) RecomputeObjectAge(item, *currentDate);
    (*item)[ObjectData::SlotHierNumber] = -1;
    std::ranges::fill(item->Attributes, std::int16_t{0});
    std::ranges::fill(item->Temporaries, std::int16_t{0});
    item->SavedStack.clear();
    item->SavedStackSize = 0;

    RunObjectResetInitializer(item);
}

void SimulationWorld::FinishObjectInitializer(XObject* item, bool runTick, bool finishMultiTileMember,
                                              XObject* autonomyRoot) {
    if (item->ClockManagerIndex > 0) ClockManager.SetWaitTicksAt(item->ClockManagerIndex, -1);
    if (!HasDefinition(item, Formats::ObjdField::MasterId) ||
        (Objd(item, Formats::ObjdField::MasterId) != 0 && !finishMultiTileMember))
        return;
    {
        struct Restore {
            SimulationWorld& World;
            ExecutionLocationState CallerLocation;
            ~Restore() { World.RestoreExecutionLocation(CallerLocation); }
        } restore{*this, CaptureExecutionLocation()};

        const auto initTree = FunctionTreeId(item, 0);
        if (initTree != 0 && item->TypeRecord && item->TypeRecord->BehaviorScope)
            TreeRunner::RunWithParameters(*this, item, item->TypeRecord->BehaviorScope, initTree, 0, {});
        if (runTick && SavedExecutionStacks.ContainsKey(item->Id)) TreeRunner::RunRestoredObjectStack(*this, item);
    }
    if (item->ClockManagerIndex <= 0 || item != ObjectById(item->Id)) return;
    ClockManager.SetFlag(item->ClockManagerIndex, 1, (*item)[ObjectData::SimulateOnPause] != 0);
    auto* root = autonomyRoot ? autonomyRoot : InteractionMenus::Target(*this, item);
    InitializeAutonomyCandidate(item, root, root->TypeRecord ? root->TypeRecord->Interactions.get() : nullptr);
}

void SimulationWorld::InitializeCreatedObject(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    if (item != ObjectById(item->Id))
        throw Base::InvalidOperationException("Object " + std::to_string(item->Id) +
                                              " is not registered in this simulation world.");
    PrepareCreatedObject(item);
    InitializeObjectData(item, PreservedInitializerData(item));
    FinishObjectInitializer(item, true);
    if (HasDefinition(item, Formats::ObjdField::Price))
        (*item)[ObjectData::CurrentValue] = static_cast<std::int16_t>(Objd(item, Formats::ObjdField::Price));
    item->Flags |= 0x80u;
    ClockManager.SetTickEnabled(item, true);
    DispatchNotice(0xe2, item->ClockManagerIndex);
}

std::shared_ptr<NeighborState> SimulationWorld::BindPersonToNeighborRecord(XPerson* person) {
    if (!person) throw Base::ArgumentNullException("person");
    if (person != ObjectById(person->Id))
        throw Base::InvalidOperationException("Person " + std::to_string(person->Id) +
                                              " is not registered in this simulation world.");
    std::optional<int> typeKey;
    if (person->TypeRecord) typeKey = person->TypeRecord->Key;
    std::shared_ptr<NeighborState> neighbor;
    if (typeKey) {
        for (const auto& [id, item] : Neighbors) {
            if (item->TypeRecordKey != *typeKey) continue;
            neighbor = item;
            break;
        }
    }
    if (!neighbor && typeKey) {
        neighbor = AddCreatedPersonNeighbor(person, *typeKey);
        (*person)[PersonData::NeighborId] = neighbor->Id;
        SyncPersonScopeWithNeighborInventory(person, neighbor->Id);
        return neighbor;
    }
    if (neighbor) {
        (*person)[PersonData::NeighborId] = neighbor->Id;
        SyncPersonScopeWithNeighborInventory(person, neighbor->Id);
        const int version = neighbor->PersonRecordVersion;
        if (version > 0) {
            static constexpr std::pair<int, int> versionedFields[] = {  // (Field, MinVersion)
                {2, 1},     {3, 1},     {4, 1},     {5, 1},     {6, 1},     {7, 1},     {9, 1},     {10, 1},
                {0x0b, 1},  {0x0c, 1},  {0x10, 1},  {0x14, 1},  {0x0f, 1},  {0x1a, 1},  {0x11, 1},  {0x12, 1},
                {0x2e, 1},  {0x2f, 1},  {0x30, 1},  {0x31, 1},  {0x32, 1},  {0x33, 1},  {0x34, 1},  {0x35, 1},
                {0x0d, 1},  {0x0e, 1},  {0x3a, 1},  {0x3c, 1},  {0x3d, 1},  {0x38, 2},  {0x39, 2},  {0x3f, 2},
                {0x41, 3},  {0x43, 4},  {0x44, 4},  {0x45, 5},  {0x46, 1},  {0x4a, 6},  {0x36, 7},  {0x37, 7},
                {0x4b, 7},  {0x4c, 7},  {0x50, 8},  {0x51, 8},  {0x52, 9},  {0x53, 10}, {0x54, 10}, {0x55, 10},
                {0x56, 10},
            };
            for (const auto& [field, minVersion] : versionedFields)
                if (version >= minVersion && field != static_cast<int>(PersonData::FamilyNumber))
                    person->PersonData.at(field) = neighbor->PersonData.at(field);
            if (FanSeasons) {
                for (const int field : FanRainwearPersonRecordFields)
                    if (field < static_cast<int>(neighbor->PersonData.size()) &&
                        field < static_cast<int>(person->PersonData.size()))
                        person->PersonData[field] = neighbor->PersonData[field];
            }
        }
        // Preserves the saved family number on unpersisted catalog or tutorial Sims.
        const auto familyNumber = static_cast<std::size_t>(PersonData::FamilyNumber);
        if (version > 0 || neighbor->PersonData.at(familyNumber) != 0)
            (*person)[PersonData::FamilyNumber] = neighbor->PersonData.at(familyNumber);
    }
    return neighbor;
}

void SimulationWorld::SyncPersonScopeWithNeighborInventory(XPerson* person, std::int16_t neighborId) {
    if (neighborId <= 0) return;
    const auto inventory = NeighborInventory(neighborId);
    const InteractionScopeTable::Resolver resolve = [this, neighborId] { return NeighborInventory(neighborId); };
    const auto key = person->InteractionScopeKey5CA;
    if (const auto* found = InteractionScopes.Find(key)) {
        const auto existing = *found;
        if (existing->IsBackedBy(*inventory)) return;
        for (std::int16_t i = 0; i < existing->Count(); i++) {
            InteractionScopeEntry entry;
            if (existing->TryGet(i, entry))
                inventory->Add(entry.Value, entry.Mode, static_cast<std::int16_t>(entry.Result));
        }
        if (existing->Count() > 0) inventory->MarkChanged();
        if (!existing->TryBindResolver(resolve)) {
            auto backed = std::make_shared<InteractionScopeTable>(resolve);
            backed->AvatarObjects.insert(backed->AvatarObjects.end(), existing->AvatarObjects.begin(),
                                         existing->AvatarObjects.end());
            InteractionScopes.Set(key, backed);
        }
    } else {
        InteractionScopes.Set(key, std::make_shared<InteractionScopeTable>(resolve));
    }
}

void SimulationWorld::InitializeCreatedPerson(XPerson* person) {
    const auto neighbor = BindPersonToNeighborRecord(person);
    if (neighbor) {
        for (const auto& [otherId, values] : neighbor->Relationships.Snapshot()) {
            const auto targetId = CheckedShort(otherId);
            person->Relationships.Resize(targetId, static_cast<int>(values.size()));
            for (std::size_t index = 0; index < values.size(); index++)
                person->Relationships.Set(targetId, static_cast<int>(index), values[index]);
        }
    }

    bool unset = true;
    for (int field = 0x2e; field < 0x2e + 8; field++) unset = unset && person->PersonData.at(field) <= 10;
    if (unset) RandomizeCreatedPersonInterests(person);
}

void SimulationWorld::ArriveCreatedPerson(XPerson* person) {
    if (!person) throw Base::ArgumentNullException("person");
    if (person != ObjectById(person->Id) || (*person)[PersonData::PersonType] == 0) return;
    const auto table = ScopeOfType(person);
    const auto* scope = dynamic_cast<const Content::BehaviorScope*>(table.get());
    if (!scope) return;
    const auto tree = scope->FindNamedTree("init visitor");
    if (tree == 0) return;
    TreeRunner::RunWithParameters(*this, person, table, tree, person->ClockManagerIndex, {});
}

std::shared_ptr<NeighborState> SimulationWorld::AddCreatedPersonNeighbor(XPerson* person, int typeKey) {
    constexpr const char* unknownTail =
        "Cannot allocate a neighbor id because the loaded neighborhood roster has an unknown tail.";
    const auto empty = std::ranges::find(NeighborWalkOrder, nullptr);
    int slot = empty == NeighborWalkOrder.end() ? -1 : static_cast<int>(empty - NeighborWalkOrder.begin());
    if (!NeighborRosterComplete && (slot < 0 || slot >= CompleteNeighborSlotPrefix))
        throw Base::InvalidOperationException(unknownTail);
    if (slot < 0) {
        slot = static_cast<int>(NeighborWalkOrder.size());
        NeighborWalkOrder.push_back(nullptr);
    }
    auto id = CheckedShort(slot + 1);
    while (Neighbors.ContainsKey(id)) {
        if (!NeighborRosterComplete) throw Base::InvalidOperationException(unknownTail);
        slot = static_cast<int>(NeighborWalkOrder.size());
        NeighborWalkOrder.push_back(nullptr);
        id = CheckedShort(slot + 1);
    }
    auto neighbor = std::make_shared<NeighborState>(id, person->Definition);
    neighbor->TypeRecordKey = typeKey;
    const auto entry = ObjectRegistry ? ObjectRegistry->Find(static_cast<std::uint32_t>(typeKey)) : nullptr;
    neighbor->FriendEligibilityObjectFlagsB4 = entry && entry->Scan != Content::ObjectScan::People ? 0u : 4u;
    ClearRemovedNeighbor(id);
    Neighbors.Add(id, neighbor);
    NeighborWalkOrder[slot] = neighbor;
    return neighbor;
}

void SimulationWorld::RandomizeCreatedPersonInterests(XPerson* person) {
    const auto randomize = [this, person](std::initializer_list<int> fields, std::array<int, 3> remaining) {
        for (const int field : fields) {
            int category;
            do
                category = static_cast<int>(NextRandom() % 3);
            while (remaining[category] == 0);
            remaining[category]--;
            int value;
            if (category == 0)
                value = static_cast<int>(NextRandom() & 3);
            else if (category == 1)
                value = static_cast<int>(NextRandom() % 3) + 4;
            else
                value = static_cast<int>(NextRandom() & 3) + 7;
            person->PersonData.at(field) = static_cast<std::int16_t>(value * 100);
        }
    };
    randomize({0x2e, 0x2f, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37}, {4, 3, 3});
    randomize({0x0d, 0x0e, 0x10, 0x14, 0x1a}, {1, 2, 2});
}

void SimulationWorld::InitializeCreatedObjectGroup(const std::vector<XObject*>& group) {
    if (group.empty())
        throw Base::ArgumentException(
            "A created multi-tile group must include at least one member. (Parameter 'group')");
    auto* root = group[0];
    for (std::size_t index = 0; index < group.size(); index++) {
        auto* member = group[index];
        if (member != ObjectById(member->Id))
            throw Base::InvalidOperationException("Object " + std::to_string(member->Id) +
                                                  " is not registered in this simulation world.");
        if (index == 0) {
            if (member->MultiTileMasterId != 0)
                throw Base::InvalidOperationException("A created multi-tile group root cannot name another master.");
        } else if (member->MultiTileMasterId != root->Id) {
            throw Base::InvalidOperationException("Multi-tile member " + std::to_string(member->Id) +
                                                  " does not name root " + std::to_string(root->Id) + ".");
        }
        const std::int16_t expectedNext = index + 1 < group.size() ? group[index + 1]->Id : std::int16_t{0};
        if (member->MultiTileNextId != expectedNext)
            throw Base::InvalidOperationException("Multi-tile member " + std::to_string(member->Id) +
                                                  " has an incomplete group link.");
    }

    for (auto* member : group) {
        PrepareCreatedObject(member);
        if ((*member)[ObjectData::CurrentValue] == 0 && HasDefinition(member, Formats::ObjdField::Price))
            (*member)[ObjectData::CurrentValue] = static_cast<std::int16_t>(Objd(member, Formats::ObjdField::Price));
    }
    for (auto* member : group) InitializeObjectData(member, PreservedInitializerData(member));

    for (auto* member : group) FinishObjectInitializer(member, true);
    RefreshMultiTileOffsetsAfterRotation(root);

    for (auto* member : group) {
        FinishObjectInitializer(member, true, true);
        member->Flags |= 0x80u;
        ClockManager.SetTickEnabled(member, true);
    }
    DispatchNotice(0xe2, root->ClockManagerIndex);
}

void SimulationWorld::PrepareCreatedObject(XObject* item) {
    UnplaceObjectFromGridOrSlot(item);
    SetObjectPosition(item, ObjectPosition{-16, -16, item->Position.Height});
    (*item)[ObjectData::SlotNumber] = -1;
    (*item)[ObjectData::SlotHierNumber] = -1;
    (*item)[ObjectData::SlotCount] = CheckedShort(
        item->FootprintSlots.empty() && HasDefinition(item, Formats::ObjdField::SlotsId) &&
                Objd(item, Formats::ObjdField::SlotsId) == 0
            ? -1
            : static_cast<int>(item->FootprintSlots.size()));
    std::ranges::fill(item->Attributes, std::int16_t{0});
    if (const auto date = CurrentDate()) {
        (*item)[ObjectData::BirthYear] = date->Year;
        (*item)[ObjectData::BirthMonth] = date->Month;
        (*item)[ObjectData::BirthDay] = date->Day;
    }
    (*item)[ObjectData::BirthHour] = CheckedShort(Clock.Hour);
    (*item)[ObjectData::BirthMinute] = CheckedShort(Clock.Minute);
}

bool SimulationWorld::CanPickUpObject(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    LastPlacementFailureCode = 0;
    LastPlacementBlockingObjectId = 0;
    if (MoveObjects()) return true;
    std::unordered_set<std::int16_t> visited;
    const std::function<bool(XObject*)> canPickUpTree = [&](XObject* root) {
        const auto members = MultiTileMembers(root);
        auto* lead = members.at(0);
        for (auto* member : members) {
            if (!visited.insert(member->Id).second) continue;
            if (IsPersonObject(member) || member != ObjectById(member->Id)) return false;
            if (((*member)[ObjectData::MovementFlags] & 2) == 0) {
                LastPlacementFailureCode = 0x25;
                return false;
            }
            if ((*member)[ObjectData::UseCount] >= 1 || ((*member)[ObjectData::Flags] & 0x20) != 0) {
                LastPlacementFailureCode = 0x26;
                return false;
            }
            if (member == lead) {
                const int tileX = member->Position.X >> 4;
                const int tileY = member->Position.Y >> 4;
                if (tileX >= 0 && tileY >= 0 && tileX < LotGeometry::LotDimension &&
                    tileY < LotGeometry::LotDimension &&
                    ((LotTileFlags && !LotTileFlags->InsideLot(tileX, tileY)) ||
                     (BuildModeType6PlacementFlagsAt(tileX, tileY, 1) & 0x20) != 0)) {
                    LastPlacementFailureCode = 0x27;
                    return false;
                }
            }
            for (auto* child : EnumerateContainedSlotChildren(member))
                if (!canPickUpTree(child)) return false;
        }
        return true;
    };
    return canPickUpTree(item);
}

bool SimulationWorld::MoveObject(XObject* item, ObjectPosition destination, std::int16_t direction) {
    if (!CanPickUpObject(item)) throw Base::InvalidOperationException("Object cannot be moved");
    const auto members = MultiTileMembers(item);
    if (members.size() > 1) {
        Base::Dictionary<XObject*, EditorFacing> original;
        for (auto* member : members)
            original.Add(member, EditorFacing{(*member)[ObjectData::Direction], member->SavedMultiTileState});
        std::uint8_t directionFlag;
        switch (direction) {
            case 0: directionFlag = 1; break;
            case 2: directionFlag = 4; break;
            case 4: directionFlag = 16; break;
            case 6: directionFlag = 64; break;
            default:
                throw Base::ArgumentOutOfRangeException("Direction must be 0, 2, 4 or 6. (Parameter 'direction')");
        }
        bool placed = false;
        struct Restore {
            SimulationWorld& World;
            const Base::Dictionary<XObject*, EditorFacing>& Original;
            const bool& Placed;
            ~Restore() {
                if (!Placed) World.RestoreEditorFacing(Original);
            }
        } restore{*this, original, placed};

        const auto checkStack = TreeRunner::CreateTransientStack(*this, item);
        ApplyEditorFacing(item, members, directionFlag);
        if (!CanPlaceObject(item, destination, checkStack.get())) return false;
        for (auto* member : members) RunFunctionToCompletion(member, 10);
        const auto cursorGroup = MultiTilePlacementCursorGroup::Create(item, members);
        PlaceObject(item, destination, checkStack.get(), nullptr, 0, cursorGroup.get());
        RunEditorUserPlacementCallbacks(members);
        WakeSimulateOnPauseObjects();
        placed = true;
        return true;
    }
    const auto origin = item->Position;
    const auto originalDirection = (*item)[ObjectData::Direction];
    const int singleDelta = (direction - originalDirection + 8) & 7;
    BeginObjectRemoval(item, 1);
    (*item)[ObjectData::Direction] = direction;
    RotateContainedSlotChildren(item, singleDelta);
    if (CanPlaceObject(item, destination)) {
        PlaceObject(item, destination);
        RunEditorUserPlacementCallbacks(members);
        WakeSimulateOnPauseObjects();
        return true;
    }
    (*item)[ObjectData::Direction] = originalDirection;
    if (singleDelta != 0) RotateContainedSlotChildren(item, (8 - singleDelta) & 7);
    PlaceObject(item, origin);
    return false;
}

bool SimulationWorld::CanSellObject(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    if (MoveObjects()) return true;
    if (!CanPickUpObject(item)) return false;
    for (auto* member : MultiTileMembers(item)) {
        if (((*member)[ObjectData::MovementFlags] & 8) == 0) return false;
        if (!EnumerateContainedSlotChildren(member).empty()) return false;
    }
    return true;
}

std::int16_t SimulationWorld::ObjectSaleValue(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    const auto members = MultiTileMembers(item);
    auto* master = members.empty() ? item : members.front();
    const bool broken = std::ranges::any_of(members, [](XObject* member) {
                            return (*member)[ObjectData::RepairState] != 0;
                        }) ||
                        (*item)[ObjectData::RepairState] != 0;
    const auto value = (*master)[ObjectData::CurrentValue];
    return broken ? static_cast<std::int16_t>(value / 2) : value;
}

int SimulationWorld::SellObject(XObject* item) {
    if (!CanSellObject(item)) throw Base::InvalidOperationException("Object cannot be sold");
    const int refund = ObjectSaleValue(item);
    DemolishObject(item, true);
    return refund;
}

// BuildModeType: 4 = plants (0%), 1/2/3/5/6 = doors/windows/stairs/fireplaces/columns (80%), others = 100%.
int SimulationWorld::HandResaleValue(int baseSaleValue, int buildModeType) {
    switch (buildModeType) {
        case 4: return 0;
        case 1:
        case 2:
        case 3:
        case 5:
        case 6: return static_cast<int>(baseSaleValue * 0.8f + 0.5f);
        default: return baseSaleValue;
    }
}

bool SimulationWorld::IsInsideLotEdge(XObject* target) {
    if (!target) throw Base::ArgumentNullException("target");
    return TileInsideLotEdge(target);
}

void SimulationWorld::DemolishObject(XObject* item, bool runCleanup) {
    std::vector<XObject*> doomed;
    const std::function<void(XObject*)> collect = [&](XObject* root) {
        for (auto* member : MultiTileMembers(root)) {
            if (Has(doomed, member)) continue;
            doomed.push_back(member);
            for (auto* occupant : EnumerateContainedSlotChildren(member))
                if (!IsPersonObject(occupant)) collect(occupant);
        }
    };
    collect(item);
    const auto callerLocation = CaptureExecutionLocation();
    if (runCleanup)
        for (auto* member : doomed) {
            const auto tree = FunctionTreeId(member, 12);
            if (tree != 0 && member->TypeRecord && member->TypeRecord->BehaviorScope)
                TreeRunner::RunWithParameters(*this, member, member->TypeRecord->BehaviorScope, tree, 0, {});
        }
    RestoreExecutionLocation(callerLocation);
    for (auto* member : doomed) BeginObjectRemoval(member, 1);
    for (auto* member : doomed) KillObject(member->Id);
    WakeSimulateOnPauseObjects();
}

void SimulationWorld::RecomputeObjectAge(XObject* item, const SimulationDate& currentDate) {
    auto years = static_cast<std::int16_t>(currentDate.Year - (*item)[ObjectData::BirthYear]);
    auto months = static_cast<std::int16_t>(currentDate.Month - (*item)[ObjectData::BirthMonth]);
    if (currentDate.Day < (*item)[ObjectData::BirthDay]) months = static_cast<std::int16_t>(months - 1);
    if (months < 0) {
        months = static_cast<std::int16_t>(months + 12);
        years = static_cast<std::int16_t>(years - 1);
    }
    (*item)[ObjectData::SimAge] = years;
    (*item)[ObjectData::AgeInMonths] = static_cast<std::int16_t>(months + years * 12);
}

void SimulationWorld::DepreciateObjectForDay(XObject* item) {
    if (dynamic_cast<XPerson*>(item) || !HasDefinition(item, Formats::ObjdField::SelfDepreciating)) return;
    if (Objd(item, Formats::ObjdField::Type) == XPerson::PersonType) return;

    std::int16_t selfDepreciating = 0;
    std::int16_t price = 0;
    std::int16_t initial = 0;
    std::int16_t daily = 0;
    std::int16_t limit = 0;
    const auto field = [item](Formats::ObjdField which) { return item->Definition.at(static_cast<int>(which)); };
    const auto readOwn = [&] {
        selfDepreciating = field(Formats::ObjdField::SelfDepreciating);
        price = field(Formats::ObjdField::Price);
        initial = field(Formats::ObjdField::InitialDepreciation);
        daily = field(Formats::ObjdField::DailyDepreciation);
        limit = field(Formats::ObjdField::DepreciationLimit);
    };

    if (Objd(item, Formats::ObjdField::MasterId) != 0) {
        if (item->RuntimeClass && item->RuntimeClass != Formats::ObjectClass::MultiTileObject) return;
        XObject* lead = item->MultiTileMasterId == 0 ? item : ObjectById(item->MultiTileMasterId);
        if (!lead) lead = item;
        if (item != lead) return;

        Content::ObjectRegistry::Entry masterEntry;
        if (item->TypeRecord && item->TypeRecord->AlternativeTypeKey) {
            if (ObjectRegistry)
                masterEntry = ObjectRegistry->Find(static_cast<std::uint32_t>(*item->TypeRecord->AlternativeTypeKey));
        } else if (item->TypeRecord && ObjectRegistry) {
            if (const auto memberEntry = ObjectRegistry->Find(static_cast<std::uint32_t>(item->TypeRecord->Key)))
                masterEntry = ObjectRegistry->FindAlternativeType(*memberEntry);
        }
        if (masterEntry) {
            const auto read = [&](Formats::ObjdField which) {
                return static_cast<std::int16_t>(masterEntry->Definition[which]);
            };
            selfDepreciating = read(Formats::ObjdField::SelfDepreciating);
            price = read(Formats::ObjdField::Price);
            initial = read(Formats::ObjdField::InitialDepreciation);
            daily = read(Formats::ObjdField::DailyDepreciation);
            limit = read(Formats::ObjdField::DepreciationLimit);
        } else if (ObjectRegistry) {
            return;
        } else {
            readOwn();
            if (item->TypeRecord && item->TypeRecord->AlternativeObjectPrice)
                price = *item->TypeRecord->AlternativeObjectPrice;
        }
    } else {
        readOwn();
    }

    if (selfDepreciating != 0) return;
    if (price <= 0 && initial == 0 && daily == 0 && limit == 0) return;

    auto current = (*item)[ObjectData::CurrentValue];
    const auto delta = current == price && initial != 0 ? initial : daily;
    current = static_cast<std::int16_t>(current - delta);
    if (current < limit) current = limit;
    (*item)[ObjectData::CurrentValue] = current;
}

void SimulationWorld::ResetObjectsWithChangedCode() {
    std::unordered_set<std::int16_t> resetIds;
    const auto snapshot = WalkOrder;
    for (auto* item : snapshot) {
        if (item != ObjectById(item->Id) || resetIds.contains(item->Id)) continue;
        if (!dynamic_cast<XPerson*>(item) && (item->MultiTileMasterId != 0 || item->MultiTileNextId != 0)) {
            XObject* lead = item->MultiTileMasterId != 0 ? ObjectById(item->MultiTileMasterId) : nullptr;
            if (!lead) lead = item;
            const auto group = MultiTileMembers(lead);
            if (group.size() > 1 &&
                std::ranges::any_of(group, [](XObject* m) { return FunctionTreeId(m, 3) == 0; })) {
                const bool anyResetTarget = std::ranges::any_of(group, [this](XObject* member) {
                    const auto memberGuid =
                        static_cast<std::uint32_t>(member->TypeRecord ? member->TypeRecord->Key : 0);
                    return ChangedCodeTypeGuids.Contains(memberGuid) || memberGuid == 0x3C08965F;
                });
                if (!anyResetTarget) continue;
                for (auto* member : group) {
                    NotifyPersonObjectReferenceRecipients(member);
                    SavedExecutionStacks.Remove(member->Id);
                }
                if (!std::ranges::any_of(group, [](XObject* m) { return (m->Flags & DyingObjectFlag) != 0; })) {
                    const auto stack = TreeRunner::CreateTransientStack(*this, lead);
                    ResetObjectAfterScriptError(lead, stack.get());
                } else {
                    for (auto* member : group) {
                        BeginObjectRemoval(member, 1);
                        member->SavedStack.clear();
                        member->SavedStackSize = 0;
                        StopObjectSounds(member->Id);
                    }
                }
                for (auto* member : group) {
                    resetIds.insert(member->Id);
                    if (member->ClockManagerIndex > 0) ClockManager.SetWaitTicksAt(member->ClockManagerIndex, -1);
                }
                continue;
            }
        }

        const auto guid = static_cast<std::uint32_t>(item->TypeRecord ? item->TypeRecord->Key : 0);
        const bool changed = ChangedCodeTypeGuids.Contains(guid);
        if (!changed && guid != 0x3C08965F) continue;
        NotifyPersonObjectReferenceRecipients(item);
        SavedExecutionStacks.Remove(item->Id);
        auto* person = dynamic_cast<XPerson*>(item);
        if (person)
            ResetPersonForChangedCode(person);
        else
            ResetObjectForChangedCode(item);
        resetIds.insert(item->Id);
        if (item->ClockManagerIndex > 0) ClockManager.SetWaitTicksAt(item->ClockManagerIndex, -1);
        if (changed && (person || FunctionTreeId(item, 3) != 0)) RunFunctionToCompletion(item, 0);
    }
    for (const auto& [typeIndex, updatedType] : CurrentObjectTypes) SavedObjectTypes.Set(typeIndex, updatedType);
    CurrentObjectTypes.Clear();
    ChangedCodeTypeGuids.Clear();
    RefreshSavedPortalWallStyles();
}

SimulationWorld::PackMigrationResult SimulationWorld::ApplyPackObjectMigration(
    const Registry& registry, const ByShort<GuidRemap>& remappedByTypeIndex, bool stripMissingObjects) {
    PackMigrationResult result;
    auto& resetEntityIds = result.ResetEntityIds;

    Base::Dictionary<std::int16_t, std::int16_t> typeIndexByObjectId;
    if (SavedLotObjects)
        for (const auto& o : SavedLotObjects->Objects()) typeIndexByObjectId.TryAdd(o.ObjectId, o.TypeIndex);

    const auto frameReferencesSubject = [&](std::int16_t stackObject, std::int16_t codeOwner, XObject* subject) {
        if (stackObject == subject->Id ||
            (subject->ClockManagerIndex > 0 && stackObject == subject->ClockManagerIndex))
            return true;
        const auto* subjTi = typeIndexByObjectId.Find(subject->Id);
        return subjTi && *subjTi != 0 && codeOwner == *subjTi;
    };

    const auto executionStackReferences = [&](XObject* item, XObject* subject) {
        const auto* stack = SavedExecutionStacks.Find(item->Id);
        return stack && std::ranges::any_of((*stack)->Frames, [&](const auto& f) {
                   return frameReferencesSubject(f->StackObject, f->CodeOwner, subject);
               });
    };
    const auto savedStackReferences = [&](XObject* item, XObject* subject) {
        return std::ranges::any_of(item->SavedStack, [&](const auto& f) {
            return frameReferencesSubject(f.StackObject, f.CodeOwner, subject);
        });
    };

    const auto personReferencesObject = [&](XPerson* person, XObject* subject) {
        const auto& current = person->CurrentActionRecord;
        if (std::ranges::any_of(person->SavedPersonObjectReferences,
                                [subject](const auto& r) { return r.Target == subject; }) ||
            person->GenericSimsCall02ObjectA54 == subject || (current ? current->Owner : nullptr) == subject ||
            (current ? current->Secondary : nullptr) == subject ||
            (person->NativeRoute && person->NativeRoute->AnchorObjectId == subject->Id) ||
            std::ranges::any_of(person->NativeRouteParents,
                                [subject](const auto& r) { return r.AnchorObjectId == subject->Id; }) ||
            savedStackReferences(person, subject))
            return true;
        const int count = person->ActionQueueEnd - person->ActionQueueCurrent;
        if (count > 0 && count <= 8) {
            for (int i = 0; i < count; i++) {
                const auto& slot = person->ActionQueue[(person->ActionQueueCurrent + i) & 7];
                if (slot->Owner == subject || slot->Secondary == subject) return true;
            }
        }
        return executionStackReferences(person, subject);
    };

    const auto resetReferencingEntities = [&](XObject* subject, const Base::HashSet<std::int16_t>* excludedIds) {
        const auto snapshot = WalkOrder;
        for (auto* other : snapshot) {
            if (other == subject || (excludedIds && excludedIds->Contains(other->Id))) continue;
            const bool parented =
                (*other)[ObjectData::ParentId] == subject->Id ||
                (subject->ClockManagerIndex > 0 && (*other)[ObjectData::ParentId] == subject->ClockManagerIndex);
            if (auto* person = dynamic_cast<XPerson*>(other)) {
                if (parented) {
                    (*person)[ObjectData::ParentId] = 0;
                    (*person)[ObjectData::SlotHierNumber] = -1;
                    resetEntityIds.Add(person->Id);
                }
                if (personReferencesObject(person, subject)) {
                    ResetPersonForChangedCode(person);
                    RemoveQueuedActionsReferencing(person, subject);
                    person->CurrentActionRecord = ActionQueueSlot::EmptyRecord();
                    person->ActionQueueCurrent = 0;
                    person->ActionQueueEnd = 0;
                    person->ActionQueue.fill(nullptr);
                    if (person->ClockManagerIndex > 0) ClockManager.SetWaitTicksAt(person->ClockManagerIndex, -1);
                    resetEntityIds.Add(person->Id);
                }
            } else if (parented || savedStackReferences(other, subject) ||
                       executionStackReferences(other, subject)) {
                ResetObjectForChangedCode(other);
                if (other->ClockManagerIndex > 0) ClockManager.SetWaitTicksAt(other->ClockManagerIndex, -1);
                resetEntityIds.Add(other->Id);
            }
        }
    };

    const auto typeGuid = [](const XObject* item) {
        return static_cast<std::uint32_t>(item->TypeRecord ? item->TypeRecord->Key : 0);
    };

    if (remappedByTypeIndex.Count() > 0) {
        const auto snapshot = WalkOrder;
        for (auto* item : snapshot) {
            const auto* typeIndex = typeIndexByObjectId.Find(item->Id);
            const auto* remap = typeIndex ? remappedByTypeIndex.Find(*typeIndex) : nullptr;
            if (!remap) continue;
            ChangedCodeTypeGuids.Add(remap->To);
            if (item->MultiTileMasterId == 0)
                result.MigratedObjects.push_back({"0x" + Hex(remap->From, 8), "0x" + Hex(remap->To, 8), item->Id});
            resetEntityIds.Add(item->Id);
            resetReferencingEntities(item, nullptr);
        }
    }

    if (stripMissingObjects) {
        std::unordered_set<std::int16_t> handledIds;
        const auto snapshot = WalkOrder;
        for (auto* item : snapshot) {
            if (dynamic_cast<XPerson*>(item) || handledIds.contains(item->Id)) continue;
            const auto guid = typeGuid(item);
            if (guid == 0 || registry->Find(guid)) continue;
            XObject* master = item->MultiTileMasterId != 0 ? ObjectById(item->MultiTileMasterId) : nullptr;
            auto* lead = master ? master : item;
            if (handledIds.contains(lead->Id)) continue;
            std::vector<XObject*> group;
            for (auto* o : WalkOrder)
                if (!dynamic_cast<XPerson*>(o) && (o->Id == lead->Id || o->MultiTileMasterId == lead->Id))
                    group.push_back(o);
            Base::HashSet<std::int16_t> groupIds;
            for (auto* o : group) groupIds.Add(o->Id);
            bool addedChild = true;
            while (addedChild) {
                addedChild = false;
                for (auto* o : WalkOrder) {
                    if (!dynamic_cast<XPerson*>(o) && !groupIds.Contains(o->Id) &&
                        groupIds.Contains((*o)[ObjectData::ParentId])) {
                        group.push_back(o);
                        groupIds.Add(o->Id);
                        addedChild = true;
                    }
                }
            }
            for (const auto id : groupIds) handledIds.insert(id);
            int refund = 0;
            for (auto* part : group) refund += std::max(0, static_cast<int>((*part)[ObjectData::CurrentValue]));
            const auto leadGuid = typeGuid(lead);
            const auto* ti = typeIndexByObjectId.Find(lead->Id);
            const auto* savedType = ti ? SavedObjectTypes.Find(*ti) : nullptr;
            std::string leadName;
            if (savedType && !Base::Trim(savedType->Name).empty())
                leadName = savedType->Name;
            else if (lead->TypeRecord && lead->TypeRecord->Name)
                leadName = *lead->TypeRecord->Name;
            else
                leadName = "0x" + Hex(leadGuid, 8);
            result.RemovedObjects.push_back({"0x" + Hex(leadGuid, 8), lead->Id, leadName, refund});
            result.Refund += refund;

            for (auto* part : group) resetReferencingEntities(part, &groupIds);
            for (auto* part : group) {
                NotifyPersonObjectReferenceRecipients(part);
                HierSever(part);
                Remove(part->Id);
            }
        }

        std::vector<std::pair<std::int16_t, std::uint32_t>> types;
        for (const auto& [typeIndex, savedType] : SavedObjectTypes) types.emplace_back(typeIndex, savedType.Guid);
        for (const auto& [typeIndex, guid] : types) {
            if (!registry->Find(guid) &&
                std::ranges::none_of(WalkOrder, [&](XObject* o) { return typeGuid(o) == guid; })) {
                SavedObjectTypes.Remove(typeIndex);
                CurrentObjectTypes.Remove(typeIndex);
                CodeOwnerTypeGuids.Remove(typeIndex);
                CodeOwnerScopes.Remove(typeIndex);
            }
        }
    }

    return result;
}

void SimulationWorld::NotifyPersonObjectReferenceRecipients(XObject* subject) {
    if (!subject) throw Base::ArgumentNullException("subject");
    for (int index = 0; index < static_cast<int>(WalkOrder.size()); index++) {
        auto* person = dynamic_cast<XPerson*>(WalkOrder[index]);
        if (!person || person == subject) continue;
        if (!person->TryBeginObjectReferenceNotification()) continue;
        const std::vector<XObject*> prefix(WalkOrder.begin(), WalkOrder.begin() + index);
        struct Restore {
            SimulationWorld& World;
            XPerson* Person;
            const std::vector<XObject*>& Prefix;
            int& Index;
            // Moves the loop index back to the person when callbacks changed the walk order.
            ~Restore() {
                Person->EndObjectReferenceNotification();
                const auto& order = World.WalkOrder;
                if (Index < static_cast<int>(order.size()) && order[Index] == Person) return;
                int moved = -1;
                for (int probe = std::min(Index, static_cast<int>(order.size()) - 1); probe >= 0; probe--) {
                    if (order[probe] == Person) {
                        moved = probe;
                        break;
                    }
                }
                if (moved < 0) {
                    int kept = 0;
                    for (auto* item : Prefix)
                        if (std::ranges::find(order, item) != order.end()) kept++;
                    moved = kept - 1;
                }
                Index = moved;
            }
        } restore{*this, person, prefix, index};

        if (std::ranges::any_of(person->SavedPersonObjectReferences,
                                [subject](const auto& reference) { return reference.Target == subject; }) ||
            person->GenericSimsCall02ObjectA54 == subject)
            ResetPersonForChangedCode(person, true, subject);
        RemoveQueuedActionsReferencing(person, subject);
        ApplyPersonObjectReferenceActionChanges(person, subject);
        person->InvalidateRuntimeObjectReferences(subject);
        if (Host) Host->NotifyPersonObjectReference(person, subject);
    }
}

void SimulationWorld::HierSever(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    auto* directParent = ObjectTableEntry((*item)[ObjectData::ParentId]);
    if (!directParent) directParent = ObjectById((*item)[ObjectData::ParentId]);
    const auto directSlot = (*item)[ObjectData::SlotHierNumber];
    const auto names = [item](std::int16_t key) { return key == item->ClockManagerIndex || key == item->Id; };
    if (directParent) {
        if (directSlot >= 0 && directSlot < static_cast<int>(directParent->Slots.size())) {
            if (names(directParent->Slots[directSlot])) directParent->Slots[directSlot] = 0;
            if (directSlot > 0 && directSlot - 1 < static_cast<int>(directParent->FootprintSlots.size()) &&
                names(directParent->FootprintSlots[directSlot - 1]->OccupantObjectId))
                directParent->FootprintSlots[directSlot - 1]->OccupantObjectId = 0;
        }
        for (auto& slot : directParent->Slots)
            if (names(slot)) slot = 0;
    }
    (*item)[ObjectData::ParentId] = 0;
    (*item)[ObjectData::ContainerId] = 0;
    (*item)[ObjectData::SlotNumber] = 0;
    (*item)[ObjectData::SlotHierNumber] = -1;

    for (auto* child : WalkOrder) {
        if (names((*child)[ObjectData::ParentId])) {
            (*child)[ObjectData::ParentId] = 0;
            (*child)[ObjectData::ContainerId] = 0;
            (*child)[ObjectData::SlotNumber] = 0;
            (*child)[ObjectData::SlotHierNumber] = -1;
        }
    }
    std::ranges::fill(item->Slots, std::int16_t{0});
    for (const auto& slot : item->FootprintSlots) slot->OccupantObjectId = 0;
}

void SimulationWorld::ResetObjectForChangedCode(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    auto* const* live = Objects.Find(item->Id);
    if (!live || *live != item) return;
    if (auto* person = dynamic_cast<XPerson*>(item)) {
        ResetPersonForChangedCode(person);
        return;
    }
    SavedExecutionStacks.Remove(item->Id);
    if (FunctionTreeId(item, 3) == 0) {
        if ((item->Flags & DyingObjectFlag) != 0) {
            BeginObjectRemoval(item, 1);
            item->SavedStack.clear();
            item->SavedStackSize = 0;
            StopObjectSounds(item->Id);
            return;
        }
        const auto stack = TreeRunner::CreateTransientStack(*this, item);
        ResetObjectAfterScriptError(item, stack.get());
        StopObjectSounds(item->Id);
        return;
    }
    const auto failed = [&](const Base::Exception& error) {
        ThreadError entry;
        entry.ObjectId = item->Id;
        entry.Message = std::string("Reset function error: ") + error.what() + " (" +
                        CurrentExecutionLocation().value_or("unknown") + ")";
        ThreadErrors.push_back(std::move(entry));
    };
    try {
        RunFunctionToCompletion(item, 3);
    } catch (const SimulationException& error) {
        failed(error);
    } catch (const TreeRunException& error) {
        failed(error);
    }
    (*item)[ObjectData::Flags] = static_cast<std::int16_t>((*item)[ObjectData::Flags] & ~0x20);
    (*item)[ObjectData::UseCount] = 0;
    item->SavedStack.clear();
    item->SavedStackSize = 0;
    RunObjectResetInitializer(item);
    StopObjectSounds(item->Id);
}

void SimulationWorld::ResetPersonForChangedCode(XPerson* person, bool notificationGuardHeld, XObject* subject) {
    if (!notificationGuardHeld && !person->TryBeginObjectReferenceNotification()) return;
    struct Restore {
        XPerson* Person;
        bool GuardHeld;
        ~Restore() {
            if (!GuardHeld) Person->EndObjectReferenceNotification();
        }
    } restore{person, notificationGuardHeld};

    SavedExecutionStacks.Remove(person->Id);
    InteractionLifecycle.FinalizeActor(person);
    XObject* flagSource = subject ? subject : person;
    while (!person->SavedPersonObjectReferences.empty()) {
        const auto lastReference = person->SavedPersonObjectReferences.back();
        PersonInteractionStack::Release(person, lastReference.Value - 1);
        auto* target = lastReference.Target;
        if ((flagSource->Flags & 0x00001000u) != 0 || !target) continue;

        NotifyPersonObjectReferenceRecipients(target);
        if (auto* targetPerson = dynamic_cast<XPerson*>(target))
            ResetPersonForChangedCode(targetPerson);
        else
            ResetObjectForChangedCode(target);
    }
    (*person)[PersonData::CensorshipFlags] = 0;
    ResetPersonAnimatorForChangedCode(person);
    StopObjectSounds(person->Id);
    person->RuntimeObjectReferences.clear();
    for (const auto& reference : person->RuntimeStateRecords) {
        reference->Target = nullptr;
        reference->RawWord28 = 0;
    }
    ResetPersonPlacementAfterChangedCode(person);
    person->SavedStack.clear();
    person->SavedStackSize = 0;
    RunObjectResetInitializer(person);
    const auto failed = [&](const Base::Exception& error) {
        ThreadError entry;
        entry.ObjectId = person->Id;
        entry.Message = std::string("Person reset function error: ") + error.what() + " (" +
                        CurrentExecutionLocation().value_or("unknown") + ")";
        ThreadErrors.push_back(std::move(entry));
    };
    try {
        RunFunctionToCompletion(person, 3);
    } catch (const SimulationException& error) {
        failed(error);
    } catch (const TreeRunException& error) {
        failed(error);
    }
    (*person)[PersonData::Sitting] = 0;
    (*person)[PersonData::WalkingUpStairs] = 0;
    (*person)[PersonData::ObjectSocialObjectID] = 0;
    (*person)[ObjectData::Hidden] = 0;
    (*person)[ObjectData::RoutePreference] = 0;
    ApplyStartedInteractionAction(person, ActionQueueSlot::EmptyRecord());
    if (!notificationGuardHeld) person->ActionQueueCurrent = person->ActionQueueEnd = 0;
}

void SimulationWorld::ResetPersonPlacementAfterChangedCode(XPerson* person) {
    XObject* holder = PlacementSpec(person).Holder;
    const auto stack = TreeRunner::CreateTransientStack(*this, person);
    if (holder) {
        BeginObjectRemoval(person, 1);
        const auto detachedPosition = person->Position;
        auto holderCandidate = detachedPosition;
        if (!CanPlaceObject(person, detachedPosition, stack.get())) {
            FindLocationParams holderParams;
            holderParams.UseCenter = true;
            holderParams.CenterX = detachedPosition.X;
            holderParams.CenterY = detachedPosition.Y;
            holderParams.Height = detachedPosition.Height;
            holderParams.Direction = -1;
            holderParams.ContinueFlag = 1;
            holderParams.FlagB = 1;
            ObjectPosition found;
            if (FindLocation(person, holderParams, found, stack.get())) {
                holderCandidate = {found.X, found.Y, detachedPosition.Height};
            } else {
                holderParams.ContinueFlag = 0;
                if (FindLocation(person, holderParams, found, stack.get()))
                    holderCandidate = {found.X, found.Y, detachedPosition.Height};
            }
        }

        PlaceObject(person, holderCandidate, stack.get());
        RefreshPersonPlacementCallbacksAfterMovement(person);
    }

    const auto position = person->Position;
    constexpr int size = LotGeometry::LotDimension;
    const bool positionInsideLot = IsInsideLotTile(position.X >> 4, position.Y >> 4);
    if ((person->Flags & DyingObjectFlag) != 0 || positionInsideLot) return;

    BeginObjectRemoval(person, 1);
    const int center = size / 2 * 16 + 8;
    ObjectPosition candidate{center, center, person->Position.Height};
    if (!CanPlaceObject(person, candidate, stack.get())) {
        FindLocationParams parameters;
        parameters.UseCenter = true;
        parameters.CenterX = candidate.X;
        parameters.CenterY = candidate.Y;
        parameters.Height = person->Position.Height;
        parameters.Direction = -1;
        parameters.ContinueFlag = 1;
        parameters.FlagB = 1;
        for (int attempt = 0; attempt < 2; attempt++) {
            ObjectPosition found;
            if (FindLocation(person, parameters, found, stack.get())) {
                candidate = {found.X, found.Y, person->Position.Height};
                break;
            }
            parameters.ContinueFlag = 0;
        }
    }

    PlaceObject(person, candidate, stack.get());
    RefreshPersonPlacementCallbacksAfterMovement(person);
}

void SimulationWorld::ResetPersonAnimatorForChangedCode(XPerson* person) {
    StopObjectSounds(person->Id);
    person->NativeRoute.reset();
    person->NativeRouteParents.clear();
    InvalidateAnimatorRootGrid(person);
    person->SetAnimatorDisplacements(0.0f, 0.0f, 0.0f);
    person->AnimationPlayback.reset();
    person->LastAnimationPlayback.reset();
    person->AnimatorDiscontinuityPending = true;
    person->AnimatorAnchorBone.reset();
    person->AnimatorAnchorInitialized = false;
    person->AnimatorAnchorWorldPosition = {};
    person->PrimaryAnimationWaiting = false;
    person->PrimaryAnimationEventsRun = 0;
    person->PrimaryAnimationBackwards = false;
    person->BackgroundAnimationPlayback.reset();
    person->CarryAnimationPlayback.reset();
    person->PendingAnimationEvents.clear();
    person->BackgroundPracticePersonState = -1;
    person->CarryPracticeMode = 0;
    person->CarryPracticeCachedState = -1;
    person->AnimatorControlState = 3;
    person->AnimatorRouteTransitionState = 0;
    person->AnimatorPoolTransitionState = 0;
    person->AnimatorGaitEntryState = 0;
    person->AnimatorLocomotionFadeGate = 0;
    person->AnimatorStateTailField198 = 1;
    person->PresentationCharacter.reset();
    person->ClearExtraParts();
    (*person)[PersonData::HandGestureLeft] = 0;
    (*person)[PersonData::HandGestureRight] = 0;
    person->NativeOutfitTransitionActive = false;
    if (person->TypeRecord && person->TypeRecord->AnimatorBodyStringMode)
        person->AnimatorBodyStringMode = *person->TypeRecord->AnimatorBodyStringMode;
}

void SimulationWorld::RunFunctionToCompletion(XObject* item, std::int16_t function, std::int16_t stackObject) {
    const auto tree = FunctionTreeId(item, function);
    if (tree == 0 || !item->TypeRecord || !item->TypeRecord->BehaviorScope) return;
    const auto callerLocation = CaptureExecutionLocation();
    TreeRunner::RunWithParameters(*this, item, item->TypeRecord->BehaviorScope, tree, stackObject, {});
    RestoreExecutionLocation(callerLocation);
}

void SimulationWorld::RunObjectResetInitializer(XObject* item) {
    const auto& type = item->TypeRecord;
    if (!type || !type->FunctionTable || type->FunctionTable->size() <= 1 || !type->BehaviorScope) return;
    const auto tree = (*type->FunctionTable)[1];
    if (tree == 0) return;

    std::optional<std::int16_t> codeOwner;
    for (const auto& [key, guid] : CodeOwnerTypeGuids) {
        if (guid != static_cast<std::uint32_t>(type->Key)) continue;
        codeOwner = key;
        break;
    }
    if (!codeOwner) return;
    static constexpr std::int16_t parameters[4] = {0, 0, 0, 0};
    const auto stack = TreeRunner::StartObjectTree(*this, item, type->BehaviorScope, static_cast<std::int16_t>(tree), 0,
                                                   *codeOwner, parameters);
    if (!stack) return;
    SavedExecutionStacks.Set(item->Id, stack);
    TreeRunner::SaveFrames(item, *stack);
}

std::int16_t SimulationWorld::ResolveCodeOwner(XObject* codeOwnerObject, const TablePointer& scope) {
    if (codeOwnerObject && codeOwnerObject->TypeRecord) {
        const auto expectedGuid = static_cast<std::uint32_t>(codeOwnerObject->TypeRecord->Key);
        for (const auto& [key, guid] : CodeOwnerTypeGuids)
            if (guid == expectedGuid) return key;
    }

    if (scope)
        for (const auto& [key, table] : CodeOwnerScopes)
            if (table == scope) return key;

    return 0;
}

void SimulationWorld::RequestDisplayRefresh() {
    DisplayRefreshRequested = true;
    if (Host) Host->RefreshDisplay();
}

XObject* SimulationWorld::ObjectTableEntry(std::int16_t index) {
    return index > 0 && index <= static_cast<int>(objectTableEntries_->size()) ? (*objectTableEntries_)[index - 1]
                                                                                : nullptr;
}

HolderValue SimulationWorld::PlacementSpec(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    std::unordered_set<std::int16_t> visited{item->Id};
    while ((*item)[ObjectData::SlotHierNumber] == 0) {
        auto* parent = ObjectTableEntry((*item)[ObjectData::ParentId]);
        if (!parent || !visited.insert(parent->Id).second) break;
        item = parent;
    }
    auto* holder = ObjectTableEntry((*item)[ObjectData::ParentId]);
    int value = (*item)[ObjectData::SlotHierNumber];
    if (value != -1) {
        value--;
        if (value == -1) (*item)[ObjectData::SlotHierNumber] = -1;
    }
    return {holder, value};
}

float SimulationWorld::SlotHeight(XObject* holder, int slot) {
    if (!holder) throw Base::ArgumentNullException("holder");
    if (slot < 0 || slot >= static_cast<int>(holder->FootprintSlots.size())) return 0.0f;
    float total = 0.0f;
    XObject* current = holder;
    std::unordered_set<std::int16_t> visited;
    while (current && visited.insert(current->Id).second) {
        if (slot >= 0 && slot < static_cast<int>(current->FootprintSlots.size()))
            total += current->FootprintSlots[slot]->Height;
        const auto next = PlacementSpec(current);
        current = next.Holder;
        slot = static_cast<std::int16_t>(next.Value);
    }
    return total;
}

std::vector<XObject*> SimulationWorld::RemovalGroupParents(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    std::vector<XObject*> parents;
    auto* current = item;
    std::unordered_set<std::int16_t> visited{item->Id};
    while ((*current)[ObjectData::SlotHierNumber] == 0) {
        auto* parent = ObjectTableEntry((*current)[ObjectData::ParentId]);
        if (!parent || !visited.insert(parent->Id).second) break;
        parents.push_back(parent);
        current = parent;
    }
    return parents;
}

int SimulationWorld::ActivePersonIndex(int position) {
    if (!ActivePersonManagerPresent || position < 0 || position >= static_cast<int>(ActivePersonRecordKeys.size()))
        return -1;
    const auto found = std::ranges::find(PersonRecordKeys, ActivePersonRecordKeys[position]);
    return found == PersonRecordKeys.end() ? -1 : static_cast<int>(found - PersonRecordKeys.begin());
}

std::int16_t SimulationWorld::FunctionTreeId(XObject* item, std::int16_t function) {
    if (!item) throw Base::ArgumentNullException("item");
    if (function < 0 || !item->TypeRecord || !item->TypeRecord->FunctionTable ||
        function >= static_cast<int>(item->TypeRecord->FunctionTable->size()))
        return 0;
    return static_cast<std::int16_t>((*item->TypeRecord->FunctionTable)[function]);
}

SimulationWorld::FunctionEntryResult SimulationWorld::FunctionEntry(XObject* item, std::int16_t function) {
    if (!item) throw Base::ArgumentNullException("item");
    const auto tree = FunctionTreeId(item, function);
    std::int16_t check = 0;
    if (function >= 0 && item->TypeRecord && item->TypeRecord->FunctionCheckTable &&
        function < static_cast<int>(item->TypeRecord->FunctionCheckTable->size()))
        check = static_cast<std::int16_t>((*item->TypeRecord->FunctionCheckTable)[function]);
    return {tree, check};
}

int SimulationWorld::ActivePersonCount() const {
    return ActivePersonManagerPresent ? static_cast<int>(ActivePersonRecordKeys.size()) : 0;
}

XPerson* SimulationWorld::ActivePersonAt(int position) {
    const int index = ActivePersonIndex(position);
    if (index < 0 || index >= static_cast<int>(PersonRecordKeys.size())) return nullptr;
    const int key = PersonRecordKeys[index];
    if (key == 0) return nullptr;
    for (auto* item : WalkOrder)
        if (item->TypeRecord && item->TypeRecord->Key == key) return dynamic_cast<XPerson*>(item);
    return nullptr;
}

XPerson* SimulationWorld::ResolveOrCreateActivePerson(int position) {
    if (!ActivePersonManagerPresent || position < 0 || position >= static_cast<int>(ActivePersonRecordKeys.size()))
        return nullptr;
    if (auto* existing = ActivePersonAt(position)) return existing;
    const int key = ActivePersonRecordKeys[position];
    if (key == 0 || ActivePersonIndex(position) < 0 || !ScopedNeighborPersonRecordId(key)) return nullptr;
    for (auto* item : WalkOrder)
        if (auto* person = dynamic_cast<XPerson*>(item); person && person->TypeRecord && person->TypeRecord->Key == key)
            return person;
    return nullptr;
}

std::shared_ptr<InteractionScopeTable> SimulationWorld::InteractionExecutorScope(XObject* item) {
    if (!item) throw Base::ArgumentNullException("item");
    if (const auto* found = InteractionScopes.Find(item->InteractionScopeKey5CA)) return *found;
    std::shared_ptr<InteractionScopeTable> scope;
    auto* person = dynamic_cast<XPerson*>(item);
    if (person && (*person)[PersonData::NeighborId] > 0) {
        const auto neighborId = (*person)[PersonData::NeighborId];
        scope = std::make_shared<InteractionScopeTable>(InteractionScopeTable::Resolver(
            [this, neighborId] { return NeighborInventory(neighborId); }));
    } else {
        scope = std::make_shared<InteractionScopeTable>(std::vector<InteractionScopeEntry>{});
    }
    InteractionScopes.Set(item->InteractionScopeKey5CA, scope);
    return scope;
}

}  // namespace SimsEngine::Simulation
