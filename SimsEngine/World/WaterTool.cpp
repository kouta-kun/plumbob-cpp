#include "SimsEngine/World/WaterTool.hpp"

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
#include "SimsEngine/World/ToolSupport.hpp"
#include "SimsEngine/World/WallEdges.hpp"

namespace SimsEngine::World {

using Formats::ObjdField;
using Simulation::ObjectData;
using Simulation::XObject;
using ToolSupport::AlternativeType;
using ToolSupport::Definition;

PoolToolResult WaterTool::Rectangle(int fromX, int fromY, int toX, int toY, bool erase) {
    if (floors_->Level() != 1) throw Base::ArgumentException("Water can only be edited on the ground floor");
    const int left = std::min(fromX, toX);
    const int right = std::max(fromX, toX);
    const int top = std::min(fromY, toY);
    const int bottom = std::max(fromY, toY);
    if (left < 1 || top < 1 || right >= LotWalls::Size - 1 || bottom >= LotWalls::Size - 1)
        return Refused("outside-lot", erase);

    const auto corners = terrain_->Corners(fromX, fromY);
    const std::array<std::uint8_t, 4> reference{corners[0], corners[1], corners[2], corners[3]};
    std::vector<std::pair<int, int>> changed;
    for (int x = left; x <= right; x++)
        for (int y = top; y <= bottom; y++) {
            if (water_->IsWater(x, y, 1) != erase) continue;
            if (!tiles_->InsideLot(x, y) || (!erase && (!tiles_->Buildable(x, y, 1) || !SameCorners(x, y, reference))))
                return Refused("unbuildable", erase);
            std::vector<XObject*> objects;
            for (auto* item : world_->ObjectsAtTile(x, y, 1))
                if ((*item)[ObjectData::Hidden] == 0 && Definition(item, ObjdField::Type) != 9) objects.push_back(item);
            if (!erase) {
                if (std::ranges::any_of(objects, [](const XObject* item) {
                        return !(Definition(item, ObjdField::RoomSort) == 0 &&
                                 (Definition(item, ObjdField::BuildModeType) == 2 || AlternativeType(item, 2)));
                    }))
                    return Refused("occupied", erase);
                if (pools_->Occupies(x, y, 1)) return Refused("pool", erase);
                if (world_->LotFoundation && world_->LotFoundation->Occupies(x, y))
                    return Refused("foundation", erase);
                if (WallBlocks(x, y, left, top, right, bottom)) return Refused("blocked-by-wall", erase);
            } else if (!objects.empty()) {
                // The C# tests for accessories and water objects first, and refuses the same way either way.
                for (const auto* item : objects) {
                    if ((Definition(item, ObjdField::RoomSort) == 0 &&
                         (Definition(item, ObjdField::BuildModeType) == 7 || AlternativeType(item, 7))) ||
                        (isWaterObject_ && isWaterObject_(ToolSupport::TypeKey(item))))
                        break;
                }
                return Refused("occupied", erase);
            }
            changed.emplace_back(x, y);
        }

    if (changed.empty()) return Refused(erase ? "not-water" : "already-water", erase);

    const int price = catalog_->WaterPrice();
    const int charge = erase ? 0 : ToolSupport::Checked(std::int64_t{price} * static_cast<int>(changed.size()));
    if (charge > budget_->ReadFamilyBudget()) return Refused("insufficient-funds", erase, true);

    for (const auto& [x, y] : changed) {
        if (erase) {
            water_->ClearWater(x, y);
            if (floors_->At(x, y) == 65534) floors_->Set(x, y, 0);
        } else {
            water_->SetWater(x, y);
            floors_->Set(x, y, 0);
        }
    }
    if (charge != 0) budget_->AlterFamilyBudget(ExpenseCategory, charge);
    return {true,  erase ? "WATER_ERASE" : "WATER_RECT", static_cast<int>(changed.size()), charge, std::nullopt,
            false, budget_->ReadFamilyBudget()};
}

bool WaterTool::WallBlocks(int x, int y, int left, int top, int right, int bottom) {
    return WallBlocksFlooding(*walls_, x, y, left, top, right, bottom,
                              [this](int nx, int ny) { return water_->IsWater(nx, ny, 1); });
}

bool WaterTool::SameCorners(int x, int y, const std::array<std::uint8_t, 4>& reference) const {
    if (reference[0] != reference[1] || reference[0] != reference[2] || reference[0] != reference[3]) return false;
    const auto corners = terrain_->Corners(x, y);
    return corners[0] == reference[0] && corners[1] == reference[1] && corners[2] == reference[2] &&
           corners[3] == reference[3];
}

PoolToolResult WaterTool::Refused(const std::string& reason, bool erase, bool insufficientFunds) {
    return {false, erase ? "WATER_ERASE" : "WATER_RECT", 0, 0, reason, insufficientFunds,
            budget_->ReadFamilyBudget()};
}

}  // namespace SimsEngine::World
