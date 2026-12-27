#include "Base/FloatClass.hpp"
#include "SimsSimulation/SimulationServer.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SavedLotObjectLoader.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/World/BasementTool.hpp"
#include "SimsEngine/World/FloorTool.hpp"
#include "SimsEngine/World/FoundationTool.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/LotGrass.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotRoof.hpp"
#include "SimsEngine/World/LotRoofCoverage.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsEngine/World/PoolTool.hpp"
#include "SimsEngine/World/RoofFootprint.hpp"
#include "SimsEngine/World/RoofShapeMesh.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsEngine/World/TerrainTool.hpp"
#include "SimsEngine/World/WallTool.hpp"
#include "SimsEngine/World/WallpaperTool.hpp"
#include "SimsEngine/World/WaterTool.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"
#include "SimsSimulation/PanelImages.hpp"
#include "SimsSimulation/SceneExporter.hpp"
#include "SimsSimulation/ServerRequest.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using namespace SimsEngine::World;
using Base::Json;

namespace {

int CheckedAdd(int a, int b) {
    const auto sum = static_cast<std::int64_t>(a) + b;
    if (sum < INT32_MIN || sum > INT32_MAX) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<int>(sum);
}

bool TooFar(int delta) { return std::llabs(static_cast<long long>(delta)) > 128; }

bool BoolProperty(const Json& request, const char* name) {
    const auto* value = request.Find(name);
    if (value == nullptr) return false;
    if (value->kind() != Json::Kind::True && value->kind() != Json::Kind::False)
        throw Base::InvalidOperationException("The requested operation requires an element of type 'Boolean'.");
    return value->kind() == Json::Kind::True;
}

std::optional<std::int32_t> TypeKey(const XObject& item) {
    if (!item.TypeRecord) return std::nullopt;
    return static_cast<std::int32_t>(item.TypeRecord->Key);
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}

constexpr const char* NoLot = "There is no loaded native lot.";

std::int16_t DirectionFromFlag(std::uint8_t flag) {
    switch (flag) {
        case 1: return 0;
        case 4: return 2;
        case 16: return 4;
        case 64: return 6;
        default: throw Base::ArgumentException("direction must be 1, 4, 16 or 64");
    }
}

const Json* NumberProperty(const Json& request, const char* name) {
    const auto* value = request.Find(name);
    if (value != nullptr && !value->IsNumber())
        throw Base::InvalidOperationException("The requested operation requires an element of type 'Number'.");
    return value;
}
std::optional<int> IntProperty(const Json& request, const char* name) {
    const auto* value = NumberProperty(request, name);
    return value != nullptr ? value->TryInt32() : std::nullopt;
}

std::uint16_t DefinitionField(const XObject& item, ObjdField field) {
    return static_cast<std::uint16_t>(item.Definition.at(static_cast<std::size_t>(field)));
}
bool HasField(const XObject& item, ObjdField field) {
    return item.Definition.size() > static_cast<std::size_t>(field);
}

}  // namespace

XObject* SimulationServer::BuyObject(const Json& request, int& catalogPrice) {
    if (world == nullptr) throw Base::InvalidOperationException(NoLot);
    auto& current = *world;
    if (speed != 0) throw Base::InvalidOperationException("Pause the simulation before editing objects");
    if (current.HasVisibleBlockingDialog())
        throw Base::InvalidOperationException("Answer the active game dialog before editing objects");
    auto* budget = dynamic_cast<FamilyBudget*>(current.FamilyBudget);
    if (budget == nullptr || (!budget->ActiveFamily() && current[SimulationGlobal::SimlessBuildMode] == 0))
        throw Base::InvalidOperationException("Object editing requires an active household");

    const auto* guidValue = NumberProperty(request, "guid");
    const auto guidNumber = guidValue != nullptr ? guidValue->TryInt64() : std::nullopt;
    if (!guidNumber || *guidNumber < 0 || *guidNumber > UINT32_MAX)
        throw Base::ArgumentException("guid must be an unsigned 32-bit object GUID");
    const auto guid = static_cast<std::uint32_t>(*guidNumber);
    const auto entry = registry ? registry->Find(guid) : nullptr;
    if (!entry) throw Base::ArgumentException("Object is not in the loaded catalog");
    const auto catalogItem = ObjectCatalog::TryGetEntry(entry, language, CurrentCatalogLotType());
    if (!catalogItem) throw Base::ArgumentException("Object is not a supported catalog item");

    auto price = catalogItem->Price;
    catalogPrice = price;
    const auto buildModeField = entry->Definition[ObjdField::BuildModeType];
    const auto autoPrepFloors =
        entry->Definition[ObjdField::RoomSort] == 0 && (buildModeField == 3 || buildModeField == 5);
    if (!autoPrepFloors && price > budget->ReadFamilyBudget())
        throw Base::InvalidOperationException("Insufficient family funds");
    const auto x = Coordinate(request, "x");
    const auto y = Coordinate(request, "y");
    const auto level = IntProperty(request, "level");
    if (!level) throw Base::ArgumentException("level must be an integer");
    const auto directionValue = IntProperty(request, "direction");
    if (!directionValue || *directionValue < 0 || *directionValue > 255)
        throw Base::ArgumentException("direction must be 1, 4, 16 or 64");
    const auto directionFlag = static_cast<std::uint8_t>(*directionValue);
    const auto direction = DirectionFromFlag(directionFlag);
    if (x < 0 || y < 0 || x >= LotWidth() * 16 || y >= LotHeight() * 16 || !LevelExists(*level, Stories()))
        throw Base::ArgumentException("Object position is outside the lot");

    std::optional<std::vector<XObject*>> group;
    XObject* item = nullptr;
    ObjectPosition destination{x, y, *level};
    FilePointer previousLotBeforeFireplace;
    const auto lotBeforeBuy = lot;
    const auto savedTypes = current.BeginSavedObjectTypeRegistrationScope();
    try {
        if (current.ObjectGroupFactory) group = current.ObjectGroupFactory(static_cast<int>(guid));
        if (group && group->empty()) throw Base::ArgumentException("Object group could not be created");
        if (group) {
            item = group->front();
        } else {
            if (entry->Definition[ObjdField::MasterId] != 0)
                throw Base::ArgumentException("Multi-tile object group creation is unavailable");
            item = current.ObjectFactory ? current.ObjectFactory(static_cast<int>(guid)) : nullptr;
            if (item == nullptr) throw Base::ArgumentException("Object definition could not be loaded");
            item->Position = ObjectPosition{-16, -16, *level};
            current.Add(item);
            current.InitializeCreatedObject(item);
        }
        const auto members = group ? *group : std::vector<XObject*>{item};
        current.FaceCreatedObject(item, members, direction);
        const auto buildMode = ObjectBuildModeType(*item);
        XObject* referenceObject = nullptr;
        auto referenceSlot = -1;
        if (!current.CanPlaceObjectFromEditor(item, destination, referenceObject, referenceSlot) &&
            !(buildMode == 3 && TryResolveStairUpperLandingDestination(current, item, members, destination, destination,
                                                                       referenceObject, referenceSlot))) {
            const auto currentLot = lot;
            FilePointer updatedLot;
            auto netFloorCost = 0;
            if ((buildMode == 3 || buildMode == 5) && currentLot &&
                (TryPrepareFireplaceFloors(current, currentLot, item, members, destination, updatedLot, netFloorCost) ||
                 (buildMode == 3 && TryResolveStairUpperLandingWithFloorPrep(current, currentLot, item, members,
                                                                             destination, destination, updatedLot,
                                                                             netFloorCost)))) {
                if (price + netFloorCost > budget->ReadFamilyBudget())
                    throw Base::InvalidOperationException("Insufficient family funds");
                previousLotBeforeFireplace = currentLot;
                RefreshWorldRoomMaps(current, *updatedLot);
                if (!current.CanPlaceObjectFromEditor(item, destination, referenceObject, referenceSlot))
                    throw Base::InvalidOperationException("Object cannot be placed at that position");
                lot = updatedLot;
                price += netFloorCost;
                previousLotBeforeFireplace = nullptr;
            } else {
                if (price > budget->ReadFamilyBudget())
                    throw Base::InvalidOperationException("Insufficient family funds");
                throw Base::InvalidOperationException("Object cannot be placed at that position");
            }
        } else if (price > budget->ReadFamilyBudget()) {
            throw Base::InvalidOperationException("Insufficient family funds");
        }
        current.PlaceCreatedObjectFromEditor(item, destination, referenceObject, referenceSlot);
        ApplyPortalWallEdits(CapturePortalWallEdits(current, item, false));
        if ((buildMode == 6 || destination.Height > 2) && lot) {
            lot = std::make_shared<IffFile>(LotTiles::RefreshStructuralFlags(*lot, &current.WalkOrder));
            RefreshWorldRoomMaps(current, *lot);
        }
        budget->AlterFamilyBudget(buildMode == 0 ? 6 : 7, price);
        savedTypes->Commit();
        lotValuationEdited = true;
        FlushPendingLotUpdates(current);
        if (buildMode == 0) {
            ClearBuildHistory();
        } else {
            const auto members2 = MultiTileMembers(current, item);
            const auto* lead = members2.empty() ? item : members2.front();
            auto token = std::make_shared<BuildObjectToken>(BuildObjectToken{lead->Id});
            liveTokens[lead->Id] = token;
            auto edit = std::make_unique<BuildBuyEdit>();
            edit->Token = std::move(token);
            edit->Guid = guid;
            edit->Position = destination;
            edit->DirectionFlag = directionFlag;
            edit->Cost = price;
            edit->LotBefore = lotBeforeBuy;
            edit->LotAfter = lot;
            undoStack.push_back(std::move(edit));
            redoStack.clear();
        }
        return item;
    } catch (...) {
        if (previousLotBeforeFireplace) {
            lot = previousLotBeforeFireplace;
            RefreshWorldRoomMaps(current, *previousLotBeforeFireplace);
        }
        if (group && !group->empty()) current.RemoveCreatedObjectGroup(group->front());
        else if (item != nullptr) current.Remove(item->Id);
        throw;
    }
}

Json SimulationServer::SellObject(const Json& request) {
    if (world == nullptr) throw Base::InvalidOperationException(NoLot);
    auto& current = *world;
    if (speed != 0) throw Base::InvalidOperationException("Pause the simulation before editing objects");
    if (current.HasVisibleBlockingDialog())
        throw Base::InvalidOperationException("Answer the active game dialog before editing objects");
    auto* budget = dynamic_cast<FamilyBudget*>(current.FamilyBudget);
    if (budget == nullptr || (!budget->ActiveFamily() && current[SimulationGlobal::SimlessBuildMode] == 0))
        throw Base::InvalidOperationException("Object editing requires an active household");
    const auto* idValue = NumberProperty(request, "objectID");
    const auto id = idValue != nullptr ? idValue->TryInt16() : std::nullopt;
    if (!id) throw Base::ArgumentException("objectID must be a 16-bit object id");
    auto* item = current.ObjectById(*id);
    if (item == nullptr || (dynamic_cast<XPerson*>(item) != nullptr && !current.CanSellObject(item)))
        throw Base::ArgumentException("Object cannot be sold");
    if (!current.CanSellObject(item)) throw Base::InvalidOperationException("Object cannot be sold");
    const auto soldMembers = MultiTileMembers(current, item);
    auto* lead = soldMembers.empty() ? item : soldMembers.front();
    std::vector<std::int16_t> soldIds;
    for (const auto* member : soldMembers) soldIds.push_back(member->Id);
    const auto leadId = lead->Id;
    const auto spawnGuid = ResolveCatalogSpawnGuid(*lead);
    const auto leadPosition = lead->Position;
    const auto leadDirectionFlag = static_cast<std::uint8_t>(1 << ((*lead)[ObjectData::Direction] & 6));
    const auto savedCurrentValue = (*lead)[ObjectData::CurrentValue];
    const auto lotBeforeSell = lot;
    const auto guid = static_cast<std::uint32_t>(item->TypeRecord ? item->TypeRecord->Key : 0);
    const auto buildMode = ObjectBuildModeType(*item);
    const auto portalEdits = CapturePortalWallEdits(current, item, true);
    const auto baseRefund = current.SellObject(item);
    // The sold objects are gone now; only their ids are used.
    if (audio) {
        for (const auto member : soldIds) audio->RemoveOwner(member);
        audio->RemoveOwner(*id);
    }
    ApplyPortalWallEdits(portalEdits);
    if ((buildMode == 6 || leadPosition.Height > 2) && lot) {
        lot = std::make_shared<IffFile>(LotTiles::RefreshStructuralFlags(*lot, &current.WalkOrder));
        RefreshWorldRoomMaps(current, *lot);
    }
    const auto refund = World::HandResaleValue(baseRefund, buildMode);
    budget->AlterFamilyBudget(buildMode == 0 ? 6 : 7, -refund);
    lotValuationEdited = true;
    FlushPendingLotUpdates(current);
    if (buildMode == 0) {
        ClearBuildHistory();
    } else {
        Token token;
        if (const auto found = liveTokens.find(leadId); found != liveTokens.end()) {
            token = found->second;
            liveTokens.erase(found);
        } else {
            token = std::make_shared<BuildObjectToken>(BuildObjectToken{leadId});
        }
        auto edit = std::make_unique<BuildSellEdit>();
        edit->Token = std::move(token);
        edit->Guid = spawnGuid;
        edit->Position = leadPosition;
        edit->DirectionFlag = leadDirectionFlag;
        edit->SavedCurrentValue = savedCurrentValue;
        edit->Cost = -refund;
        edit->LotBefore = lotBeforeSell;
        edit->LotAfter = lot;
        undoStack.push_back(std::move(edit));
        redoStack.clear();
    }
    return Json::Object({{"sold", true},
                         {"objectID", static_cast<int>(*id)},
                         {"guid", guid},
                         {"refund", refund},
                         {"budget", budget->ReadFamilyBudget()},
                         {"canUndo", !undoStack.empty()},
                         {"canRedo", !redoStack.empty()}});
}

std::uint32_t SimulationServer::ResolveCatalogSpawnGuid(XObject& lead) {
    const auto tileGuid = static_cast<std::uint32_t>(lead.TypeRecord ? lead.TypeRecord->Key : 0);
    const auto entry = registry ? registry->Find(tileGuid) : nullptr;
    if (entry) {
        const auto masterId = entry->Definition[ObjdField::MasterId];
        const auto allSubTiles = [](const auto& item) {
            return static_cast<std::uint16_t>(item.Definition[ObjdField::SubIndex]) == UINT16_MAX;
        };
        if (masterId != 0 && !allSubTiles(*entry)) {
            for (const auto& candidate : registry->Entries()) {
                if (candidate->File == entry->File && candidate->Definition[ObjdField::MasterId] == masterId &&
                    allSubTiles(*candidate))
                    return candidate->Guid();
            }
        }
    }
    return tileGuid;
}

std::vector<XObject*> SimulationServer::MultiTileMembers(World& current, XObject* item) {
    auto* lead = item;
    if (item->MultiTileMasterId != 0) {
        if (auto* master = current.ObjectById(item->MultiTileMasterId)) lead = master;
    }
    std::vector<XObject*> members;
    std::set<std::int16_t> visited;
    for (auto* part = lead; part != nullptr && visited.insert(part->Id).second;) {
        members.push_back(part);
        part = part->MultiTileNextId == 0 ? nullptr : current.ObjectById(part->MultiTileNextId);
    }
    return members;
}

std::vector<SimulationServer::PortalWallEdit> SimulationServer::CapturePortalWallEdits(World& current, XObject* item,
                                                                                       bool resetToDefault) {
    std::vector<PortalWallEdit> edits;
    if (item->RuntimeClass != ObjectClass::Portal) return edits;
    for (auto* member : MultiTileMembers(current, item)) {
        if (!HasField(*member, ObjdField::WallStyle)) continue;
        const auto sourceWallStyle = member->Definition[static_cast<std::size_t>(ObjdField::WallStyle)];
        if (sourceWallStyle == 0) continue;
        const auto localMask = (*member)[ObjectData::WallPlacementFlags] & 5;
        std::uint32_t wallBit = localMask == 1 ? 2u : localMask == 4 ? 8u : 0u;
        if (wallBit == 0) continue;
        wallBit = World::RotatePlacementWallBit(wallBit, ((*member)[ObjectData::Direction] & 7) / 2);
        const auto tileX = member->Position.X >> 4;
        const auto tileY = member->Position.Y >> 4;
        const auto level = member->Position.Height;
        if (level < 1 || level > LotGeometry::MaxSupportedStories || tileX <= 0 || tileY <= 0 ||
            tileX >= LotWalls::Size - 1 || tileY >= LotWalls::Size - 1)
            continue;
        auto ownerX = -1, ownerY = -1;
        std::uint8_t bit = 0;
        switch (wallBit) {
            case 1u: ownerX = tileX; ownerY = tileY; bit = 1; break;
            case 2u: ownerX = tileX; ownerY = tileY; bit = 2; break;
            case 4u: ownerX = tileX + 1; ownerY = tileY; bit = 1; break;
            case 8u: ownerX = tileX; ownerY = tileY + 1; bit = 2; break;
            default: break;
        }
        if (bit == 0 || ownerX < 0 || ownerY < 0 || ownerX >= LotWalls::Size || ownerY >= LotWalls::Size) continue;
        const auto style = resetToDefault ? static_cast<std::uint8_t>(1) : static_cast<std::uint8_t>(sourceWallStyle);
        edits.emplace_back(level, ownerX, ownerY, bit, style);
    }
    return edits;
}

void SimulationServer::ApplyPortalWallEdits(const std::vector<PortalWallEdit>& edits) {
    if (edits.empty() || !lot) return;
    const auto updated = ApplyPortalWallEditsToLot(lot, edits);
    const auto anyChanged = updated != lot;
    lot = updated;
    if (anyChanged && world != nullptr) RefreshWorldRoomMaps(*world, *updated);
}

// The same file comes back when nothing changed.
SimulationServer::FilePointer SimulationServer::ApplyPortalWallEditsToLot(const FilePointer& currentLot,
                                                                          const std::vector<PortalWallEdit>& edits) {
    auto result = currentLot;
    std::vector<int> levels;
    for (const auto& edit : edits)
        if (std::find(levels.begin(), levels.end(), std::get<0>(edit)) == levels.end())
            levels.push_back(std::get<0>(edit));
    for (const auto level : levels) {
        if (level < 1 || level > LotGeometry::MaxSupportedStories) continue;
        if (!LotWalls::HasStoredArray(*result, level)) continue;
        auto walls = LotWalls::Read(*result, level);
        auto changed = false;
        for (const auto& [editLevel, ownerX, ownerY, bit, style] : edits) {
            if (editLevel != level) continue;
            const auto cell = walls.At(ownerX, ownerY);
            if ((cell[0] & bit) == 0) continue;
            const auto styleIndex = bit == 1 ? 2 : 3;
            if (cell[styleIndex] == style) continue;
            cell[styleIndex] = style;
            changed = true;
        }
        if (changed) result = std::make_shared<IffFile>(walls.WriteTo(*result));
    }
    return result;
}

int SimulationServer::DefaultBasementFloor(const FloorCatalog& catalog) {
    auto best = 1;
    auto bestPrice = 0;
    for (const auto pattern : catalog.Patterns()) {
        if (pattern <= 0 || pattern >= 256) continue;
        const int price = catalog.Price(pattern);
        if (price <= 0) continue;
        if (bestPrice == 0 || price < bestPrice || (price == bestPrice && pattern < best)) {
            best = pattern;
            bestPrice = price;
        }
    }
    return best;
}

Json SimulationServer::FoundationPreview(const Json& request) {
    const auto* commandValue = request.Find("command");
    const auto command = commandValue != nullptr && !commandValue->IsNull() ? commandValue->GetString() : std::string();
    static constexpr const char* supported[] = {"FOUNDATION_RECT",  "FOUNDATION_ERASE",       "FOUNDATION_STEPS",
                                                "FOUNDATION_STEPS_ERASE", "FOUNDATION_HOUSE", "FOUNDATION_HOUSE_ERASE",
                                                "BASEMENT_RECT",    "BASEMENT_ERASE"};
    if (std::none_of(std::begin(supported), std::end(supported), [&](const char* name) { return command == name; }))
        throw Base::ArgumentException("Unsupported foundation preview command");
    foundationQuoteOnly = true;
    try {
        auto result = ArchitectureCommand(request);
        foundationQuoteOnly = false;
        return result;
    } catch (...) {
        foundationQuoteOnly = false;
        throw;
    }
}

// Fireplace floor prep: PlacementFlags 0x0001 skips clearing blocking floors; 0x0200 skips adding support floor pattern 1.
bool SimulationServer::TryPrepareFireplaceFloors(World& current, const FilePointer& currentLot, XObject* lead,
                                                 const std::vector<XObject*>& members, ObjectPosition destination,
                                                 FilePointer& updatedLot, int& netFloorCost) {
    updatedLot = currentLot;
    netFloorCost = 0;

    const auto refreshed = LotTiles::RefreshStructuralFlags(*currentLot, &current.WalkOrder);
    if (!floorCatalog) floorCatalog = std::make_unique<FloorCatalog>(FloorCatalog::Open(game, language));
    const auto terrain = LotTerrain::Read(refreshed);
    auto pool = LotPool::Read(refreshed);
    const auto lotTiles = LotTiles::Read(refreshed);
    const auto water = LotWater::Read(refreshed);
    struct LevelTools {
        LotFloors Floors;
        LotWalls Walls;
        std::unique_ptr<FloorTool> Tool;
    };
    std::map<int, std::unique_ptr<LevelTools>> levels;  // ordered by level
    UnconstrainedFamilyBudget tempBudget;

    const auto ensureLevelTools = [&](int level) -> LevelTools& {
        auto found = levels.find(level);
        if (found == levels.end()) {
            auto tools = std::make_unique<LevelTools>(
                LevelTools{LotFloors::Read(refreshed, level), LotWalls::Read(refreshed, level), nullptr});
            tools->Tool = std::make_unique<FloorTool>(current, tools->Floors, *floorCatalog, tempBudget, &terrain, &pool,
                                                      &lotTiles, &tools->Walls, &water);
            found = levels.emplace(level, std::move(tools)).first;
        }
        return *found->second;
    };

    const auto& rootState = lead->SavedMultiTileState;
    const auto multiple = members.size() > 1;
    const int rootOffsetX = (multiple && rootState ? rootState->Value0x1A0 : 0) << 4;
    const int rootOffsetY = (multiple && rootState ? rootState->Value0x1A4 : 0) << 4;
    const int rootOffsetLevel = multiple && rootState ? rootState->Value0x1A8.value_or(0) : 0;
    const auto maxPrepStory = std::min(
        LotGeometry::MaxSupportedStories,
        std::max(2, LotTiles::BuiltStories(refreshed, &current.WalkOrder) + (ObjectBuildModeType(*lead) == 3 ? 1 : 0)));
    auto anyChanged = false;

    for (auto* member : members) {
        const auto& state = member->SavedMultiTileState;
        const int memberX = (destination.X - rootOffsetX + ((state ? state->Value0x1A0 : 0) << 4)) >> 4;
        const int memberY = (destination.Y - rootOffsetY + ((state ? state->Value0x1A4 : 0) << 4)) >> 4;
        const int memberLevel = LotGeometry::OffsetLevel(
            destination.Height, (state ? state->Value0x1A8.value_or(0) : 0) - rootOffsetLevel);
        if (memberX < 1 || memberY < 1 || memberX >= LotFloors::Size - 1 || memberY >= LotFloors::Size - 1 ||
            memberLevel < 1)
            return false;

        const auto placementFlags = static_cast<std::uint16_t>((*member)[ObjectData::PlacementFlags]);
        if (memberLevel <= maxPrepStory || LotGeometry::IsBasement(memberLevel)) {
            auto& tools = ensureLevelTools(memberLevel);
            if ((placementFlags & 1) == 0 && tools.Floors.At(memberX, memberY) != 0) {
                auto erased = false;
                if (!tools.Tool->Tile(memberX, memberY, 0, erased) || !erased) return false;
                anyChanged = true;
            }
            if (memberLevel > 1 && (placementFlags & 0x200) == 0 && tools.Floors.At(memberX, memberY) == 0) {
                auto added = false;
                if (!lotTiles.Buildable(memberX, memberY, memberLevel) ||
                    !tools.Tool->Tile(memberX, memberY, 1, added) || !added)
                    return false;
                anyChanged = true;
            }
        } else if ((placementFlags & 0x200) == 0) {
            return false;
        }
    }

    if (!anyChanged) return false;
    auto pending = 0;
    for (const auto& [level, tools] : levels) pending += tools->Tool->Pending();
    netFloorCost = pending;
    std::shared_ptr<const IffFile> nextLot = currentLot;
    for (const auto& [level, tools] : levels) {
        const auto withFloors = tools->Floors.WriteTo(*nextLot);
        nextLot = std::make_shared<IffFile>(tools->Walls.WriteTo(withFloors));
    }
    updatedLot = std::make_shared<IffFile>(LotTiles::RefreshStructuralFlags(pool.WriteTo(*nextLot), &current.WalkOrder));
    return true;
}

int SimulationServer::ObjectBuildModeType(XObject& item) {
    if (HasField(item, ObjdField::RoomSort) && DefinitionField(item, ObjdField::RoomSort) != 0) return 0;
    if (HasField(item, ObjdField::BuildModeType)) {
        const int direct = item.Definition[static_cast<std::size_t>(ObjdField::BuildModeType)];
        if (direct >= 1 && direct <= 7) return direct;
    }
    if (item.TypeRecord) {
        const int alternative = item.TypeRecord->AutonomyAlternativeTypeFlag;
        if (alternative >= 1 && alternative <= 7) return alternative;
    }
    const auto guid = static_cast<std::uint32_t>(item.TypeRecord ? item.TypeRecord->Key : 0);
    const auto objectEntry = registry ? registry->Find(guid) : nullptr;
    if (!objectEntry) return 0;
    if (objectEntry->Definition[ObjdField::RoomSort] != 0) return 0;
    int buildMode = static_cast<std::int16_t>(objectEntry->Definition[ObjdField::BuildModeType]);
    if (buildMode >= 1 && buildMode <= 7) return buildMode;
    if (objectEntry->Definition[ObjdField::MasterId] != 0) {
        const auto alternative = registry->FindAlternativeType(*objectEntry);
        if (alternative && alternative->Definition[ObjdField::RoomSort] == 0)
            buildMode = static_cast<std::int16_t>(alternative->Definition[ObjdField::BuildModeType]);
    }
    return buildMode >= 1 && buildMode <= 7 ? buildMode : 0;
}

std::shared_ptr<const SimsEngine::Content::ObjectEntry> SimulationServer::ResolveCatalogEntry(World& current,
                                                                                              XObject& item) {
    if (!registry) return nullptr;
    const auto members = MultiTileMembers(current, &item);
    const auto* lead = members.empty() ? &item : members.front();
    const auto guid = static_cast<std::uint32_t>(lead->TypeRecord ? lead->TypeRecord->Key
                                                 : item.TypeRecord ? item.TypeRecord->Key : 0);
    const auto entry = registry->Find(guid);
    if (!entry) return nullptr;
    const auto alternative = registry->FindAlternativeType(*entry);
    return alternative ? alternative : entry;
}

std::string SimulationServer::ObjectCatalogName(World& current, XObject& item) {
    if (const auto masterEntry = ResolveCatalogEntry(current, item)) {
        const auto title = masterEntry->CatalogString(0, language);
        if (title && !title->empty()) return *title;
    }
    const auto members = MultiTileMembers(current, &item);
    const auto* lead = members.empty() ? &item : members.front();
    const auto name = [](const XObject& object) {
        return object.TypeRecord ? object.TypeRecord->CatalogName.value_or("") : std::string();
    };
    const auto leadName = name(*lead);
    return !leadName.empty() ? leadName : name(item);
}

Json SimulationServer::ObjectDisposePreview(World& current, XObject& item) {
    if (const auto masterEntry = ResolveCatalogEntry(current, item)) {
        auto preview = ObjectCatalog::PagePicture(*masterEntry, true, SceneDirectory(), game);
        if (!preview.IsNull()) return preview;
    }
    const auto guid = static_cast<std::uint32_t>(item.TypeRecord ? item.TypeRecord->Key : 0);
    if (registry) {
        if (const auto entry = registry->Find(guid)) {
            auto preview = ObjectCatalog::PagePicture(*entry, true, SceneDirectory(), game);
            if (!preview.IsNull()) return preview;
        }
    }
    return images ? images->ItemIcon(guid) : Json();
}

void SimulationServer::FlushPendingLotUpdates(World& current) {
    for (auto pass = 0; pass < 2; pass++) {
        current.AdvanceSimulationTick(SimulationClockControl{0, 0, 0}, 0, current.Clock.Ticks);
        LogNewThreadErrors();
    }
}

bool SimulationServer::TryResolveStairUpperLandingDestination(World& current, XObject* lead,
                                                              const std::vector<XObject*>& members,
                                                              ObjectPosition hoveredDestination,
                                                              ObjectPosition& resolvedDestination,
                                                              XObject*& referenceObject, int& referenceSlot) {
    resolvedDestination = hoveredDestination;
    referenceObject = nullptr;
    referenceSlot = -1;
    if (members.size() < 2 || !LevelExists(LotGeometry::OffsetLevel(hoveredDestination.Height, -1), Stories()))
        return false;

    const auto& rootState = lead->SavedMultiTileState;
    const int rootOffsetX = rootState ? rootState->Value0x1A0 : 0;
    const int rootOffsetY = rootState ? rootState->Value0x1A4 : 0;
    const int rootOffsetLevel = rootState ? rootState->Value0x1A8.value_or(0) : 0;

    for (auto* member : members) {
        const auto& state = member->SavedMultiTileState;
        if (!state) continue;
        if (state->Value0x1A8.value_or(0) - rootOffsetLevel != 1) continue;
        if ((static_cast<std::uint16_t>((*member)[ObjectData::PlacementFlags]) & 2) != 0) continue;

        const int dx = (state->Value0x1A0 - rootOffsetX) << 4;
        const int dy = (state->Value0x1A4 - rootOffsetY) << 4;
        const ObjectPosition candidate{hoveredDestination.X - dx, hoveredDestination.Y - dy,
                                       LotGeometry::OffsetLevel(hoveredDestination.Height, -1)};
        if (candidate.X < 0 || candidate.Y < 0 || candidate.X >= LotWidth() * 16 || candidate.Y >= LotHeight() * 16)
            continue;
        if (current.CanPlaceObjectFromEditor(lead, candidate, referenceObject, referenceSlot)) {
            resolvedDestination = candidate;
            return true;
        }
    }

    return false;
}

bool SimulationServer::TryResolveStairUpperLandingWithFloorPrep(
    World& current, const FilePointer& currentLot, XObject* lead, const std::vector<XObject*>& members,
    ObjectPosition hoveredDestination, ObjectPosition& resolvedDestination, FilePointer& updatedLot, int& netFloorCost) {
    resolvedDestination = hoveredDestination;
    updatedLot = currentLot;
    netFloorCost = 0;
    if (members.size() < 2 || !LevelExists(LotGeometry::OffsetLevel(hoveredDestination.Height, -1), Stories()))
        return false;

    const auto& rootState = lead->SavedMultiTileState;
    const int rootOffsetX = rootState ? rootState->Value0x1A0 : 0;
    const int rootOffsetY = rootState ? rootState->Value0x1A4 : 0;
    const int rootOffsetLevel = rootState ? rootState->Value0x1A8.value_or(0) : 0;
    const auto start = hoveredDestination;

    for (auto* member : members) {
        const auto& state = member->SavedMultiTileState;
        if (!state) continue;
        if (state->Value0x1A8.value_or(0) - rootOffsetLevel != 1) continue;
        if ((static_cast<std::uint16_t>((*member)[ObjectData::PlacementFlags]) & 2) != 0) continue;

        const int dx = (state->Value0x1A0 - rootOffsetX) << 4;
        const int dy = (state->Value0x1A4 - rootOffsetY) << 4;
        const ObjectPosition candidate{start.X - dx, start.Y - dy, LotGeometry::OffsetLevel(start.Height, -1)};
        if (candidate.X < 0 || candidate.Y < 0 || candidate.X >= LotWidth() * 16 || candidate.Y >= LotHeight() * 16)
            continue;
        FilePointer candidateLot;
        auto candidateCost = 0;
        if (!TryPrepareFireplaceFloors(current, currentLot, lead, members, candidate, candidateLot, candidateCost))
            continue;
        auto placeable = false;
        try {
            RefreshWorldRoomMaps(current, *candidateLot);
            XObject* referenceObject = nullptr;
            auto referenceSlot = -1;
            placeable = current.CanPlaceObjectFromEditor(lead, candidate, referenceObject, referenceSlot);
        } catch (...) {
            RefreshWorldRoomMaps(current, *currentLot);
            throw;
        }
        RefreshWorldRoomMaps(current, *currentLot);
        if (placeable) {
            resolvedDestination = candidate;
            updatedLot = candidateLot;
            netFloorCost = candidateCost;
            return true;
        }
    }

    return false;
}

std::map<int, std::shared_ptr<RoomMap>> SimulationServer::ReadRoomMaps(const IffFile& currentLot) {
    const auto minLevels = std::min(
        LotGeometry::MaxSupportedStories,
        std::max(2, LotTiles::BuiltStories(currentLot, world != nullptr ? &world->WalkOrder : nullptr) + 1));
    if (world != nullptr) {
        auto& current = *world;
        current.RoomManagerRecordsLoaded = false;
        current.LotRoomMaps.Clear();
        current.LotRoomLightMaps.Clear();
        current.PersonRoomMotiveEntries.Clear();
        const auto simVersion =
            std::max(current.SavedSimulationState ? current.SavedSimulationState->Version() : 0, 0x35);
        current.PlacementEligibilityGrids.Set(1, SavedLotObjectLoader::ReadPlacementEligibilityGrid(currentLot, simVersion));
    }
    const auto maps = SavedLotObjectLoader::ReadRoomMaps(
        currentLot,
        world != nullptr && world->SavedSimulationState ? world->SavedSimulationState->Version() : 0, minLevels);
    std::map<int, std::shared_ptr<RoomMap>> result;
    for (const auto& [level, map] : maps) result.emplace(level, map);
    return result;
}

void SimulationServer::RefreshWorldRoomMaps(World& current, const IffFile& currentLot) {
    current.LotTerrain = currentLot.Find(ResourceType::Parse("Arry"), 0) != nullptr
        ? std::make_shared<SimsEngine::World::LotTerrain>(SimsEngine::World::LotTerrain::Read(currentLot))
        : nullptr;
    current.LotFoundation =
        std::make_shared<SimsEngine::World::LotFoundation>(SimsEngine::World::LotFoundation::Read(currentLot));
    current.LotTileFlags = std::make_shared<LotTiles>(EffectiveLotTiles(currentLot, &current));
    World::RoomMaps maps;
    for (const auto& [level, map] : ReadRoomMaps(currentLot)) maps.Set(level, map);
    current.LoadRoomMaps(maps);
    current.RefreshSavedPortalWallStyles();
    if (!LevelExists(viewLevel, Stories())) {
        viewLevel = FallbackViewLevel(Stories());
        ClearCutaway();
    }
}

void SimulationServer::ClearBuildHistory() {
    undoStack.clear();
    redoStack.clear();
    liveTokens.clear();
}

XObject* SimulationServer::CreateAndPlaceBuildObject(World& current, std::uint32_t guid, ObjectPosition destination,
                                                     std::uint8_t directionFlag, const FilePointer& lotWithFloors) {
    const auto direction = DirectionFromFlag(directionFlag);
    std::optional<std::vector<XObject*>> group;
    XObject* item = nullptr;
    const auto previousLot = lot;
    const auto savedTypes = current.BeginSavedObjectTypeRegistrationScope();
    try {
        if (current.ObjectGroupFactory) group = current.ObjectGroupFactory(static_cast<int>(guid));
        if (group && group->empty()) throw Base::ArgumentException("Object group could not be created");
        if (group) {
            item = group->front();
        } else {
            item = current.ObjectFactory ? current.ObjectFactory(static_cast<int>(guid)) : nullptr;
            if (item == nullptr) throw Base::ArgumentException("Object definition could not be loaded");
            item->Position = ObjectPosition{-16, -16, destination.Height};
            current.Add(item);
            current.InitializeCreatedObject(item);
        }
        const auto members = group ? *group : std::vector<XObject*>{item};
        current.FaceCreatedObject(item, members, direction);
        // Validate against current lot first so portal wall state stays intact; only swap lotWithFloors if placement fails.
        XObject* referenceObject = nullptr;
        auto referenceSlot = -1;
        if (!current.CanPlaceObjectFromEditor(item, destination, referenceObject, referenceSlot)) {
            if (lotWithFloors && lot != lotWithFloors) {
                lot = lotWithFloors;
                RefreshWorldRoomMaps(current, *lotWithFloors);
                if (!current.CanPlaceObjectFromEditor(item, destination, referenceObject, referenceSlot))
                    throw Base::InvalidOperationException("Object cannot be placed at that position");
            } else {
                throw Base::InvalidOperationException("Object cannot be placed at that position");
            }
        }
        current.PlaceCreatedObjectFromEditor(item, destination, referenceObject, referenceSlot);
        ApplyPortalWallEdits(CapturePortalWallEdits(current, item, false));
        savedTypes->Commit();
        return item;
    } catch (...) {
        if (previousLot && lot != previousLot) {
            lot = previousLot;
            RefreshWorldRoomMaps(current, *previousLot);
        }
        if (group && !group->empty()) current.RemoveCreatedObjectGroup(group->front());
        else if (item != nullptr) current.Remove(item->Id);
        throw;
    }
}

Json SimulationServer::RoofSettings(const Json& request) {
    if (world == nullptr || !lot) throw Base::InvalidOperationException(NoLot);
    auto& current = *world;
    const auto currentLot = lot;
    if (speed != 0) throw Base::InvalidOperationException("Pause the simulation before editing architecture");
    auto* budget = dynamic_cast<FamilyBudget*>(current.FamilyBudget);
    if (budget == nullptr || (!budget->ActiveFamily() && current[SimulationGlobal::SimlessBuildMode] == 0))
        throw Base::InvalidOperationException("Architecture editing requires an active household");
    auto roof = LotRoof::Read(*currentLot);
    const auto styles = LotRoof::Styles(game);
    auto changed = false;
    if (const auto* styleValue = request.Find("style")) {
        std::optional<std::string> name;
        if (styleValue->IsNumber()) {
            const auto index = styleValue->TryInt32();
            if (index && *index >= 0 && *index < static_cast<int>(styles.size()))
                name = styles[static_cast<std::size_t>(*index)];
        } else if (styleValue->IsString()) {
            const auto wanted = Lower(styleValue->GetString());
            for (const auto& style : styles)
                if (Lower(style) == wanted) {
                    name = style;
                    break;
                }
        }
        if (!name) throw Base::ArgumentException("Roof style is not installed");
        changed |= roof.SetStyle(*name);
    }
    const auto finite = [](const Json& value) {
        const auto number = value.IsNumber() ? value.TrySingle() : std::nullopt;
        if (!number || !Base::IsFinite(*number)) throw Base::ArgumentException("Roof pitch must be a finite number");
        return *number;
    };
    if (const auto* pitchValue = request.Find("pitch")) changed |= roof.SetPitch(finite(*pitchValue));
    auto plan = LotRoofPlan::Read(*currentLot);
    auto planChanged = false;
    const auto choice = [](const Json& value, int maximum, const char* message) {
        const auto number = value.IsNumber() ? value.TryInt32() : std::nullopt;
        if (!number || *number < 0 || *number > maximum) throw Base::ArgumentException(message);
        return *number;
    };
    if (const auto* value = request.Find("auto"))
        planChanged |= plan.SetAuto(static_cast<AutoRoofStyle>(
            choice(*value, static_cast<int>(AutoRoofStyle::None), "Unknown automatic roof style")));
    if (const auto* value = request.Find("trim"))
        planChanged |= plan.SetTrim(
            static_cast<RoofTrim>(choice(*value, static_cast<int>(RoofTrim::Thick), "Unknown roof trim")));
    if (const auto* value = request.Find("trimColor"))
        planChanged |= plan.SetTrimColor(static_cast<RoofTrimColor>(
            choice(*value, static_cast<int>(RoofTrimColor::White), "Unknown roof trim colour")));
    auto erased = 0;
    auto charge = 0;
    std::optional<std::string> refusal;
    const auto selectionBefore = roofSelection;
    const auto flag = [](const Json& object, const char* name) {
        const auto* value = object.Find(name);
        return value != nullptr && value->kind() == Json::Kind::True;
    };
    if (flag(request, "bake")) {
        std::vector<DrawnRoof> generated;
        const auto stories = Stories();
        for (auto level = 1; level <= stories; level++) {
            for (auto piece : RoofFootprint::AutoRoofs(*currentLot, level, current.WalkOrder, AutoRoofStyle::Gable)) {
                piece.Pitch = roof.Pitch();
                generated.push_back(piece);
            }
        }
        const auto autoChanged = plan.SetAuto(AutoRoofStyle::None);
        const auto baked = plan.Bake(generated) > 0;
        planChanged |= autoChanged || baked;
        roofSelection.reset();
    }
    if (const auto* pickValue = request.Find("pick"))
        roofSelection = pickValue->IsArray() ? PickRoof(*currentLot, plan, *pickValue, roof.Pitch()) : std::nullopt;
    if (const auto* editValue = request.Find("edit"); editValue != nullptr && editValue->IsObject()) {
        std::optional<DrawnRoof> old;
        if (roofSelection) old = plan.Find(*roofSelection);
        if (!old) throw Base::InvalidOperationException("Select a roof first");
        if (flag(*editValue, "delete")) {
            charge -= DormerWindowPrice(old->Window);
            planChanged |= plan.Remove(*old);
            erased = 1;
            roofSelection.reset();
        } else {
            auto updated = *old;
            if (const auto* piecePitch = editValue->Find("pitch")) {
                const auto value = finite(*piecePitch);
                if (old->Shape == RoofShape::Dormer) refusal = "Dormers follow the pitch of the roof they sit on.";
                else updated.Pitch = std::clamp(value, 0.0f, LotRoof::MaxPitch);
            }
            if (const auto* turnValue = editValue->Find("turn")) {
                const auto steps = turnValue->IsNumber() ? turnValue->TryInt32() : std::nullopt;
                if (!steps) throw Base::ArgumentException("Roof turn must be a whole number");
                const auto count = DrawnRoof::FacingCount(old->Shape);
                if (old->Shape != RoofShape::Dormer)
                    updated.Facing = ((updated.Facing + *steps) % count + count) % count;
            }
            if (const auto* edgeValue = editValue->Find("edge"))
                updated.Edge = static_cast<RoofEdge>(
                    choice(*edgeValue, static_cast<int>(RoofEdge::White), "Unknown roof trim"));
            planChanged |= plan.Replace(*old, updated);
            roofSelection = updated;
        }
    }
    if (const auto* eraseValue = request.Find("erase"); eraseValue != nullptr && eraseValue->IsObject()) {
        const auto area = ReadRoofRectangle(*eraseValue, RoofShape::Gable);
        for (const auto& gone : plan.Overlapping(area.Level, area.X, area.Y, area.Width, area.Depth))
            charge -= DormerWindowPrice(gone.Window);
        erased = plan.Erase(area.Level, area.X, area.Y, area.Width, area.Depth);
        planChanged |= erased > 0;
    }
    if (const auto* drawValue = request.Find("draw"); drawValue != nullptr && drawValue->IsObject()) {
        auto drawn = ReadRoofRectangle(*drawValue, std::nullopt);
        if (drawn.Shape != RoofShape::Dormer) {
            refusal = RoofSupportRefusal(*currentLot, drawn);
            if (!refusal) {
                drawn.Pitch = roof.Pitch();
                planChanged |= plan.Add(drawn);
            }
        } else {
            const auto placed = PlaceDormer(currentLot, plan, drawn, ReadDormerWindow(*drawValue), roof.Pitch());
            refusal = placed.Refusal;
            if (placed.Roof) {
                const auto cost = DormerWindowPrice(placed.Roof->Window) -
                                  (placed.Replaced ? DormerWindowPrice(placed.Replaced->Window) : 0);
                if (cost > 0 && cost > budget->ReadFamilyBudget()) {
                    refusal = "You can't afford that window.";
                } else {
                    const auto added = placed.Replaced ? plan.Replace(*placed.Replaced, *placed.Roof)
                                                       : plan.Add(*placed.Roof);
                    if (added) charge += cost;
                    planChanged |= added;
                }
            }
        }
    }
    auto previewChanged = false;
    if (const auto* previewValue = request.Find("preview")) {
        const auto hadPrevious = roofPreview.has_value();
        if (previewValue->IsObject()) {
            auto previewPlan = LotRoofPlan::Read(*currentLot);
            const auto erasing = flag(*previewValue, "erase");
            auto ghost = ReadRoofRectangle(*previewValue,
                                           erasing ? std::optional<RoofShape>(RoofShape::Gable) : std::nullopt);
            DormerPlacement placed;
            if (!erasing && ghost.Shape == RoofShape::Dormer)
                placed = PlaceDormer(currentLot, previewPlan, ghost, ReadDormerWindow(*previewValue), roof.Pitch());
            refusal = erasing ? std::nullopt
                : ghost.Shape == RoofShape::Dormer ? placed.Refusal
                : RoofSupportRefusal(*currentLot, ghost);
            std::vector<DrawnRoof> doomed;
            if (erasing)
                for (const auto& roofPiece :
                     previewPlan.Overlapping(ghost.Level, ghost.X, ghost.Y, ghost.Width, ghost.Depth))
                    doomed.push_back(roofPiece);
            const auto hovering = flag(*previewValue, "hover");
            const auto refused = !erasing && !hovering && refusal.has_value();
            if (erasing ? doomed.empty()
                        : (ghost.Shape == RoofShape::Dormer && !placed.Roof) || (hovering && roofSelection)) {
                roofPreview.reset();
                previewChanged = hadPrevious;
            } else {
                if (placed.Roof && placed.Replaced) {
                    ghost = *placed.Roof;
                    previewPlan.Replace(*placed.Replaced, ghost);
                } else if (placed.Roof) {
                    ghost = *placed.Roof;
                    previewPlan.Add(ghost);
                } else if (!erasing) {
                    ghost.Pitch = roof.Pitch();
                    previewPlan.Add(ghost);
                }
                FilePointer previewLot = std::make_shared<IffFile>(
                    erasing ? LotRoofPlan::WithErasing(*currentLot, doomed)
                            : LotRoofPlan::WithGhost(previewPlan.WriteTo(*currentLot), ghost));
                if (refused) previewLot = std::make_shared<IffFile>(LotRoofPlan::WithErasing(*previewLot, {ghost}));
                auto keyRoof = ghost;
                if (erasing) keyRoof.Facing = -1;
                previewChanged = !roofPreview || roofPreview->Base != currentLot || !(roofPreview->Roof == keyRoof) ||
                                 roofPreview->Pitch != roof.Pitch() || roofPreview->Style != roof.Style() ||
                                 roofPreview->Refused != refused;
                if (previewChanged)
                    roofPreview = RoofPreviewCache{currentLot, previewLot, keyRoof, roof.Pitch(), roof.Style(), refused};
            }
        } else {
            roofPreview.reset();
            previewChanged = hadPrevious;
        }
    }
    if (changed || planChanged) {
        FilePointer updated = planChanged ? std::make_shared<IffFile>(plan.WriteTo(*currentLot)) : currentLot;
        if (changed) updated = std::make_shared<IffFile>(roof.WriteTo(*updated));
        if (charge != 0) budget->AlterFamilyBudget(WallpaperTool::ExpenseCategory, charge);
        auto edit = std::make_unique<ArchitectureEdit>();
        edit->Before = currentLot;
        edit->After = updated;
        edit->Cost = charge;
        undoStack.push_back(std::move(edit));
        redoStack.clear();
        lot = updated;
        lotValuationEdited = true;
        roofPreview.reset();
    }
    previewChanged |= roofSelection != selectionBefore;
    auto styleIndex = 0;
    for (std::size_t i = 0; i < styles.size(); i++)
        if (Lower(styles[i]) == Lower(roof.Style())) {
            styleIndex = static_cast<int>(i);
            break;
        }
    return Json::Object({{"applied", true},
                         {"changed", changed || planChanged},
                         {"previewChanged", previewChanged},
                         {"roofSelected", SelectedRoofState()},
                         {"erased", erased},
                         {"roofStyle", roof.Style()},
                         {"roofStyleIndex", styleIndex},
                         {"roofPitch", roof.Pitch()},
                         {"roofAuto", static_cast<int>(plan.Shown())},
                         {"roofTrim", static_cast<int>(plan.Trim())},
                         {"roofTrimColor", static_cast<int>(plan.TrimColor())},
                         {"refusal", refusal ? Json(*refusal) : Json()},
                         {"charge", charge},
                         {"budget", budget->ReadFamilyBudget()},
                         {"canUndo", !undoStack.empty()},
                         {"canRedo", !redoStack.empty()}});
}

std::optional<DrawnRoof> SimulationServer::SelectedRoof() const {
    if (!roofSelection || !lot) return std::nullopt;
    return LotRoofPlan::Read(*lot).Find(*roofSelection);
}

Json SimulationServer::SelectedRoofState() const {
    const auto chosen = SelectedRoof();
    if (!chosen || !lot) return Json();
    return Json::Object({{"shape", static_cast<int>(chosen->Shape)},
                         {"pitch", chosen->Pitch ? *chosen->Pitch : LotRoof::Read(*lot).Pitch()},
                         {"edge", chosen->Edge ? Json(static_cast<int>(*chosen->Edge)) : Json()}});
}

SimulationServer::FilePointer SimulationServer::SelectionLot(const FilePointer& current) {
    const auto chosen = SelectedRoof();
    if (!chosen) return nullptr;
    if (roofSelectionLot && roofSelectionLot->Base == current && roofSelectionLot->Roof == *chosen)
        return roofSelectionLot->Lot;
    const FilePointer marked = std::make_shared<IffFile>(LotRoofPlan::WithSelection(*current, *chosen));
    roofSelectionLot = RoofSelectionLotCache{current, *chosen, marked};
    return marked;
}

std::optional<DrawnRoof> SimulationServer::PickRoof(const IffFile& currentLot, const LotRoofPlan& plan,
                                                    const Json& samples, float lotPitch) {
    constexpr float StoryHeight = 2.95f;
    auto count = 0;
    // RoofCoverage caches by file identity, so the caller's lot is the one passed on.
    for (const auto& sample : samples.Items()) {
        if (++count > 256) break;
        if (!sample.IsArray() || sample.Items().size() != 3) throw Base::ArgumentException("Roof pick sample is invalid");
        const auto x = sample.Items()[0].TryInt32();
        const auto y = sample.Items()[1].TryInt32();
        const auto altitude = sample.Items()[2].TrySingle();
        if (!x || !y || !altitude) throw Base::ArgumentException("Roof pick sample is invalid");
        std::optional<DrawnRoof> best;
        auto bestTop = -std::numeric_limits<float>::infinity();
        for (auto level = Stories(); level >= 1; level--) {
            const float floor = static_cast<float>(level) * StoryHeight;
            if (floor > *altitude + 0.05f) continue;
            auto* coverage = RoofCoverage(lot, level);
            if (coverage == nullptr) continue;
            for (const auto& candidate : plan.OnLevel(level)) {
                const auto height = coverage->SurfaceHeight(candidate, static_cast<float>(*x) + 0.5f,
                                                            static_cast<float>(*y) + 0.5f, lotPitch);
                if (!height) continue;
                const float top = floor + *height;
                if (top >= *altitude - 0.2f && top > bestTop) {
                    best = candidate;
                    bestTop = top;
                }
            }
            if (best) return best;
        }
    }
    static_cast<void>(currentLot);
    return std::nullopt;
}

LotRoofCoverage* SimulationServer::RoofCoverage(const FilePointer& currentLot, int level) {
    if (!roofCoverage || roofCoverage->Lot != currentLot) {
        static const std::vector<XObject*> none;
        RoofCoverageCache cache{currentLot, {}};
        for (auto& [builtLevel, coverage] :
             LotRoofCoverage::Build(*currentLot, Stories(), world != nullptr ? world->WalkOrder : none))
            cache.Levels.emplace(builtLevel, coverage);
        roofCoverage = std::move(cache);
    }
    const auto found = roofCoverage->Levels.find(level);
    return found != roofCoverage->Levels.end() ? found->second.get() : nullptr;
}

SimulationServer::DormerPlacement SimulationServer::PlaceDormer(const FilePointer& currentLot, const LotRoofPlan& plan,
                                                                const DrawnRoof& target, std::uint32_t window,
                                                                float pitch) {
    auto* coverage = RoofCoverage(currentLot, target.Level);
    std::optional<DrawnRoof> existing;
    if (window != 0) existing = plan.DormerAt(target.Level, target.X, target.Y);
    std::optional<DrawnRoof> found = existing;
    if (!found && coverage != nullptr) found = coverage->PlaceDormer(target.Level, target.X, target.Y, pitch);
    if (!found || coverage == nullptr) return {};
    auto dormer = *found;
    if (!dormer.Pitch) dormer.Pitch = pitch;
    if (window == 0) return {dormer, std::nullopt, std::nullopt};
    if (existing && existing->Window == window) return {};
    const auto size = DormerWindowSize(window);
    if (!size) return {std::nullopt, std::nullopt, "Only windows can go in a dormer."};
    const auto rise = coverage->DormerRiseForWindow(dormer, pitch, size->first, size->second);
    if (!rise)
        return {std::nullopt, std::nullopt,
                size->first > RoofShapeMesh::WallPixelsPerTile + RoofShapeMesh::WindowOverhangPixels * 2
                    ? "That window is too wide for a dormer."
                    : "That window is too tall for a dormer on this roof."};
    dormer.Window = window;
    dormer.Rise = *rise;
    return {dormer, existing, std::nullopt};
}

std::uint32_t SimulationServer::ReadDormerWindow(const Json& value) {
    const auto* field = value.Find("window");
    const auto guid = field != nullptr && field->IsNumber() ? field->TryInt64() : std::nullopt;
    return guid && *guid >= 0 && *guid <= UINT32_MAX ? static_cast<std::uint32_t>(*guid) : 0;
}

std::optional<ObjectCatalogEntry> SimulationServer::DormerWindowEntry(std::uint32_t guid) {
    if (guid == 0 || !registry) return std::nullopt;
    const auto entry = registry->Find(guid);
    if (!entry) return std::nullopt;
    auto item = ObjectCatalog::TryGetEntry(entry, language, CurrentCatalogLotType());
    if (!item || (item->Categories & (1 << OriginalWindowCategory)) == 0) return std::nullopt;
    return item;
}

int SimulationServer::DormerWindowPrice(std::uint32_t guid) {
    const auto entry = DormerWindowEntry(guid);
    return entry ? entry->Price : 0;
}

std::optional<std::pair<int, int>> SimulationServer::DormerWindowSize(std::uint32_t guid) {
    if (const auto cached = dormerWindowSizes.find(guid); cached != dormerWindowSizes.end()) return cached->second;
    std::optional<std::pair<int, int>> size;
    if (const auto item = DormerWindowEntry(guid)) {
        if (const auto art = ObjectCatalog::RenderWallObject(*item->Source)) {
            const auto& [width, height, canvas] = *art;
            if (const auto flat = SceneExporter::FlattenWallObject(canvas, width, height))
                size = std::pair{flat->Width, flat->Height};
        }
    }
    dormerWindowSizes[guid] = size;
    return size;
}

std::optional<std::string> SimulationServer::RoofSupportRefusal(const IffFile& file, const DrawnRoof& roof) {
    if (!LotWalls::HasStoredArray(file, roof.Level)) return "Roofs need walls underneath to hold them up.";
    auto walls = LotWalls::Read(file, roof.Level);
    const auto rooms = RoomMap::Build(file, roof.Level, LotWalls::Size, LotWalls::Size);
    const auto enclosed = [&](std::uint16_t room) { return room != RoomMap::NoRoom && !rooms.IsOutside(room); };
    auto supported = 0;
    std::vector<std::pair<int, int>> indoors;
    std::vector<std::pair<int, int>> walled;
    for (auto y = roof.Y; y < roof.Bottom(); y++) {
        for (auto x = roof.X; x < roof.Right(); x++) {
            auto inside = enclosed(rooms.RoomAt(x, y));
            if (!inside) {
                const auto pair = rooms.AdjacentRoomsAtTile(x, y);
                inside = pair && (enclosed(pair->first) || enclosed(pair->second));
            }
            if (inside) indoors.emplace_back(x, y);
            else if (walls.At(x, y)[0] != 0) walled.emplace_back(x, y);
            else continue;
            supported++;
        }
    }
    if (supported * 2 < roof.Width * roof.Depth) return "Roofs need walls underneath to hold them up.";
    const auto& held = !indoors.empty() ? indoors : walled;
    if (held.empty()) throw Base::InvalidOperationException("Sequence contains no elements");
    auto minX = held.front().first, maxX = minX, minY = held.front().second, maxY = minY;
    for (const auto& [x, y] : held) {
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
        minY = std::min(minY, y);
        maxY = std::max(maxY, y);
    }
    if (roof.X < minX - RoofOverhang || roof.Y < minY - RoofOverhang || roof.Right() - 1 > maxX + RoofOverhang ||
        roof.Bottom() - 1 > maxY + RoofOverhang)
        return "Roofs can't reach this far past the walls.";
    return std::nullopt;
}

DrawnRoof SimulationServer::ReadRoofRectangle(const Json& value, std::optional<RoofShape> fixedShape) {
    const auto field = [&](const char* name) {
        const auto* element = value.Find(name);
        const auto number = element != nullptr && element->IsNumber() ? element->TryInt32() : std::nullopt;
        if (!number) throw Base::ArgumentException(std::string("Roof rectangle needs a whole-number ") + name);
        return *number;
    };
    const auto optionalField = [&](const char* name, int fallback) {
        const auto* element = value.Find(name);
        const auto number = element != nullptr && element->IsNumber() ? element->TryInt32() : std::nullopt;
        return number.value_or(fallback);
    };
    const auto x = field("x");
    const auto y = field("y");
    const auto width = field("width");
    const auto depth = field("depth");
    const auto level = field("level");
    const auto shapeIndex = fixedShape ? static_cast<int>(*fixedShape) : field("shape");
    if (shapeIndex < 0 || shapeIndex > static_cast<int>(RoofShape::Dormer))
        throw Base::ArgumentException("Unknown roof shape");
    const auto shape = static_cast<RoofShape>(shapeIndex);
    const auto facing = optionalField("facing", DrawnRoof::DefaultFacing(shape, width, depth));
    if (facing < 0 || facing >= DrawnRoof::FacingCount(shape))
        throw Base::ArgumentException("Roof facing is out of range");
    if (!LevelExists(level, Stories())) throw Base::ArgumentException("Roofs must sit on a built story");
    if (width < 1 || depth < 1 || x < 1 || y < 1 || CheckedAdd(x, width) > LotWidth() - 1 ||
        CheckedAdd(y, depth) > LotWidth() - 1)
        throw Base::ArgumentException("Roofs must stay inside the lot");
    DrawnRoof roof;
    roof.Level = level;
    roof.X = x;
    roof.Y = y;
    roof.Width = width;
    roof.Depth = depth;
    roof.Shape = shape;
    roof.Facing = facing;
    return roof;
}

Json SimulationServer::ArchitectureHistory(bool undo) {
    if (world == nullptr) throw Base::InvalidOperationException(NoLot);
    auto& current = *world;
    if (speed != 0) throw Base::InvalidOperationException("Pause the simulation before editing architecture");
    auto* budget = dynamic_cast<FamilyBudget*>(current.FamilyBudget);
    if (budget == nullptr || (!budget->ActiveFamily() && current[SimulationGlobal::SimlessBuildMode] == 0))
        throw Base::InvalidOperationException("Architecture editing requires an active household");
    auto& source = undo ? undoStack : redoStack;
    const char* command = undo ? "UNDO" : "REDO";
    if (source.empty())
        return Json::Object({{"applied", false},
                             {"command", command},
                             {"canUndo", !undoStack.empty()},
                             {"canRedo", !redoStack.empty()},
                             {"budget", budget->ReadFamilyBudget()}});
    auto* edit = source.back().get();
    const auto charge = undo ? -edit->Charge() : edit->Charge();
    if (charge > 0 && charge > budget->ReadFamilyBudget())
        return Json::Object({{"applied", false},
                             {"command", command},
                             {"insufficientFunds", true},
                             {"canUndo", !undoStack.empty()},
                             {"canRedo", !redoStack.empty()},
                             {"budget", budget->ReadFamilyBudget()}});
    const auto leadOf = [&](XObject* created) {
        const auto members = MultiTileMembers(current, created);
        return members.empty() ? created : members.front();
    };
    const auto switchLot = [&](const FilePointer& target) {
        if (target && lot != target) {
            lot = target;
            RefreshWorldRoomMaps(current, *lot);
        }
    };
    const auto objectOf = [&](const Token& token) {
        auto* item = current.ObjectById(token->CurrentId);
        if (item == nullptr) throw Base::InvalidOperationException("Build-mode object is no longer on the lot");
        return item;
    };
    if (auto* arch = dynamic_cast<ArchitectureEdit*>(edit)) {
        const auto openings = arch->DemolishedOpenings && !arch->DemolishedOpenings->empty();
        if (!undo && openings) {
            for (const auto& rec : *arch->DemolishedOpenings) {
                if (auto* portal = current.ObjectById(rec.Token->CurrentId)) {
                    current.DemolishObject(portal, true);
                    liveTokens.erase(rec.Token->CurrentId);
                }
            }
        }
        lot = undo ? arch->Before : arch->After;
        lotValuationEdited = true;
        RefreshWorldRoomMaps(current, *lot);
        if (undo && openings) {
            for (const auto& rec : *arch->DemolishedOpenings) {
                ApplyPortalWallEdits(rec.ResetWallEdits);
                auto* created = CreateAndPlaceBuildObject(current, rec.Guid, rec.Position, rec.DirectionFlag, nullptr);
                auto* lead = leadOf(created);
                (*lead)[ObjectData::CurrentValue] = rec.SavedCurrentValue;
                rec.Token->CurrentId = lead->Id;
                liveTokens[lead->Id] = rec.Token;
            }
            lot = arch->Before;
            RefreshWorldRoomMaps(current, *lot);
        }
        if (openings) FlushPendingLotUpdates(current);
        if (charge != 0) budget->AlterFamilyBudget(7, charge);
    } else if (auto* buy = dynamic_cast<BuildBuyEdit*>(edit)) {
        if (undo) {
            current.DemolishObject(objectOf(buy->Token), true);
            liveTokens.erase(buy->Token->CurrentId);
            switchLot(buy->LotBefore);
        } else {
            auto* created =
                CreateAndPlaceBuildObject(current, buy->Guid, buy->Position, buy->DirectionFlag, buy->LotAfter);
            const auto* lead = leadOf(created);
            buy->Token->CurrentId = lead->Id;
            liveTokens[lead->Id] = buy->Token;
            switchLot(buy->LotAfter);
        }
        lotValuationEdited = true;
        if (charge != 0) budget->AlterFamilyBudget(7, charge);
        FlushPendingLotUpdates(current);
    } else if (auto* move = dynamic_cast<BuildMoveEdit*>(edit)) {
        auto* item = objectOf(move->Token);
        const auto targetPos = undo ? move->OldPosition : move->NewPosition;
        const auto targetDir = undo ? move->OldDirectionFlag : move->NewDirectionFlag;
        const auto targetLot = undo ? move->LotBefore : move->LotAfter;
        const auto stack = TreeRunner::CreateTransientStack(current, item);
        if (!current.MoveObjectFromEditor(item, targetPos, targetDir, *stack))
            throw Base::InvalidOperationException("Object cannot be placed at that position");
        switchLot(targetLot);
        lotValuationEdited = true;
        FlushPendingLotUpdates(current);
    } else if (auto* sell = dynamic_cast<BuildSellEdit*>(edit)) {
        if (undo) {
            auto* created =
                CreateAndPlaceBuildObject(current, sell->Guid, sell->Position, sell->DirectionFlag, sell->LotBefore);
            auto* lead = leadOf(created);
            (*lead)[ObjectData::CurrentValue] = sell->SavedCurrentValue;
            sell->Token->CurrentId = lead->Id;
            liveTokens[lead->Id] = sell->Token;
            switchLot(sell->LotBefore);
        } else {
            current.DemolishObject(objectOf(sell->Token), true);
            liveTokens.erase(sell->Token->CurrentId);
            switchLot(sell->LotAfter);
        }
        lotValuationEdited = true;
        if (charge != 0) budget->AlterFamilyBudget(7, charge);
        FlushPendingLotUpdates(current);
    }
    auto done = std::move(source.back());
    source.pop_back();
    (undo ? redoStack : undoStack).push_back(std::move(done));
    return Json::Object({{"applied", true},
                         {"command", command},
                         {"charge", charge},
                         {"canUndo", !undoStack.empty()},
                         {"canRedo", !redoStack.empty()},
                         {"budget", budget->ReadFamilyBudget()}});
}

void SimulationServer::PushArchitectureEdit(const FilePointer& before, const FilePointer& after, int charge) {
    auto edit = std::make_unique<ArchitectureEdit>();
    edit->Before = before;
    edit->After = after;
    edit->Cost = charge;
    undoStack.push_back(std::move(edit));
    redoStack.clear();
}

void SimulationServer::ApplyArchitectureLot(const FilePointer& updated) {
    lot = updated;
    lotValuationEdited = true;
    RefreshWorldRoomMaps(*world, *lot);
}

Json SimulationServer::ArchitectureBatch(const Json& request) {
    if (world == nullptr || !lot) throw Base::InvalidOperationException(NoLot);
    auto& current = *world;
    const auto currentLot = lot;
    if (speed != 0) throw Base::InvalidOperationException("Pause the simulation before editing architecture");
    if (current.HasVisibleBlockingDialog())
        throw Base::InvalidOperationException("Answer the active game dialog before editing architecture");
    auto* budget = dynamic_cast<FamilyBudget*>(current.FamilyBudget);
    if (budget == nullptr || (!budget->ActiveFamily() && current[SimulationGlobal::SimlessBuildMode] == 0))
        throw Base::InvalidOperationException("Architecture editing requires an active household");
    const auto* list = request.Find("commands");
    if (list == nullptr || !list->IsArray() || list->Items().size() > 4096)
        throw Base::ArgumentException("commands must be an array of at most 4096 entries");
    if (!floorCatalog) floorCatalog = std::make_unique<FloorCatalog>(FloorCatalog::Open(game, language));
    const auto price = floorCatalog->TerrainPrice();
    auto terrain = LotTerrain::Read(*currentLot);
    auto grass = LotGrass::Read(*currentLot);
    const auto lotTiles = EffectiveLotTiles(*currentLot, &current);
    const auto builtStoriesCount = LotTiles::BuiltStories(*currentLot, &current.WalkOrder);
    std::vector<LotFloors> allFloors;
    std::vector<LotWalls> allWalls;
    for (auto level = 1; level <= builtStoriesCount; level++) {
        allFloors.push_back(LotFloors::Read(*currentLot, level));
        allWalls.push_back(LotWalls::Read(*currentLot, level));
    }
    const auto pool = LotPool::Read(*currentLot);
    const auto water = LotWater::Read(*currentLot);
    TerrainTool tool(current, terrain, *budget, price, &lotTiles, &pool, &allFloors, &allWalls, &water);
    auto changed = 0;
    auto grassCost = 0;
    auto insufficient = false;
    for (const auto& item : list->Items()) {
        const auto number = [&](const char* name) {
            const auto* value = item.Find(name);
            const auto parsed = value != nullptr && value->IsNumber() ? value->TryInt32() : std::nullopt;
            if (!parsed) throw Base::ArgumentException(std::string(name) + " must be an integer");
            return *parsed;
        };
        const auto* commandValue = item.Find("command");
        const auto command = commandValue != nullptr && !commandValue->IsNull() ? commandValue->GetString() : std::string();
        if (command == "TERRAIN_RAISE") {
            const auto* pattern = item.Find("pattern");
            const auto patternValue = pattern != nullptr && pattern->IsNumber() ? pattern->TryInt32() : std::nullopt;
            if (patternValue && *patternValue != 0) {
                const auto tx = number("x");
                const auto ty = number("y");
                const int targetHeight = std::clamp<std::int16_t>(
                    static_cast<std::int16_t>(number("style")), 0,
                    static_cast<std::int16_t>(TerrainTool::MaximumHeight));
                const int currentHeight = static_cast<unsigned>(tx) < LotWalls::Size &&
                                                  static_cast<unsigned>(ty) < LotWalls::Size
                                              ? terrain.Height(tx, ty)
                                              : 0;
                const auto stepDelta = (targetHeight > currentHeight) - (targetHeight < currentHeight);
                if (stepDelta != 0) changed += tool.SmoothRaise(tx, ty, stepDelta);
                else continue;
            } else {
                const auto x = number("x");
                const auto y = number("y");
                changed += tool.Raise(x, y, static_cast<std::int16_t>(number("style")));
            }
        } else if (command == "TERRAIN_FLATTEN") {
            const auto x = number("x");
            const auto y = number("y");
            const auto right = x + number("x2") + 1;
            const auto bottom = y + number("y2") + 1;
            changed += tool.Level(x, y, right, bottom, static_cast<std::int16_t>(number("style")));
        } else if (command == "GRASS_DOT") {
            const auto x = number("x");
            const auto y = number("y");
            const int delta = static_cast<std::int16_t>(number("pattern"));
            if (!terrain.EditableTile(x, y)) throw Base::ArgumentException("Grass tile is outside the lot");
            if (lotTiles.InsideLot(x, y)) {
                const int state = grass.At(x, y);
                const auto next = std::clamp(state + delta, 0, 255);
                const auto cost = (std::abs(next - state) + 63) / 64 * price;
                if (next != state && tool.Pending() + grassCost + cost <= budget->ReadFamilyBudget()) {
                    grass.Set(x, y, next);
                    grassCost += cost;
                    changed++;
                } else if (next != state) {
                    insufficient = true;
                }
            } else {
                continue;
            }
        } else {
            throw Base::NotSupportedException("Native terrain command '" + command + "' is not implemented");
        }
        insufficient |= tool.InsufficientFunds();
    }
    const auto* strokeValue = request.Find("strokeId");
    std::optional<std::string> strokeId;
    if (strokeValue != nullptr && strokeValue->IsString() && !strokeValue->GetString().empty())
        strokeId = strokeValue->GetString();
    const auto charge = tool.Pending() + grassCost;
    if (changed > 0) {
        tool.Commit();
        if (grassCost > 0) budget->AlterFamilyBudget(TerrainTool::ExpenseCategory, grassCost);
        const FilePointer updated = std::make_shared<IffFile>(grass.WriteTo(terrain.WriteTo(*currentLot)));
        auto* previous = strokeId && !undoStack.empty() ? dynamic_cast<ArchitectureEdit*>(undoStack.back().get())
                                                       : nullptr;
        if (previous != nullptr && previous->StrokeId == strokeId) {
            auto merged = std::make_unique<ArchitectureEdit>();
            merged->Before = previous->Before;
            merged->After = updated;
            merged->Cost = previous->Cost + charge;
            merged->StrokeId = strokeId;
            undoStack.back() = std::move(merged);
        } else {
            auto edit = std::make_unique<ArchitectureEdit>();
            edit->Before = currentLot;
            edit->After = updated;
            edit->Cost = charge;
            edit->StrokeId = strokeId;
            undoStack.push_back(std::move(edit));
        }
        redoStack.clear();
        ApplyArchitectureLot(updated);
    }
    return Json::Object({{"applied", true},
                         {"changed", changed},
                         {"charge", changed > 0 ? charge : 0},
                         {"insufficientFunds", insufficient},
                         {"refused", tool.Refused()},
                         {"canUndo", !undoStack.empty()},
                         {"canRedo", !redoStack.empty()},
                         {"budget", budget->ReadFamilyBudget()}});
}

std::pair<int, std::optional<Base::Dictionary<std::uint16_t, std::string>>> SimulationServer::ResolveDynamicLotMaterial(
    const IffFile& currentLot, ResourceType mapType, int requestedPattern,
    const std::vector<DynamicMaterialEntry>& catalogEntries, const std::function<void(int)>& ensureDynamicPrice) {
    if (requestedPattern < 256 || requestedPattern >= 65534) return {requestedPattern, std::nullopt};

    const auto entry = std::find_if(catalogEntries.begin(), catalogEntries.end(),
                                    [&](const auto& e) { return e.PatternId == requestedPattern; });
    if (entry == catalogEntries.end()) return {requestedPattern, std::nullopt};

    auto map = SceneExporter::ReadLotMaterialMap(currentLot, mapType);
    const auto wanted = Lower(entry->FileName);
    for (const auto& [existingId, existingName] : map) {
        if (Lower(existingName) == wanted) {
            if (ensureDynamicPrice) ensureDynamicPrice(existingId);
            return {existingId, map};
        }
    }

    std::uint16_t chosenId;
    if (!map.ContainsKey(static_cast<std::uint16_t>(requestedPattern))) {
        chosenId = static_cast<std::uint16_t>(requestedPattern);
    } else {
        std::uint16_t candidate = 256;
        while (candidate < 65534 && map.ContainsKey(candidate)) candidate++;
        chosenId = candidate;
        if (ensureDynamicPrice) ensureDynamicPrice(chosenId);
    }

    map.Set(chosenId, entry->FileName);
    return {chosenId, map};
}

Json SimulationServer::ArchitectureCommand(const Json& request) {
    if (world == nullptr || !lot) throw Base::InvalidOperationException(NoLot);
    auto& current = *world;
    const auto currentLot = lot;
    if (speed != 0) throw Base::InvalidOperationException("Pause the simulation before editing architecture");
    if (current.HasVisibleBlockingDialog())
        throw Base::InvalidOperationException("Answer the active game dialog before editing architecture");
    auto* budget = dynamic_cast<FamilyBudget*>(current.FamilyBudget);
    if (budget == nullptr || (!budget->ActiveFamily() && current[SimulationGlobal::SimlessBuildMode] == 0))
        throw Base::InvalidOperationException("Architecture editing requires an active household");
    const auto* commandValue = request.Find("command");
    const auto command = commandValue != nullptr && !commandValue->IsNull() ? commandValue->GetString() : std::string();
    const auto is = [&](std::initializer_list<const char*> names) {
        return std::any_of(names.begin(), names.end(), [&](const char* name) { return command == name; });
    };
    if (is({"TERRAIN_RAISE", "TERRAIN_FLATTEN", "GRASS_DOT"})) {
        auto commands = Json::Array();
        commands.Add(request);
        return ArchitectureBatch(Json::Object({{"commands", std::move(commands)}}));
    }
    if (!is({"FLOOR_RECT", "FLOOR_FILL", "FLOOR_FILL_ERASE", "POOL_RECT", "POOL_ERASE", "WATER_RECT", "WATER_ERASE",
             "WALL_LINE", "WALL_RECT", "WALL_ERASE", "WALL_STROKE", "PATTERN_DOT", "PATTERN_ERASE", "PATTERN_FILL",
             "PATTERN_FILL_ERASE", "FOUNDATION_RECT", "FOUNDATION_ERASE", "FOUNDATION_STEPS", "FOUNDATION_STEPS_ERASE",
             "FOUNDATION_HOUSE", "FOUNDATION_HOUSE_ERASE", "FOUNDATION_PAINT", "FOUNDATION_PAINT_ERASE",
             "BASEMENT_RECT", "BASEMENT_ERASE"}))
        throw Base::NotSupportedException("Native architecture command '" + command + "' is not implemented");

    const auto number = [&](const char* name) {
        const auto* value = request.Find(name);
        const auto parsed = value != nullptr && value->IsNumber() ? value->TryInt32() : std::nullopt;
        if (!parsed) throw Base::ArgumentException(std::string(name) + " must be an integer");
        return *parsed;
    };
    const auto numberOr = [&](const char* name, int fallback) {
        return request.Find(name) != nullptr ? number(name) : fallback;
    };
    const std::function<bool(int)> isWaterBuildModeObject = [this](int guid) {
        if (!registry) return false;
        const auto objectEntry = registry->Find(static_cast<std::uint32_t>(guid));
        if (!objectEntry) return false;
        if (objectEntry->Definition[ObjdField::RoomSort] != 0) return false;
        if (objectEntry->Definition[ObjdField::BuildModeType] == 7) return true;
        const auto masterId = objectEntry->Definition[ObjdField::MasterId];
        if (masterId == 0) return false;
        const auto alternative = registry->FindAlternativeType(*objectEntry);
        if (alternative && alternative->Definition[ObjdField::RoomSort] == 0 &&
            alternative->Definition[ObjdField::BuildModeType] == 7)
            return true;
        for (const auto& chunk : objectEntry->File->OfType(ResourceType::Objd)) {
            const auto definition = Objd::Read(*objectEntry->File, *chunk);
            if (definition[ObjdField::MasterId] == masterId &&
                static_cast<std::uint16_t>(definition[ObjdField::SubIndex]) == UINT16_MAX &&
                definition[ObjdField::RoomSort] == 0 && definition[ObjdField::BuildModeType] == 7)
                return true;
        }
        return false;
    };
    const auto floors_ = [&]() -> FloorCatalog& {
        if (!floorCatalog) floorCatalog = std::make_unique<FloorCatalog>(FloorCatalog::Open(game, language));
        return *floorCatalog;
    };
    const auto wallpapers = [&]() -> WallpaperCatalog& {
        if (!wallpaperCatalogCache)
            wallpaperCatalogCache = std::make_unique<WallpaperCatalog>(WallpaperCatalog::Open(game, language));
        return *wallpaperCatalogCache;
    };
    const auto wallStyles = [&]() -> WallCatalog& {
        if (!wallCatalogCache) wallCatalogCache = std::make_unique<WallCatalog>(WallCatalog::Open(game, language));
        return *wallCatalogCache;
    };
    const auto shared = [](IffFile file) -> FilePointer { return std::make_shared<IffFile>(std::move(file)); };
    const auto outcome = [&](bool applied, int changed, int charge, bool insufficient) {
        return Json::Object({{"applied", applied},
                             {"command", command},
                             {"changed", changed},
                             {"charge", charge},
                             {"insufficientFunds", insufficient}});
    };
    const auto finish = [&](Json result) {
        result.Set("canUndo", !undoStack.empty());
        result.Set("canRedo", !redoStack.empty());
        result.Set("budget", budget->ReadFamilyBudget());
        return result;
    };
    const auto refusedValue = [](const std::optional<std::string>& refused) {
        return refused ? Json(*refused) : Json();
    };

    const auto* floorPattern = request.Find("pattern");
    const auto isFloorPond = command == "FLOOR_RECT" && floorPattern != nullptr && floorPattern->IsNumber() &&
                             floorPattern->TryInt32() == std::optional<std::int32_t>(65534);
    if (is({"WATER_RECT", "WATER_ERASE"}) || isFloorPond) {
        if (number("level") != 1) throw Base::ArgumentException("Water can only be edited on the ground floor");
        auto& waterCatalog = floors_();
        auto waterFloors = LotFloors::Read(*currentLot, 1);
        auto waterLayer = LotWater::Read(*currentLot);
        const auto waterPools = LotPool::Read(*currentLot);
        const auto waterTiles = LotTiles::Read(*currentLot);
        const auto terrain = LotTerrain::Read(*currentLot);
        auto walls = LotWalls::Read(*currentLot, 1);
        WaterTool waterTool(current, waterLayer, waterFloors, waterPools, waterTiles, terrain, walls, waterCatalog,
                            *budget, isWaterBuildModeObject);
        const auto x = number("x");
        const auto y = number("y");
        const auto dx = number("x2");
        const auto dy = number("y2");
        if (TooFar(dx) || TooFar(dy)) throw Base::ArgumentException("Water rectangle extent is outside the lot");
        const auto result = waterTool.Rectangle(x, y, CheckedAdd(x, dx), CheckedAdd(y, dy), command == "WATER_ERASE");
        if (result.Applied) {
            const auto updated = shared(waterLayer.WriteTo(waterFloors.WriteTo(*currentLot)));
            PushArchitectureEdit(currentLot, updated, result.Charge);
            ApplyArchitectureLot(updated);
        }
        auto reply = outcome(result.Applied, result.Changed, result.Charge, result.InsufficientFunds);
        reply.Set("refused", refusedValue(result.Refused));
        return finish(std::move(reply));
    }
    if (is({"POOL_RECT", "POOL_ERASE"})) {
        if (number("level") != 1) throw Base::ArgumentException("Pools can only be edited on the ground floor");
        auto& poolCatalog = floors_();
        if (!poolCatalog.Contains(65535)) throw Base::InvalidDataException("Build.iff has no pool price");
        auto poolFloors = LotFloors::Read(*currentLot, 1);
        auto poolLayer = LotPool::Read(*currentLot);
        const auto poolTiles = LotTiles::Read(*currentLot);
        const auto terrain = LotTerrain::Read(*currentLot);
        auto walls = LotWalls::Read(*currentLot, 1);
        const auto water = LotWater::Read(*currentLot);
        PoolTool poolTool(current, poolFloors, poolLayer, poolTiles, terrain, walls, poolCatalog, *budget,
                          isWaterBuildModeObject, &water);
        const auto x = number("x");
        const auto y = number("y");
        const auto dx = number("x2");
        const auto dy = number("y2");
        if (TooFar(dx) || TooFar(dy)) throw Base::ArgumentException("Pool rectangle extent is outside the lot");
        const auto result = poolTool.Rectangle(x, y, CheckedAdd(x, dx), CheckedAdd(y, dy), command == "POOL_ERASE");
        if (result.Applied) {
            const auto updated = shared(poolLayer.WriteTo(poolFloors.WriteTo(*currentLot)));
            PushArchitectureEdit(currentLot, updated, result.Charge);
            ApplyArchitectureLot(updated);
        }
        auto reply = outcome(result.Applied, result.Changed, result.Charge, result.InsufficientFunds);
        reply.Set("refused", refusedValue(result.Refused));
        return finish(std::move(reply));
    }
    if (command.starts_with("FOUNDATION_")) {
        if (number("level") != 1)
            throw Base::ArgumentException("Foundations can only be built on the ground floor");
        const auto x = number("x");
        const auto y = number("y");
        const auto dx = number("x2");
        const auto dy = number("y2");
        if (TooFar(dx) || TooFar(dy)) throw Base::ArgumentException("Foundation rectangle extent is outside the lot");
        const auto height = numberOr("height", LotFoundation::DefaultUnits);
        if (std::find(LotFoundation::HeightChoices.begin(), LotFoundation::HeightChoices.end(), height) ==
            LotFoundation::HeightChoices.end())
            throw Base::ArgumentException("Unsupported foundation height");
        const auto paintErase = command == "FOUNDATION_PAINT_ERASE";
        const int pattern = paintErase ? LotFoundation::DefaultPattern
                                       : numberOr("pattern", LotFoundation::DefaultPattern);
        if (pattern <= 0 || pattern >= 65534) throw Base::ArgumentException("Unsupported foundation pattern");
        auto& foundationWallpapers = wallpapers();
        const int basePrice = pattern >= 256 ? foundationWallpapers.Price(pattern) : 0;
        const auto [effectivePattern, updatedWallMap] = ResolveDynamicLotMaterial(
            *currentLot, ResourceType::Parse("WALm"), pattern, WallpaperCatalog::DynamicEntries(game),
            [&](int id) { foundationWallpapers.SetDynamicPrice(id, basePrice); });
        auto layer = LotFoundation::Read(*currentLot);
        auto terrain = LotTerrain::Read(*currentLot);
        const auto lotTiles = EffectiveLotTiles(*currentLot, &current);
        const auto stories = LotTiles::BuiltStories(*currentLot, &current.WalkOrder);
        QuotingFamilyBudget quoting(*budget);
        SimsEngine::Simulation::IFamilyBudget& funds =
            foundationQuoteOnly ? static_cast<SimsEngine::Simulation::IFamilyBudget&>(quoting) : *budget;
        const auto pool = LotPool::Read(*currentLot);
        const auto water = LotWater::Read(*currentLot);
        std::vector<LotFloors> allFloors;
        std::vector<LotWalls> allWalls;
        for (auto level = 1; level <= stories; level++) {
            allFloors.push_back(LotFloors::Read(*currentLot, level));
            allWalls.push_back(LotWalls::Read(*currentLot, level));
        }
        TerrainTool leveller(current, terrain, funds, floors_().TerrainPrice(), &lotTiles, &pool, &allFloors, &allWalls,
                             &water);
        auto groundWalls = LotWalls::Read(*currentLot, 1);
        FoundationTool tool(current, layer, lotTiles, terrain, groundWalls, pool, water, funds, &leveller);
        const auto toX = CheckedAdd(x, dx);
        const auto toY = CheckedAdd(y, dy);
        const auto wall = static_cast<std::uint16_t>(effectivePattern);
        FoundationToolResult result;
        if (is({"FOUNDATION_RECT", "FOUNDATION_ERASE"})) {
            result = tool.Rectangle(x, y, toX, toY, command == "FOUNDATION_ERASE", height, wall);
        } else if (is({"FOUNDATION_HOUSE", "FOUNDATION_HOUSE_ERASE"})) {
            result = tool.House(x, y, command == "FOUNDATION_HOUSE_ERASE", height, wall);
        } else if (is({"FOUNDATION_PAINT", "FOUNDATION_PAINT_ERASE"})) {
            const auto side = numberOr("side", -1);
            const auto* whole = request.Find("whole");
            const int sidePrice = paintErase ? 0 : foundationWallpapers.Price(effectivePattern);
            result = tool.PaintSide(x, y, side, wall, whole != nullptr && whole->kind() == Json::Kind::True, sidePrice);
        } else {
            result = tool.Steps(x, y, toX, toY, command == "FOUNDATION_STEPS_ERASE");
        }
        if (foundationQuoteOnly)
            return Json::Object({{"applied", result.Applied},
                                 {"command", command},
                                 {"charge", result.Charge},
                                 {"refused", refusedValue(result.Refused)},
                                 {"lowers", result.Lowers}});
        if (result.Applied) {
            auto updated = terrain.WriteTo(layer.WriteTo(*currentLot));
            if (updatedWallMap && !paintErase &&
                !is({"FOUNDATION_ERASE", "FOUNDATION_HOUSE_ERASE", "FOUNDATION_STEPS", "FOUNDATION_STEPS_ERASE"}))
                updated = SceneExporter::WriteLotMaterialMap(updated, ResourceType::Parse("WALm"), "mLAW", *updatedWallMap);
            const auto pointer = shared(std::move(updated));
            PushArchitectureEdit(currentLot, pointer, result.Charge);
            ApplyArchitectureLot(pointer);
        }
        auto reply = outcome(result.Applied, result.Changed, result.Charge, result.InsufficientFunds);
        reply.Set("refused", refusedValue(result.Refused));
        return finish(std::move(reply));
    }
    if (is({"BASEMENT_RECT", "BASEMENT_ERASE"})) {
        const auto x = number("x");
        const auto y = number("y");
        const auto dx = number("x2");
        const auto dy = number("y2");
        if (TooFar(dx) || TooFar(dy)) throw Base::ArgumentException("Basement rectangle extent is outside the lot");
        auto& basementFloors = floors_();
        const auto floor = request.Find("pattern") != nullptr ? number("pattern") : DefaultBasementFloor(basementFloors);
        if (!basementFloors.Contains(floor) || floor <= 0 || floor >= 65534)
            throw Base::ArgumentException("Unsupported basement floor pattern");
        // Filling an old basement back in stays possible.
        if (!LotGeometry::LotEnhancements && command == "BASEMENT_RECT") {
            auto reply = Json::Object({{"applied", false},
                                       {"command", command},
                                       {"charge", 0},
                                       {"refused", "disabled"},
                                       {"lowers", false}});
            if (foundationQuoteOnly) return reply;
            reply = outcome(false, false, 0, false);
            reply.Set("refused", "disabled");
            return finish(std::move(reply));
        }
        QuotingFamilyBudget quoting(*budget);
        SimsEngine::Simulation::IFamilyBudget& funds =
            foundationQuoteOnly ? static_cast<SimsEngine::Simulation::IFamilyBudget&>(quoting) : *budget;
        BasementTool tool(current, *currentLot, basementFloors, wallStyles(), funds);
        const auto result = command == "BASEMENT_RECT"
                                ? tool.Dig(x, y, CheckedAdd(x, dx), CheckedAdd(y, dy), floor)
                                : tool.Fill(x, y, CheckedAdd(x, dx), CheckedAdd(y, dy));
        if (foundationQuoteOnly)
            return Json::Object({{"applied", result.Applied},
                                 {"command", command},
                                 {"charge", result.Charge},
                                 {"refused", refusedValue(result.Refused)},
                                 {"lowers", false}});
        if (result.Applied && result.Lot) {
            const auto updated = shared(LotTiles::RefreshStructuralFlags(*result.Lot, &current.WalkOrder));
            PushArchitectureEdit(currentLot, updated, result.Charge);
            ApplyArchitectureLot(updated);
        }
        auto reply = outcome(result.Applied, result.Changed, result.Charge, result.InsufficientFunds);
        reply.Set("refused", refusedValue(result.Refused));
        return finish(std::move(reply));
    }
    const auto buildableLevel = [&](int level) {
        const auto buildable = BuildableStories();
        if (!LevelExists(level, buildable))
            throw Base::ArgumentException("level must be between 1 and " + std::to_string(buildable));
    };
    if (is({"FLOOR_FILL", "FLOOR_FILL_ERASE"})) {
        const auto level = number("level");
        buildableLevel(level);
        const auto pattern = command == "FLOOR_FILL_ERASE" ? 0 : number("pattern");
        auto& catalog = floors_();
        if (pattern != 0 && !catalog.Contains(pattern))
            throw Base::ArgumentException("Floor pattern " + std::to_string(pattern) + " is not in the build catalog");
        const int basePrice = pattern >= 256 && pattern < 65534 ? catalog.Price(pattern) : 0;
        const auto [effectivePattern, updatedFloorMap] = ResolveDynamicLotMaterial(
            *currentLot, ResourceType::Parse("FLRm"), pattern, FloorCatalog::DynamicEntries(game),
            [&](int id) { catalog.SetDynamicPrice(id, basePrice); });
        auto fillFloors = LotFloors::Read(*currentLot, level);
        auto walls = LotWalls::Read(*currentLot, level);
        const auto tiles = EffectiveLotTiles(*currentLot, &current);
        auto pool = LotPool::Read(*currentLot);
        const auto terrain = LotTerrain::Read(*currentLot);
        const auto water = LotWater::Read(*currentLot);
        FloorTool tool(current, fillFloors, catalog, *budget, &terrain, &pool, &tiles, &walls, &water);
        const auto rooms = RoomMap::Build(*currentLot, level, LotWidth(), LotHeight());
        const auto half = numberOr("half", 0);
        const auto x = number("x");
        const auto y = number("y");
        const auto filled = tool.Fill(rooms, x, y, effectivePattern, half);
        const auto insufficient = tool.InsufficientFunds();
        const auto charge = tool.Commit();
        if (filled > 0) {
            auto updated = walls.WriteTo(fillFloors.WriteTo(*currentLot));
            if (updatedFloorMap)
                updated = SceneExporter::WriteLotMaterialMap(updated, ResourceType::Parse("FLRm"), "mRLF", *updatedFloorMap);
            if (level == 1) updated = pool.WriteTo(updated);
            const auto pointer = shared(LotTiles::RefreshStructuralFlags(updated, &current.WalkOrder));
            PushArchitectureEdit(currentLot, pointer, charge);
            ApplyArchitectureLot(pointer);
        }
        return finish(outcome(true, filled, charge, insufficient));
    }
    if (is({"PATTERN_FILL", "PATTERN_FILL_ERASE", "PATTERN_DOT", "PATTERN_ERASE"})) {
        const auto fill = is({"PATTERN_FILL", "PATTERN_FILL_ERASE"});
        const auto level = number("level");
        buildableLevel(level);
        const auto erase = is({"PATTERN_FILL_ERASE", "PATTERN_ERASE"});
        const auto pattern = erase ? 0 : number("pattern");
        auto& catalog = wallpapers();
        const int basePrice = pattern >= 256 && pattern < 65534 ? catalog.Price(pattern) : 0;
        const auto [effectivePattern, updatedWallMap] = ResolveDynamicLotMaterial(
            *currentLot, ResourceType::Parse("WALm"), pattern, WallpaperCatalog::DynamicEntries(game),
            [&](int id) { catalog.SetDynamicPrice(id, basePrice); });
        auto walls = LotWalls::Read(*currentLot, level);
        const auto tiles = EffectiveLotTiles(*currentLot, &current);
        WallpaperTool tool(walls, catalog, *budget, &tiles);
        auto changed = 0;
        if (fill) {
            const auto rooms = RoomMap::Build(*currentLot, level, LotWidth(), LotHeight());
            const auto x = number("x");
            const auto y = number("y");
            changed = tool.Fill(rooms, x, y, effectivePattern, erase, numberOr("half", 0));
        } else {
            const auto edge = request.Find("edge") != nullptr ? number("edge") : 1 << (number("x2") & 31);
            const auto x = number("x");
            const auto y = number("y");
            changed = tool.Dot(x, y, edge, numberOr("side", 0), effectivePattern, erase) ? 1 : 0;
        }
        const auto insufficient = tool.InsufficientFunds();
        const auto error = tool.Error();
        const auto charge = tool.Commit();
        if (changed > 0) {
            auto updated = walls.WriteTo(*currentLot);
            if (updatedWallMap)
                updated = SceneExporter::WriteLotMaterialMap(updated, ResourceType::Parse("WALm"), "mLAW", *updatedWallMap);
            const auto pointer = shared(std::move(updated));
            PushArchitectureEdit(currentLot, pointer, charge);
            ApplyArchitectureLot(pointer);
        }
        auto reply = outcome(true, changed, charge, insufficient);
        reply.Set("error", error);
        return finish(std::move(reply));
    }
    if (command != "FLOOR_RECT") {
        const auto wallLevel = number("level");
        buildableLevel(wallLevel);
        const auto wallStyle = numberOr("style", 1);
        const auto wallPattern = numberOr("pattern", 0);
        auto& wallCatalog = wallStyles();
        auto walls = LotWalls::Read(*currentLot, wallLevel);
        auto wallFloors = LotFloors::Read(*currentLot, wallLevel);
        const auto terrain = LotTerrain::Read(*currentLot);
        const auto pool = LotPool::Read(*currentLot);
        const auto tiles = EffectiveLotTiles(*currentLot, &current);
        const auto water = LotWater::Read(*currentLot);
        WallTool wallTool(current, walls, terrain, wallCatalog, *budget, &pool, &tiles, &water, &wallFloors);
        std::optional<LotFoundation> foundation;
        if (wallLevel == 1) {
            foundation = LotFoundation::Read(*currentLot);
            wallTool.Foundation = &*foundation;
        }
        struct Portal {
            std::int16_t LeadId;
            std::uint32_t Guid;
            ObjectPosition Position;
            std::uint8_t DirectionFlag;
            std::int16_t SavedCurrentValue;
            std::vector<PortalWallEdit> ResetWallEdits;
        };
        std::vector<Portal> beforePortals;
        const auto walkOrder = current.WalkOrder;
        for (auto* item : walkOrder) {
            if (dynamic_cast<XPerson*>(item) != nullptr ||
                item->Definition.at(static_cast<std::size_t>(ObjdField::Type)) != 8 ||
                item->Position.Height != wallLevel ||
                (item->MultiTileMasterId != 0 && item->MultiTileMasterId != item->Id))
                continue;
            beforePortals.push_back({item->Id, ResolveCatalogSpawnGuid(*item), item->Position,
                                     static_cast<std::uint8_t>(1 << ((*item)[ObjectData::Direction] & 6)),
                                     (*item)[ObjectData::CurrentValue], CapturePortalWallEdits(current, item, true)});
        }
        auto segments = 0;
        auto wallInsufficient = false;
        if (command == "WALL_STROKE") {
            const auto* path = request.Find("segments");
            if (path == nullptr || !path->IsArray() || path->Items().size() > 128)
                throw Base::ArgumentException("Wall stroke must contain at most 128 segments");
            for (const auto& segment : path->Items()) {
                const auto* actionValue = segment.IsObject() ? segment.Find("command") : nullptr;
                if (actionValue == nullptr) throw Base::ArgumentException("Wall stroke segment is invalid");
                const auto action = actionValue->IsNull() ? std::string() : actionValue->GetString();
                if (action != "WALL_LINE" && action != "WALL_RECT" && action != "WALL_ERASE")
                    throw Base::ArgumentException("Wall stroke action is invalid");
                const auto segmentNumber = [&](const char* name) {
                    const auto* value = segment.Find(name);
                    const auto parsed = value != nullptr && value->IsNumber() ? value->TryInt32() : std::nullopt;
                    if (!parsed) throw Base::ArgumentException(std::string("Wall stroke ") + name + " must be an integer");
                    return *parsed;
                };
                const auto style = segmentNumber("style");
                const auto pattern = segmentNumber("pattern");
                const auto x = segmentNumber("x");
                const auto y = segmentNumber("y");
                const auto x2 = segmentNumber("x2");
                const auto y2 = segmentNumber("y2");
                segments += action == "WALL_RECT"
                                ? wallTool.Rectangle(x, y, x2, y2, style, pattern)
                                : wallTool.Line(x, y, x2, y2, style, pattern, action == "WALL_ERASE");
                wallInsufficient |= wallTool.InsufficientFunds();
            }
        } else {
            const auto x = number("x");
            const auto y = number("y");
            const auto x2 = number("x2");
            const auto y2 = number("y2");
            segments = command == "WALL_RECT"
                           ? wallTool.Rectangle(x, y, x2, y2, wallStyle, wallPattern)
                           : wallTool.Line(x, y, x2, y2, wallStyle, wallPattern, command == "WALL_ERASE");
            wallInsufficient = wallTool.InsufficientFunds();
        }
        const auto wallCharge = wallTool.Commit();
        if (segments > 0) {
            std::vector<DemolishedOpeningRecord> demolished;
            for (const auto& portal : beforePortals) {
                if (current.ObjectById(portal.LeadId) != nullptr) continue;
                Token token;
                if (const auto found = liveTokens.find(portal.LeadId); found != liveTokens.end()) {
                    token = found->second;
                    liveTokens.erase(found);
                } else {
                    token = std::make_shared<BuildObjectToken>(BuildObjectToken{portal.LeadId});
                }
                demolished.push_back({token, portal.Guid, portal.Position, portal.DirectionFlag,
                                      portal.SavedCurrentValue, portal.ResetWallEdits});
            }
            if (!demolished.empty()) {
                FlushPendingLotUpdates(current);
                for (const auto& rec : demolished) {
                    for (const auto& [editLevel, ownerX, ownerY, bit, style] : rec.ResetWallEdits) {
                        if (editLevel != wallLevel) continue;
                        const auto cell = walls.At(ownerX, ownerY);
                        if ((cell[0] & bit) == 0) continue;
                        const auto styleIndex = bit == 1 ? 2 : 3;
                        if (cell[styleIndex] != style) cell[styleIndex] = style;
                    }
                }
            }
            auto updated = shared(wallFloors.WriteTo(walls.WriteTo(*currentLot)));
            if (!demolished.empty()) {
                std::vector<PortalWallEdit> crossLevel;
                for (const auto& rec : demolished)
                    for (const auto& edit : rec.ResetWallEdits)
                        if (std::get<0>(edit) != wallLevel) crossLevel.push_back(edit);
                if (!crossLevel.empty()) updated = ApplyPortalWallEditsToLot(updated, crossLevel);
            }
            updated = shared(LotTiles::RefreshStructuralFlags(*updated, &current.WalkOrder));
            auto edit = std::make_unique<ArchitectureEdit>();
            edit->Before = currentLot;
            edit->After = updated;
            edit->Cost = wallCharge;
            if (!demolished.empty()) edit->DemolishedOpenings = std::move(demolished);
            undoStack.push_back(std::move(edit));
            redoStack.clear();
            ApplyArchitectureLot(updated);
        }
        auto reply = outcome(true, segments, wallCharge, wallInsufficient);
        reply.Set("refused", wallTool.Refused());
        reply.Set("error", wallTool.Error());
        return finish(std::move(reply));
    }
    const auto x = number("x");
    const auto y = number("y");
    const auto level = number("level");
    const auto width = number("x2");
    const auto depth = number("y2");
    const auto pattern = number("pattern");
    buildableLevel(level);
    if (x < 0 || y < 0 || x >= LotWidth() || y >= LotHeight())
        throw Base::ArgumentException("Architecture command is outside the lot");
    if (TooFar(width) || TooFar(depth)) throw Base::ArgumentException("Architecture extent is outside the lot");
    auto& catalog = floors_();
    if (pattern != 0 && !catalog.Contains(pattern))
        throw Base::ArgumentException("Floor pattern " + std::to_string(pattern) + " is not in the build catalog");
    const int basePrice = pattern >= 256 && pattern < 65534 ? catalog.Price(pattern) : 0;
    const auto [effectivePattern, updatedFloorMap] = ResolveDynamicLotMaterial(
        *currentLot, ResourceType::Parse("FLRm"), pattern, FloorCatalog::DynamicEntries(game),
        [&](int id) { catalog.SetDynamicPrice(id, basePrice); });
    auto levelFloors = LotFloors::Read(*currentLot, level);
    auto walls = LotWalls::Read(*currentLot, level);
    const auto lotTiles = EffectiveLotTiles(*currentLot, &current);
    auto pool = LotPool::Read(*currentLot);
    const auto terrain = LotTerrain::Read(*currentLot);
    const auto water = LotWater::Read(*currentLot);
    FloorTool tool(current, levelFloors, catalog, *budget, &terrain, &pool, &lotTiles, &walls, &water);
    const auto half = numberOr("half", 0);
    const auto changed = tool.Rectangle(x, y, x + width, y + depth, effectivePattern, half);
    const auto insufficient = tool.InsufficientFunds();
    const auto charge = tool.Commit();
    if (changed > 0) {
        auto updated = walls.WriteTo(levelFloors.WriteTo(*currentLot));
        if (updatedFloorMap)
            updated = SceneExporter::WriteLotMaterialMap(updated, ResourceType::Parse("FLRm"), "mRLF", *updatedFloorMap);
        if (level == 1) updated = pool.WriteTo(updated);
        const auto pointer = shared(LotTiles::RefreshStructuralFlags(updated, &current.WalkOrder));
        PushArchitectureEdit(currentLot, pointer, charge);
        ApplyArchitectureLot(pointer);
    }
    return finish(outcome(true, changed, charge, insufficient));
}

Json SimulationServer::MoveObject(const Json& request) {
    if (world == nullptr) throw Base::InvalidOperationException(NoLot);
    auto& current = *world;
    if (speed != 0) throw Base::InvalidOperationException("Pause the simulation before editing objects");
    if (current.HasVisibleBlockingDialog())
        throw Base::InvalidOperationException("Answer the active game dialog before editing objects");
    auto* budget = dynamic_cast<FamilyBudget*>(current.FamilyBudget);
    if (budget == nullptr || (!budget->ActiveFamily() && current[SimulationGlobal::SimlessBuildMode] == 0))
        throw Base::InvalidOperationException("Object editing requires an active household");
    const auto* idValue = NumberProperty(request, "objectID");
    const auto id = idValue != nullptr ? idValue->TryInt16() : std::nullopt;
    if (!id) throw Base::ArgumentException("objectID must be a 16-bit object id");
    const auto x = Coordinate(request, "x");
    const auto y = Coordinate(request, "y");
    const auto level = IntProperty(request, "level");
    if (!level) throw Base::ArgumentException("level must be an integer");
    const auto directionValue = IntProperty(request, "direction");
    if (!directionValue || (*directionValue != 1 && *directionValue != 4 && *directionValue != 16 && *directionValue != 64))
        throw Base::ArgumentException("direction must be 1, 4, 16 or 64");
    const auto directionFlag = static_cast<std::uint8_t>(*directionValue);
    if (x < 0 || y < 0 || x >= LotWidth() * 16 || y >= LotHeight() * 16 || !LevelExists(*level, Stories()))
        throw Base::ArgumentException("Object position is outside the lot");
    auto* item = current.ObjectById(*id);
    if (item == nullptr || (dynamic_cast<XPerson*>(item) != nullptr && !current.CanPickUpObject(item)))
        throw Base::ArgumentException("Object cannot be moved");
    if (!current.CanPickUpObject(item)) throw Base::InvalidOperationException("Object cannot be moved");
    const auto initialMembers = MultiTileMembers(current, item);
    auto* lead = initialMembers.empty() ? item : initialMembers.front();
    const auto oldPosition = lead->Position;
    const auto oldDirectionFlag = static_cast<std::uint8_t>(1 << ((*lead)[ObjectData::Direction] & 6));
    const auto lotBeforeMove = lot;
    const auto oldPortalEdits = CapturePortalWallEdits(current, item, true);
    const ObjectPosition destination{x, y, *level};
    const auto buildMode = ObjectBuildModeType(*lead);
    const auto moveTo = [&](ObjectPosition at) {
        const auto stack = TreeRunner::CreateTransientStack(current, item);
        return current.MoveObjectFromEditor(item, at, directionFlag, *stack);
    };
    if (!moveTo(destination)) {
        auto movedViaUpperLanding = false;
        if (buildMode == 3 && destination.Height >= 2) {
            const auto members = MultiTileMembers(current, lead);
            std::vector<std::pair<std::int16_t, std::optional<MultiTileState>>> savedFacing;
            for (auto* member : members)
                savedFacing.emplace_back((*member)[ObjectData::Direction], member->SavedMultiTileState);
            current.FaceCreatedObject(lead, members, DirectionFromFlag(directionFlag));
            ObjectPosition alternative;
            XObject* referenceObject = nullptr;
            auto referenceSlot = -1;
            const auto resolved = TryResolveStairUpperLandingDestination(current, lead, members, destination, alternative,
                                                                         referenceObject, referenceSlot);
            for (std::size_t i = 0; i < members.size(); i++) {
                (*members[i])[ObjectData::Direction] = savedFacing[i].first;
                members[i]->SavedMultiTileState = savedFacing[i].second;
            }
            if (resolved && moveTo(alternative)) movedViaUpperLanding = true;
        }
        if (!movedViaUpperLanding) throw Base::InvalidOperationException("Object cannot be placed at that position");
    }
    ApplyPortalWallEdits(oldPortalEdits);
    ApplyPortalWallEdits(CapturePortalWallEdits(current, item, false));
    FlushPendingLotUpdates(current);
    if ((buildMode == 6 || oldPosition.Height > 2 || lead->Position.Height > 2) && lot) {
        lot = std::make_shared<IffFile>(LotTiles::RefreshStructuralFlags(*lot, &current.WalkOrder));
        RefreshWorldRoomMaps(current, *lot);
    }
    if (buildMode == 0) {
        ClearBuildHistory();
    } else {
        auto& token = liveTokens[lead->Id];
        if (!token) token = std::make_shared<BuildObjectToken>(BuildObjectToken{lead->Id});
        auto edit = std::make_unique<BuildMoveEdit>();
        edit->Token = token;
        edit->OldPosition = oldPosition;
        edit->OldDirectionFlag = oldDirectionFlag;
        edit->NewPosition = lead->Position;
        edit->NewDirectionFlag = directionFlag;
        edit->LotBefore = lotBeforeMove;
        edit->LotAfter = lot;
        undoStack.push_back(std::move(edit));
        redoStack.clear();
    }
    return Json::Object({{"moved", true},
                         {"objectID", static_cast<int>(*id)},
                         {"x", static_cast<float>(item->Position.X) / 16.0f},
                         {"y", static_cast<float>(item->Position.Y) / 16.0f},
                         {"level", item->Position.Height},
                         {"canUndo", !undoStack.empty()},
                         {"canRedo", !redoStack.empty()}});
}

Json SimulationServer::PreviewObject(const Json& request, bool cursor) {
    if (world == nullptr) throw Base::InvalidOperationException(NoLot);
    auto& current = *world;
    if (speed != 0) throw Base::InvalidOperationException("Pause the simulation before editing objects");
    if (current.HasVisibleBlockingDialog())
        throw Base::InvalidOperationException("Answer the active game dialog before editing objects");
    auto* budget = dynamic_cast<FamilyBudget*>(current.FamilyBudget);
    if (budget == nullptr || (!budget->ActiveFamily() && current[SimulationGlobal::SimlessBuildMode] == 0))
        throw Base::InvalidOperationException("Object editing requires an active household");

    const auto hasGuid = request.Find("guid") != nullptr;
    const auto hasObject = request.Find("objectID") != nullptr;
    if (hasGuid == hasObject && !cursor) throw Base::ArgumentException("Supply either a catalog GUID or an object ID");
    XObject* existing = nullptr;
    if (hasObject && !cursor) {
        existing = &RequestObject(request, "objectID");
        if (!current.CanPickUpObject(existing)) throw Base::InvalidOperationException("Object cannot be moved");
    }
    std::uint32_t guid = 0;
    if (existing != nullptr) {
        guid = static_cast<std::uint32_t>(TypeKey(*existing).value_or(0));
    } else {
        const auto* value = hasGuid ? NumberProperty(request, "guid") : nullptr;
        const auto number = value != nullptr ? value->TryInt64() : std::nullopt;
        if (!number || *number < 0 || *number > UINT32_MAX)
            throw Base::ArgumentException("guid must be an unsigned 32-bit object GUID");
        guid = static_cast<std::uint32_t>(*number);
    }
    if (cursor && guid != WallCursorGuid && guid != TerrainCursorGuid)
        throw Base::ArgumentException("Invalid build cursor");
    const auto entry = registry ? registry->Find(guid) : nullptr;
    if (!entry) throw Base::ArgumentException("Object is not in the loaded catalog");
    std::optional<ObjectCatalogEntry> catalogItem;
    if (!cursor && existing == nullptr) {
        catalogItem = ObjectCatalog::TryGetEntry(entry, language, CurrentCatalogLotType());
        if (!catalogItem) throw Base::ArgumentException("Object is not a supported catalog item");
    }

    const auto tileX = Coordinate(request, "x");
    const auto tileY = Coordinate(request, "y");
    auto x = tileX;
    auto y = tileY;
    std::int16_t graphic = 0;
    auto centered = false;
    if (cursor) {
        const auto* value = NumberProperty(request, "graphic");
        const auto parsed = value != nullptr ? value->TryInt16() : std::nullopt;
        if (!parsed || *parsed < 0 || *parsed > 3)
            throw Base::ArgumentException("graphic must be an integer from 0 through 3");
        graphic = *parsed;
        centered = BoolProperty(request, "centered");
        x = x * 16 + (centered ? 8 : 0);
        y = y * 16 + (centered ? 8 : 0);
    }
    const auto level = IntProperty(request, "level");
    if (!level) throw Base::ArgumentException("level must be an integer");
    const auto directionValue = IntProperty(request, "direction");
    if (!directionValue || *directionValue < 0 || *directionValue > 255)
        throw Base::ArgumentException("direction must be 1, 4, 16 or 64");
    auto directionFlag = static_cast<std::uint8_t>(*directionValue);
    int direction = DirectionFromFlag(directionFlag);
    if (x < 0 || y < 0 || x >= LotWidth() * 16 || y >= LotHeight() * 16 || !LevelExists(*level, Stories()))
        throw Base::ArgumentException("Object position is outside the lot");

    std::optional<std::vector<XObject*>> group;
    XObject* item = nullptr;
    auto valid = false;
    std::optional<Json> ghost;
    std::optional<Json> wallPreviewGhost;
    ObjectPosition destination{x, y, *level};
    Json tiles;
    int effectivePrice = catalogItem ? catalogItem->Price : 0;
    const auto removePreview = [&] {
        if (group && !group->empty()) current.RemoveCreatedObjectGroup(group->front());
        else if (item != nullptr) current.Remove(item->Id);
    };
    try {
        auto groupGuid = guid;
        if (existing != nullptr) {
            const auto masterId = entry->Definition[ObjdField::MasterId];
            const auto allSubTiles = [](const auto& candidate) {
                return static_cast<std::uint16_t>(candidate.Definition[ObjdField::SubIndex]) == UINT16_MAX;
            };
            if (masterId != 0 && !allSubTiles(*entry)) {
                for (const auto& candidate : registry->Entries()) {
                    if (candidate->File == entry->File && candidate->Definition[ObjdField::MasterId] == masterId &&
                        allSubTiles(*candidate)) {
                        groupGuid = candidate->Guid();
                        break;
                    }
                }
            }
        }
        if (current.PlacementPreviewGroupFactory)
            group = current.PlacementPreviewGroupFactory(static_cast<int>(groupGuid));
        if (group && group->empty()) throw Base::ArgumentException("Object group could not be created");
        if (group) {
            item = group->front();
            if (existing != nullptr) {
                for (auto* member : *group) {
                    if (TypeKey(*member) == TypeKey(*existing)) {
                        item = member;
                        break;
                    }
                }
            }
        } else {
            if (entry->Definition[ObjdField::MasterId] != 0)
                throw Base::ArgumentException("Multi-tile object preview is unavailable");
            const auto& factory = cursor ? current.BuildCursorFactory : current.PlacementPreviewFactory;
            item = factory ? factory(static_cast<int>(guid)) : nullptr;
            if (item == nullptr) throw Base::ArgumentException("Object definition could not be loaded");
            item->Position = ObjectPosition{-16, -16, *level};
            current.Add(item);
            current.InitializeCreatedObject(item);
        }
        const auto members = group ? *group : std::vector<XObject*>{item};
        const auto memberLike = [&](const std::vector<XObject*>& list, const XObject& like, XObject* fallback) {
            for (auto* candidate : list)
                if (TypeKey(*candidate) == TypeKey(like)) return candidate;
            return fallback;
        };
        if (cursor) {
            for (auto* member : members) (*member)[ObjectData::Graphic] = graphic;
        } else if (existing != nullptr) {
            const auto existingMembers = MultiTileMembers(current, existing);
            for (auto* member : members) {
                auto* source = memberLike(existingMembers, *member, existing);
                (*member)[ObjectData::Graphic] = (*source)[ObjectData::Graphic];
                const auto count = std::min(member->DynamicSpriteFlags.size(), source->DynamicSpriteFlags.size());
                for (std::size_t flag = 0; flag < count; flag++)
                    member->DynamicSpriteFlags[flag] = source->DynamicSpriteFlags[flag];
            }
        }
        const auto optionalNumber = [&](const char* name) -> std::optional<int> {
            const auto* value = request.Find(name);
            return value != nullptr && value->IsNumber() ? value->TryInt32() : std::nullopt;
        };
        auto hoveredWallDir = optionalNumber("wallDirection");
        if (hoveredWallDir && (*hoveredWallDir < 0 || *hoveredWallDir > 3)) hoveredWallDir.reset();
        current.FaceCreatedObject(item, members, static_cast<std::int16_t>(direction));
        XObject* previewReferenceObject = nullptr;
        auto previewReferenceSlot = -1;
        if (existing != nullptr) {
            const auto previewMove = [&](std::uint8_t flag) {
                const auto stack = TreeRunner::CreateTransientStack(current, existing);
                return current.PreviewEditorMove(existing, destination, flag, stack.get());
            };
            auto move = previewMove(directionFlag);
            if (!move.Valid && !cursor && hoveredWallDir) {
                const auto altDir = (direction + 4) & 7;
                const auto altDirFlag = static_cast<std::uint8_t>(1 << altDir);
                current.FaceCreatedObject(item, members, static_cast<std::int16_t>(altDir));
                auto altMove = previewMove(altDirFlag);
                if (altMove.Valid) {
                    direction = altDir;
                    directionFlag = altDirFlag;
                    move = std::move(altMove);
                } else {
                    current.FaceCreatedObject(item, members, static_cast<std::int16_t>(direction));
                }
            }
            valid = move.Valid;
            tiles = Json::Array();
            for (const auto& tile : move.Tiles)
                tiles.Add(Json::Object({{"x", tile.X}, {"y", tile.Y}, {"level", tile.Level}}));
            previewReferenceObject = move.ReferenceObject;
            previewReferenceSlot = move.ReferenceSlot;
        } else {
            valid = cursor ? current.CanPlaceObject(item, destination)
                           : current.CanPlaceObjectFromEditor(item, destination, previewReferenceObject,
                                                              previewReferenceSlot);
            if (!valid && !cursor && ObjectBuildModeType(*item) == 3) {
                ObjectPosition alternative;
                XObject* referenceObject = nullptr;
                auto referenceSlot = -1;
                if (TryResolveStairUpperLandingDestination(current, item, members, destination, alternative,
                                                           referenceObject, referenceSlot)) {
                    destination = alternative;
                    previewReferenceObject = referenceObject;
                    previewReferenceSlot = referenceSlot;
                    valid = true;
                }
            }
            if (!valid && !cursor && hoveredWallDir) {
                const auto altDir = (direction + 4) & 7;
                const auto altDirFlag = static_cast<std::uint8_t>(1 << altDir);
                current.FaceCreatedObject(item, members, static_cast<std::int16_t>(altDir));
                XObject* referenceObject = nullptr;
                auto referenceSlot = -1;
                if (current.CanPlaceObjectFromEditor(item, destination, referenceObject, referenceSlot)) {
                    direction = altDir;
                    directionFlag = altDirFlag;
                    valid = true;
                    previewReferenceObject = referenceObject;
                    previewReferenceSlot = referenceSlot;
                } else {
                    current.FaceCreatedObject(item, members, static_cast<std::int16_t>(direction));
                }
            }
            const auto currentPreviewLot = lot;
            if (!valid && !cursor && currentPreviewLot) {
                const auto mode = ObjectBuildModeType(*item);
                FilePointer previewLot;
                auto floorCost = 0;
                if ((mode == 3 || mode == 5) &&
                    (TryPrepareFireplaceFloors(current, currentPreviewLot, item, members, destination, previewLot,
                                               floorCost) ||
                     (ObjectBuildModeType(*item) == 3 &&
                      TryResolveStairUpperLandingWithFloorPrep(current, currentPreviewLot, item, members, destination,
                                                               destination, previewLot, floorCost)))) {
                    try {
                        RefreshWorldRoomMaps(current, *previewLot);
                        valid = current.CanPlaceObjectFromEditor(item, destination, previewReferenceObject,
                                                                 previewReferenceSlot);
                        if (valid) effectivePrice += floorCost;
                    } catch (...) {
                        RefreshWorldRoomMaps(current, *currentPreviewLot);
                        throw;
                    }
                    RefreshWorldRoomMaps(current, *currentPreviewLot);
                }
            }
            tiles = PlacementTiles(item, group ? &*group : nullptr, destination);
        }
        PositionPreviewMembers(current, item, members, destination, previewReferenceObject, previewReferenceSlot);
        if (lot && registry) {
            try {
                auto exportLot = lot;
                std::optional<LotWalls> previewWalls;
                std::optional<std::set<std::tuple<int, int, int, int>>> changedWalls;
                FilePointer previewMaterialLot;
                const auto patternValue = optionalNumber("pattern");
                if (cursor && guid == WallCursorGuid && graphic == 2 && centered && patternValue && *patternValue >= 0 &&
                    *patternValue <= UINT16_MAX && LevelExists(*level, Stories())) {
                    const auto cursorPattern = *patternValue;
                    const auto* wallDirection = NumberProperty(request, "wallDirection");
                    const auto cursorWallDir =
                        wallDirection != nullptr ? wallDirection->TryInt32().value_or(0) : 0;
                    if (cursorWallDir < 0 || cursorWallDir > 3)
                        throw Base::ArgumentException("Invalid wallpaper direction");
                    const auto* fillValue = request.Find("fill");
                    const auto cursorFill = fillValue != nullptr && fillValue->kind() == Json::Kind::True;
                    if (!wallpaperCatalogCache)
                        wallpaperCatalogCache =
                            std::make_unique<WallpaperCatalog>(WallpaperCatalog::Open(game, language));
                    auto& catalog = *wallpaperCatalogCache;
                    if (cursorPattern == 0 || catalog.Contains(cursorPattern)) {
                        const int basePrice =
                            cursorPattern >= 256 && cursorPattern < 65534 ? catalog.Price(cursorPattern) : 0;
                        const auto [effectivePattern, previewWallMap] = ResolveDynamicLotMaterial(
                            *lot, ResourceType::Parse("WALm"), cursorPattern, WallpaperCatalog::DynamicEntries(game),
                            [&](int id) { catalog.SetDynamicPrice(id, basePrice); });
                        if (previewWallMap)
                            previewMaterialLot = std::make_shared<IffFile>(SceneExporter::WriteLotMaterialMap(
                                *lot, ResourceType::Parse("WALm"), "mLAW", *previewWallMap));
                        auto originalWalls = LotWalls::Read(*lot, *level);
                        previewWalls = LotWalls::Read(*lot, *level);
                        UnconstrainedFamilyBudget unconstrained;
                        const auto effectiveTiles = EffectiveLotTiles(*lot, &current);
                        WallpaperTool previewTool(*previewWalls, catalog, unconstrained, &effectiveTiles);
                        const auto erase = cursorPattern == 0;
                        int edge = 0;
                        auto side = 0;
                        if (const auto wallEdge = optionalNumber("wallEdge")) {
                            edge = *wallEdge;
                            side = optionalNumber("wallSide").value_or(0);
                        } else {
                            const auto segment = tileX >= 0 && tileX < LotWalls::Size && tileY >= 0 &&
                                                         tileY < LotWalls::Size
                                                     ? (previewWalls->At(tileX, tileY)[0] & 0x30)
                                                     : 0;
                            if (segment == 0x10 || segment == 0x20) {
                                edge = segment;
                                side = SceneExporter::DiagonalFacingSlotAndSide(segment, cameraOrientation).second;
                            } else {
                                edge = 1 << cursorWallDir;
                            }
                        }
                        if (cursorFill) {
                            const auto rooms = RoomMap::Build(*lot, *level, LotWidth(), LotHeight());
                            previewTool.Fill(rooms, tileX, tileY, effectivePattern, erase, side);
                        } else {
                            previewTool.Dot(tileX, tileY, edge, side, effectivePattern, erase);
                        }
                        changedWalls.emplace();
                        for (auto sy = 0; sy < LotWalls::Size; sy++) {
                            for (auto sx = 0; sx < LotWalls::Size; sx++) {
                                const auto differs = [&](int slot) {
                                    return previewWalls->GetPattern(sx, sy, slot) != originalWalls.GetPattern(sx, sy, slot);
                                };
                                if ((previewWalls->At(sx, sy)[0] & 0x30) != 0) {
                                    if (differs(6) || differs(7))
                                        for (auto d = 0; d < 4; d++) changedWalls->emplace(sx, sy, *level, d);
                                } else {
                                    if (differs(4)) changedWalls->emplace(sx, sy, *level, 0);
                                    if (differs(5)) changedWalls->emplace(sx, sy, *level, 1);
                                    if (differs(7)) changedWalls->emplace(sx, sy, *level, 2);
                                    if (differs(6)) changedWalls->emplace(sx, sy, *level, 3);
                                }
                            }
                        }
                    }
                }

                const auto sceneDir = SceneDirectory();
                auto usedFastPath = false;
                std::set<std::int16_t> ghostIds;
                std::vector<XObject*> ghostEntities;
                for (auto* member : members)
                    if (ghostIds.insert(member->Id).second) ghostEntities.push_back(member);
                struct SavedChild {
                    XObject* Child;
                    ObjectPosition Position;
                    std::int16_t Direction, ContainerId, ParentId;
                };
                std::vector<SavedChild> savedSlotChildren;
                std::optional<std::string> scenePath;
                const auto restore = [&] {
                    for (const auto& saved : savedSlotChildren) {
                        saved.Child->Position = saved.Position;
                        (*saved.Child)[ObjectData::Direction] = saved.Direction;
                        (*saved.Child)[ObjectData::ContainerId] = saved.ContainerId;
                        (*saved.Child)[ObjectData::ParentId] = saved.ParentId;
                    }
                    if (scenePath) {
                        InMemorySessionAssets::DeleteFile(*scenePath);
                        if (Base::FileExists(*scenePath)) Base::DeleteFile(*scenePath);
                    }
                };
                try {
                    if (!cursor && existing != nullptr) {
                        for (auto* existingMember : MultiTileMembers(current, existing)) {
                            auto* previewMember = memberLike(members, *existingMember, item);
                            const auto dirDelta = ((*previewMember)[ObjectData::Direction] -
                                                   (*existingMember)[ObjectData::Direction]) & 7;
                            for (auto* child : current.EnumerateContainedSlotChildren(existingMember)) {
                                if (!ghostIds.insert(child->Id).second) continue;
                                ghostEntities.push_back(child);
                                savedSlotChildren.push_back({child, child->Position, (*child)[ObjectData::Direction],
                                                             (*child)[ObjectData::ContainerId],
                                                             (*child)[ObjectData::ParentId]});
                                child->Position = previewMember->Position;
                                if ((!HasField(*child, ObjdField::MasterId) ||
                                     child->Definition[static_cast<std::size_t>(ObjdField::MasterId)] == 0) &&
                                    ((*child)[ObjectData::RotationNotches] == 0 ||
                                     (*child)[ObjectData::RotationNotches] == 2))
                                    (*child)[ObjectData::Direction] = static_cast<std::int16_t>(
                                        ((*child)[ObjectData::Direction] + dirDelta) & 7);
                                if ((*child)[ObjectData::ContainerId] == existingMember->ClockManagerIndex &&
                                    previewMember->ClockManagerIndex > 0)
                                    (*child)[ObjectData::ContainerId] = previewMember->ClockManagerIndex;
                                if ((*child)[ObjectData::ParentId] == existingMember->ClockManagerIndex &&
                                    previewMember->ClockManagerIndex > 0)
                                    (*child)[ObjectData::ParentId] = previewMember->ClockManagerIndex;
                            }
                        }
                    }

                    if (cursor && existing == nullptr && members.size() == 1 && *level <= viewLevel &&
                        SceneExporter::TryBuildCursorGhost(*registry, current, house, animationState, revision, sceneDir,
                                                           guid, item->Id, graphic, destination, direction,
                                                           cameraOrientation, LotWidth(), &item->DynamicSpriteFlags,
                                                           ghost)) {
                        if (changedWalls && !changedWalls->empty() && previewWalls) {
                            usedFastPath = SceneExporter::TryBuildWallPaintGhost(
                                previewMaterialLot ? *previewMaterialLot : *lot, current, game, sceneDir,
                                animationState, revision, *level, wallMode, *previewWalls, *changedWalls,
                                cameraOrientation, LotWidth(), wallPreviewGhost);
                            if (!usedFastPath) {
                                ghost.reset();
                                wallPreviewGhost.reset();
                            }
                        } else {
                            usedFastPath = true;
                        }
                    } else if (!cursor && (!changedWalls || changedWalls->empty()) &&
                               SceneExporter::TryBuildPlacementGhost(*registry, current, house, animationState, revision,
                                                                     sceneDir, ghostEntities, *level,
                                                                     cameraOrientation, LotWidth(), ghost)) {
                        usedFastPath = true;
                    }

                    if (!usedFastPath) {
                        if (changedWalls && !changedWalls->empty() && previewWalls)
                            exportLot = std::make_shared<IffFile>(previewWalls->WriteTo(*lot));

                        SceneExporter::BuildOptions options;
                        options.ShowLoweredPortals = true;
                        options.RaiseHoveredWalls = wallpaperBuildToolActive;
                        scenePath = SceneExporter::Export(
                            exportLot, current, *registry, game, sceneDir, house, 1000000 + ++previewRevision,
                            std::max(*level, viewLevel), wallMode, cameraOrientation, cutawayTile, roofsVisible, nullptr,
                            &cutawayRooms, CutawaySimTile(), cutawayZoom, 0, options);
                        const auto referenceScenePath =
                            Base::Path::Combine(sceneDir, "scene-" + std::to_string(revision) + ".json");
                        ghost = SceneExporter::PlacementGhost(*scenePath, ghostIds, referenceScenePath);
                        if (changedWalls && !changedWalls->empty())
                            wallPreviewGhost =
                                SceneExporter::WallPaintGhost(*scenePath, *changedWalls, referenceScenePath);
                    }
                } catch (...) {
                    restore();
                    throw;
                }
                restore();
            } catch (const Base::IOException&) {
            } catch (const Base::InvalidDataException&) {
            }
        }
    } catch (...) {
        removePreview();
        throw;
    }
    removePreview();
    if (!cursor && viewerMode == 2) EnsureTileCursor(current);
    const char* status = valid && catalogItem && effectivePrice > budget->ReadFamilyBudget() ? "InsufficientFunds"
                         : valid                                                           ? "Success"
                                                                                           : "CannotPlace";
    return Json::Object({{"schemaVersion", 1},
                         {"valid", std::string(status) == "Success"},
                         {"status", status},
                         {"direction", static_cast<int>(directionFlag)},
                         {"tiles", tiles},
                         {"ghost", ghost ? *ghost : Json()},
                         {"wallPreview", wallPreviewGhost ? *wallPreviewGhost : Json()}});
}

void SimulationServer::EnsureTileCursor(World& current) {
    if (tileCursor != nullptr && current.ObjectById(tileCursor->Id) != nullptr) return;
    auto* cursorObject = current.BuildCursorFactory ? current.BuildCursorFactory(TileCursorGuid) : nullptr;
    if (cursorObject == nullptr) return;
    cursorObject->Position = ObjectPosition{-16, -16, 1};
    current.Add(cursorObject);
    current.InitializeCreatedObject(cursorObject);
    tileCursor = cursorObject;
}

}  // namespace SimsSimulation
