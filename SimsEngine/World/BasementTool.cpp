#include "SimsEngine/World/BasementTool.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <vector>

#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/FloorTool.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsEngine/World/ToolSupport.hpp"
#include "SimsEngine/World/WallTool.hpp"

namespace SimsEngine::World {

using Formats::ObjdField;
using Simulation::ObjectData;
using Simulation::XObject;

namespace {

struct Edge {
    int FromX, FromY, ToX, ToY, NeighbourX, NeighbourY;
};

std::array<Edge, 4> Edges(int x, int y) {
    return {{{x, y, x, y + 1, x - 1, y},
             {x, y, x + 1, y, x, y - 1},
             {x + 1, y, x + 1, y + 1, x + 1, y},
             {x, y + 1, x + 1, y + 1, x, y + 1}}};
}

}  // namespace

BasementToolResult BasementTool::Dig(int fromX, int fromY, int toX, int toY, int floorPattern) {
    const std::string command = "BASEMENT_RECT";
    const auto rect = Bounds(fromX, fromY, toX, toY);
    if (!rect) return Refused(command, "outside-lot");
    if (UpperStoryUsesBasementLevel()) return Refused(command, "too-tall");
    const auto tiles = LotTiles::Read(*lot_);
    const auto terrain = LotTerrain::Read(*lot_);
    const auto pools = LotPool::Read(*lot_);
    const auto water = LotWater::Read(*lot_);
    const auto reference = terrain.ReferenceHeight(fromX, fromY);
    std::vector<std::pair<int, int>> fresh;
    for (int x = rect->Left; x <= rect->Right; x++)
        for (int y = rect->Top; y <= rect->Bottom; y++) {
            if (tiles.Dug(x, y)) continue;
            if (!tiles.InsideLot(x, y) || !tiles.Buildable(x, y, 1)) return Refused(command, "unbuildable");
            if (!terrain.IsFlatAt(x, y, reference)) return Refused(command, "uneven");
            if (pools.Occupies(x, y, 1)) return Refused(command, "pool");
            if (water.IsWater(x, y, 1)) return Refused(command, "water");
            fresh.emplace_back(x, y);
        }
    if (fresh.empty()) return Refused(command, "already-basement");

    const auto dugLot = LotTiles::WithDug(*lot_, fresh, true);
    const auto dugTiles = LotTiles::Read(dugLot);
    auto floors = LotFloors::Read(dugLot, Level);
    auto walls = LotWalls::Read(dugLot, Level);
    FloorTool floorTool(*world_, floors, *floorCatalog_, *budget_, &terrain, nullptr, &dugTiles, &walls);
    WallTool wallTool(*world_, walls, terrain, *wallCatalog_, *budget_, nullptr, &dugTiles, nullptr, &floors);
    const std::set<std::pair<int, int>> area(fresh.begin(), fresh.end());
    for (const auto& [x, y] : fresh) {
        bool laid = false;
        if (floors.At(x, y) == 0 && (!floorTool.Tile(x, y, floorPattern, laid) || !laid))
            return Refused(command, floorTool.InsufficientFunds() ? "insufficient-funds" : "blocked",
                           floorTool.InsufficientFunds());
        for (const auto& [fx, fy, tx, ty, nx, ny] : Edges(x, y)) {
            if (area.contains({nx, ny})) continue;
            if (!tiles.Dug(nx, ny))
                wallTool.Line(fx, fy, tx, ty, WallStyle, 0, false);
            else if (HasWall(walls, fx, fy, tx) && !OpensWall(fx, fy, tx))
                wallTool.Line(fx, fy, tx, ty, WallStyle, 0, true);
        }
    }
    if (wallTool.InsufficientFunds()) return Refused(command, "insufficient-funds", true);
    if (wallTool.Error() != 0) return Refused(command, "blocked");

    const int count = static_cast<int>(fresh.size());
    const int digging = ToolSupport::Checked(std::int64_t{TilePrice} * count);
    const int charge = ToolSupport::Checked(std::int64_t{digging} + floorTool.Pending() + wallTool.Pending());
    if (charge > budget_->ReadFamilyBudget()) return Refused(command, "insufficient-funds", true);
    floorTool.Commit();
    wallTool.Commit();
    budget_->AlterFamilyBudget(ExpenseCategory, digging);
    const int left = budget_->ReadFamilyBudget();
    return {true, command, count, charge, std::nullopt, false, left, walls.WriteTo(floors.WriteTo(dugLot))};
}

BasementToolResult BasementTool::Fill(int fromX, int fromY, int toX, int toY) {
    const std::string command = "BASEMENT_ERASE";
    const auto rect = Bounds(fromX, fromY, toX, toY);
    if (!rect) return Refused(command, "outside-lot");
    const auto tiles = LotTiles::Read(*lot_);
    std::vector<std::pair<int, int>> filled;
    for (int x = rect->Left; x <= rect->Right; x++)
        for (int y = rect->Top; y <= rect->Bottom; y++) {
            if (!tiles.Dug(x, y)) continue;
            if (Occupied(x, y)) return Refused(command, "occupied");
            filled.emplace_back(x, y);
        }
    if (filled.empty()) return Refused(command, "not-basement");

    const auto terrain = LotTerrain::Read(*lot_);
    auto floors = LotFloors::Read(*lot_, Level);
    auto walls = LotWalls::Read(*lot_, Level);
    FloorTool floorTool(*world_, floors, *floorCatalog_, *budget_, &terrain, nullptr, &tiles, &walls);
    WallTool wallTool(*world_, walls, terrain, *wallCatalog_, *budget_, nullptr, &tiles, nullptr, &floors);
    const std::set<std::pair<int, int>> area(filled.begin(), filled.end());
    const auto remains = [&](int x, int y) { return tiles.Dug(x, y) && !area.contains({x, y}); };
    try {
        for (const auto& [x, y] : filled) {
            if ((walls.At(x, y)[0] & 0x30) != 0) wallTool.Line(x, y, x + 1, y + 1, WallStyle, 0, true);
            if ((walls.At(x, y)[0] & 0x30) != 0) wallTool.Line(x, y + 1, x + 1, y, WallStyle, 0, true);
            bool lifted = false;
            if (floors.At(x, y) != 0 && (!floorTool.Tile(x, y, 0, lifted) || !lifted))
                return Refused(command, "occupied");
            for (const auto& [fx, fy, tx, ty, nx, ny] : Edges(x, y)) {
                if (remains(nx, ny))
                    wallTool.Line(fx, fy, tx, ty, WallStyle, 0, false);
                else if (HasWall(walls, fx, fy, tx))
                    wallTool.Line(fx, fy, tx, ty, WallStyle, 0, true);
            }
        }
    } catch (const Base::ArgumentException&) {
        return Refused(command, "occupied");
    }
    if (wallTool.Error() != 0 || std::ranges::any_of(filled, [&](const auto& tile) {
            return (walls.At(tile.first, tile.second)[0] & 0x30) != 0;
        }))
        return Refused(command, "occupied");

    const int count = static_cast<int>(filled.size());
    const int refund = -static_cast<int>(TilePrice * 0.800000011920929) * count;
    const int charge = ToolSupport::Checked(std::int64_t{refund} + floorTool.Pending() + wallTool.Pending());
    if (charge > budget_->ReadFamilyBudget()) return Refused(command, "insufficient-funds", true);
    floorTool.Commit();
    wallTool.Commit();
    budget_->AlterFamilyBudget(ExpenseCategory, refund);
    auto updated = LotTiles::WithDug(walls.WriteTo(floors.WriteTo(*lot_)), filled, false);
    const int left = budget_->ReadFamilyBudget();
    return {true, command, count, charge, std::nullopt, false, left, std::move(updated)};
}

bool BasementTool::HasWall(LotWalls& walls, int fromX, int fromY, int toX) {
    return (walls.At(fromX, fromY)[0] & (toX == fromX ? 1 : 2)) != 0;
}

bool BasementTool::OpensWall(int fromX, int fromY, int toX) {
    const int otherX = toX == fromX ? fromX - 1 : fromX;
    const int otherY = toX == fromX ? fromY : fromY - 1;
    const auto opens = [](const XObject* item) { return (*item)[ObjectData::WallPlacementFlags] != 0; };
    return std::ranges::any_of(world_->ObjectsAtTile(fromX, fromY, Level), opens) ||
           std::ranges::any_of(world_->ObjectsAtTile(otherX, otherY, Level), opens);
}

bool BasementTool::UpperStoryUsesBasementLevel() {
    return !LotTiles::HasBasement(*lot_) &&
           (LotFloors::HasNonEmptyFloor(*lot_, Level) || LotWalls::HasNonEmptyWalls(*lot_, Level) ||
            std::ranges::any_of(world_->WalkOrder, [](const XObject* item) {
                return item->Position.Height == Level && (item->Position.X > 0 || item->Position.Y > 0);
            }));
}

bool BasementTool::Occupied(int x, int y) {
    return std::ranges::any_of(world_->ObjectsAtTile(x, y, Level), [](const XObject* item) {
        return ToolSupport::Definition(item, ObjdField::Type) != CursorObjectType;
    });
}

std::optional<BasementTool::Rect> BasementTool::Bounds(int fromX, int fromY, int toX, int toY) {
    const int left = std::min(fromX, toX);
    const int right = std::max(fromX, toX);
    const int top = std::min(fromY, toY);
    const int bottom = std::max(fromY, toY);
    if (left < 2 || top < 2 || right >= LotWalls::Size - 2 || bottom >= LotWalls::Size - 2) return std::nullopt;
    return Rect{left, top, right, bottom};
}

BasementToolResult BasementTool::Refused(const std::string& command, const std::string& reason,
                                         bool insufficientFunds) {
    return {false, command, 0, 0, reason, insufficientFunds, budget_->ReadFamilyBudget(), std::nullopt};
}

}  // namespace SimsEngine::World
