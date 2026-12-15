#include "SimsEngine/World/PoolTool.hpp"

#include <algorithm>
#include <vector>

#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsEngine/World/ToolSupport.hpp"
#include "SimsEngine/World/WallEdges.hpp"

namespace SimsEngine::World {

using Formats::ObjdField;
using Simulation::ObjectData;
using Simulation::XObject;
using ToolSupport::AlternativeType;
using ToolSupport::Definition;

PoolToolResult PoolTool::Rectangle(int fromX, int fromY, int toX, int toY, bool erase) {
    if (floors_->Level() != 1) throw Base::ArgumentException("Pools can only be edited on the ground floor");
    const int left = std::min(fromX, toX);
    const int right = std::max(fromX, toX);
    const int top = std::min(fromY, toY);
    const int bottom = std::max(fromY, toY);
    if (left < 1 || top < 1 || right >= LotWalls::Size - 1 || bottom >= LotWalls::Size - 1)
        return Refused("outside-lot");

    const auto corners = terrain_->Corners(fromX, fromY);
    const std::array<std::uint8_t, 4> reference{corners[0], corners[1], corners[2], corners[3]};
    std::vector<std::pair<int, int>> changed;
    for (int x = left; x <= right; x++)
        for (int y = top; y <= bottom; y++) {
            if (pools_->IsPool(x, y, 1) != erase) continue;
            if (!tiles_->InsideLot(x, y) || (!erase && (!tiles_->Buildable(x, y, 1) || !SameCorners(x, y, reference))))
                return Refused("unbuildable");
            if (!erase && water_ && water_->IsWater(x, y, 1)) return Refused("water");
            if (!erase && world_->LotFoundation && world_->LotFoundation->Occupies(x, y)) return Refused("foundation");
            if (!erase && std::ranges::any_of(world_->ObjectsAtTile(x, y, 1), [](const XObject* item) {
                    return (*item)[ObjectData::Hidden] == 0 && Definition(item, ObjdField::Type) != CursorObjectType &&
                           !(Definition(item, ObjdField::RoomSort) == 0 &&
                             (Definition(item, ObjdField::BuildModeType) == WindowBuildModeType ||
                              AlternativeType(item, WindowBuildModeType)));
                }))
                return Refused("occupied");
            if (erase) {
                if (const auto refusal = DepoolRefusal(x, y)) return Refused(*refusal);
            }
            if (!erase && WallBlocks(x, y, left, top, right, bottom)) return Refused("blocked-by-wall");
            changed.emplace_back(x, y);
        }

    if (changed.empty()) return Refused(erase ? "not-pool" : "already-pool");

    const int price = catalog_->Price(PoolPattern);
    const int charge = erase ? 0 : ToolSupport::Checked(std::int64_t{price} * static_cast<int>(changed.size()));
    if (charge > budget_->ReadFamilyBudget()) return Refused("insufficient-funds", true);

    for (const auto& [x, y] : changed) {
        if (erase)
            pools_->RemovePool(x, y);
        else
            pools_->AddPool(x, y);
        floors_->Set(x, y, erase ? std::uint16_t{0} : PoolPattern);
    }
    pools_->RebuildDeck(*tiles_, *terrain_, *walls_, [this](int x, int y) {
        return std::ranges::any_of(world_->ObjectsAtTile(x, y, 1), [](const XObject* item) {
            return (*item)[ObjectData::Hidden] == 0 && Definition(item, ObjdField::Type) != CursorObjectType;
        });
    });
    if (charge != 0) budget_->AlterFamilyBudget(ExpenseCategory, charge);
    return {true,  erase ? "POOL_ERASE" : "POOL_RECT", static_cast<int>(changed.size()), charge, std::nullopt,
            false, budget_->ReadFamilyBudget()};
}

std::optional<std::string> PoolTool::DepoolRefusal(int x, int y) {
    if (const auto* rooms = world_->LotRoomMaps.Find(1)) {
        const auto room = (*rooms)->RoomAt(x, y);
        if (room < 0xfffb && pools_->IsPool(x, y, 1) &&
            std::ranges::any_of(world_->ObjectTableEntries(), [&](const XObject* item) {
                return item && static_cast<std::uint16_t>((*item)[ObjectData::Room]) == room;
            }))
            return "pool-room-not-empty";
    }
    const bool accessory = std::ranges::any_of(world_->ObjectsAtTile(x, y, 1), [this](const XObject* item) {
        return (*item)[ObjectData::Hidden] == 0 && Definition(item, ObjdField::Type) != CursorObjectType &&
               ((Definition(item, ObjdField::RoomSort) == 0 &&
                 (Definition(item, ObjdField::BuildModeType) == PoolAccessoryBuildModeType ||
                  AlternativeType(item, PoolAccessoryBuildModeType))) ||
                (isPoolAccessory_ && isPoolAccessory_(ToolSupport::TypeKey(item))));
    });
    if (accessory) return "pool-accessory";
    return std::nullopt;
}

bool PoolTool::WallBlocks(int x, int y, int left, int top, int right, int bottom) {
    return WallBlocksFlooding(*walls_, x, y, left, top, right, bottom,
                              [this](int nx, int ny) { return pools_->IsPool(nx, ny, 1); });
}

bool PoolTool::SameCorners(int x, int y, const std::array<std::uint8_t, 4>& reference) const {
    if (reference[0] != reference[1] || reference[0] != reference[2] || reference[0] != reference[3]) return false;
    const auto corners = terrain_->Corners(x, y);
    return corners[0] == reference[0] && corners[1] == reference[1] && corners[2] == reference[2] &&
           corners[3] == reference[3];
}

PoolToolResult PoolTool::Refused(const std::string& reason, bool insufficientFunds) {
    return {false,
            reason == "not-pool" ? "POOL_ERASE" : "POOL_RECT",
            0,
            0,
            reason,
            insufficientFunds,
            budget_->ReadFamilyBudget()};
}

}  // namespace SimsEngine::World
