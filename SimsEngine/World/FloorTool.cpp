#include "SimsEngine/World/FloorTool.hpp"

#include <algorithm>
#include <vector>

#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsEngine/World/ToolSupport.hpp"

namespace SimsEngine::World {

using Simulation::ObjectData;
using Simulation::XObject;
using ToolSupport::Flags;

namespace {

// Whether anything on the tile stops its floor being lifted or laid.
bool BlocksLifting(const std::vector<XObject*>& objects, bool upper) {
    return std::ranges::any_of(objects, [&](const XObject* item) {
        return (Flags(item, ObjectData::PlacementFlags) & 2) == 0 ||
               (upper && (Flags(item, ObjectData::PlacementFlags) & 0x200) == 0);
    });
}
bool BlocksLaying(const std::vector<XObject*>& objects) {
    return std::ranges::any_of(
        objects, [](const XObject* item) { return (Flags(item, ObjectData::PlacementFlags) & 1) == 0; });
}

}  // namespace

int FloorTool::Rectangle(int fromX, int fromY, int toX, int toY, int pattern, int half) {
    int changed = 0;
    for (int x = std::min(fromX, toX); x <= std::max(fromX, toX); x++)
        for (int y = std::min(fromY, toY); y <= std::max(fromY, toY); y++) {
            const bool singleTile = fromX == toX && fromY == toY;
            bool tileChanged = false;
            if (Tile(x, y, pattern, tileChanged, singleTile ? half : 0, !singleTile) && tileChanged) changed++;
        }
    return changed;
}

int FloorTool::Fill(const RoomMap& rooms, int x, int y, int pattern, int half) {
    if (x < 0 || x >= LotFloors::Size || y < 0 || y >= LotFloors::Size) return 0;
    if (half < 0 || half > 4) throw Base::ArgumentOutOfRangeException("half");
    static constexpr std::pair<int, int> Samples[] = {{8, 8}, {12, 4}, {4, 12}, {4, 4}, {12, 12}};
    const auto [sampleX, sampleY] = Samples[half];
    const auto room = rooms.RoomAtPosition(x * 16 + sampleX, y * 16 + sampleY);
    if (room == RoomMap::NoRoom || (room & 0x3ff) == 0) return 0;
    const int initialPending = pending_;
    struct Saved {
        int X, Y;
        std::uint16_t Floor, Wall2, Wall4;
        bool HadWall;
    };
    std::vector<Saved> snapshot;
    int changed = 0;

    const auto tryTile = [&](int tileX, int tileY, int tileHalf) {
        const auto previousFloor = floors_->At(tileX, tileY);
        std::uint16_t wall2 = 0, wall4 = 0;
        const bool hadWall = walls_ != nullptr;
        if (walls_) {
            wall2 = walls_->GetStyle(tileX, tileY, 0);
            wall4 = walls_->GetPattern(tileX, tileY, 4);
        }
        bool tileChanged = false;
        if (!Tile(tileX, tileY, pattern, tileChanged, tileHalf)) {
            if (insufficientFunds_) {
                for (std::size_t i = snapshot.size(); i-- > 0;) {
                    const auto& item = snapshot[i];
                    floors_->Set(item.X, item.Y, item.Floor);
                    if (item.HadWall && walls_) {
                        walls_->SetStyle(item.X, item.Y, 0, item.Wall2);
                        walls_->SetPattern(item.X, item.Y, 4, item.Wall4);
                    }
                }
                pending_ = initialPending;
                insufficientFunds_ = true;
                return false;
            }
            return true;
        }
        if (tileChanged) {
            snapshot.push_back({tileX, tileY, previousFloor, wall2, wall4, hadWall});
            changed++;
        }
        return true;
    };

    for (const auto& [tileX, tileY] : rooms.TilesInRoom(room))
        if (!tryTile(tileX, tileY, 0)) return 0;
    if (walls_) {
        struct Candidate {
            int Half, X, Y;
        };
        for (int tileY = 1; tileY < LotFloors::Size - 1; tileY++)
            for (int tileX = 1; tileX < LotFloors::Size - 1; tileX++) {
                const int diagonal = walls_->At(tileX, tileY)[0] & 0x30;
                if (diagonal == 0) continue;
                const Candidate first = diagonal == 0x20 ? Candidate{1, 12, 4} : Candidate{3, 4, 4};
                const Candidate second = diagonal == 0x20 ? Candidate{2, 4, 12} : Candidate{4, 12, 12};
                std::vector<Candidate> matching;
                for (const auto& candidate : {first, second})
                    if (rooms.RoomAtPosition(tileX * 16 + candidate.X, tileY * 16 + candidate.Y) == room)
                        matching.push_back(candidate);
                for (const auto& candidate : matching)
                    if (!tryTile(tileX, tileY, candidate.Half)) return 0;
            }
    }
    return changed;
}

bool FloorTool::Tile(int x, int y, int pattern, bool& changed, int half, bool bothDiagonalSides) {
    changed = false;
    if (x < 1 || y < 1 || x > LotFloors::Size - 2 || y > LotFloors::Size - 2) return false;
    if (tiles_ && !tiles_->InsideLot(x, y)) return false;
    if (walls_) {
        const auto wall = walls_->At(x, y);
        if ((wall[0] & 0x30) != 0) return DiagonalTile(x, y, pattern, half, bothDiagonalSides, wall, changed);
    }
    const auto existing = floors_->At(x, y);
    const bool isDeck = floors_->Level() == 1 && pool_ && pool_->IsDeck(x, y, 1);
    if (existing == pattern && !(pattern == 0 && isDeck)) return true;
    const auto objects = world_->ObjectsAtTile(x, y, floors_->Level());
    int cost = 0;
    if (pattern == 0) {
        cost = static_cast<int>(-0.5 - catalog_->Price(existing) * RefundFactor);
        if (!Affordable(cost)) return Refuse();
        insufficientFunds_ = false;
        if (BlocksLifting(objects, floors_->Level() > 1)) return true;
    } else {
        cost = catalog_->Price(pattern);
        if (!Affordable(cost)) return Refuse();
        insufficientFunds_ = false;
        if (!FlatTile(x, y) || (tiles_ && !tiles_->Buildable(x, y, floors_->Level())) ||
            (pool_ && pool_->IsPool(x, y, floors_->Level())) ||
            (water_ && water_->IsWater(x, y, floors_->Level())) || BlocksLaying(objects))
            return true;
    }
    floors_->Set(x, y, ToolSupport::CheckedWord(pattern));
    if (isDeck) pool_->ClearDeck(x, y);
    pending_ += cost;
    changed = true;
    return true;
}

// Diagonal tiles store the two half-tile floor patterns in wall bytes 2 and 4 with the floor itself 0xFF.
bool FloorTool::DiagonalTile(int x, int y, int pattern, int half, bool bothSides, std::span<std::uint8_t> wall,
                             bool& changed) {
    changed = false;
    if (half < 0 || half > 4) throw Base::ArgumentOutOfRangeException("half");
    const int diagonal = wall[0] & 0x30;
    const int targetByte = diagonal == 0x20 ? (half == 1 ? 4 : 2) : (half == 4 ? 4 : 2);
    const int otherByte = targetByte == 2 ? 4 : 2;
    const auto getSlot = [&](int slotByte) {
        return slotByte == 2 ? walls_->GetStyle(x, y, 0) : walls_->GetPattern(x, y, 4);
    };
    const auto setSlot = [&](int slotByte, std::uint16_t value) {
        if (slotByte == 2)
            walls_->SetStyle(x, y, 0, value);
        else
            walls_->SetPattern(x, y, 4, value);
    };

    if (getSlot(targetByte) == pattern) return true;

    int cost = catalog_->Price(pattern);
    if (!bothSides) cost = (cost + (cost < 0 ? 1 : 0)) >> 1;
    if (!Affordable(cost)) return Refuse();
    insufficientFunds_ = false;
    const auto objects = world_->ObjectsAtTile(x, y, floors_->Level());
    if (pattern == 0) {
        if (BlocksLifting(objects, floors_->Level() > 1)) return true;
    } else if (!FlatTile(x, y) || (tiles_ && !tiles_->Buildable(x, y, floors_->Level())) ||
               (pool_ && pool_->IsPool(x, y, floors_->Level())) ||
               (water_ && water_->IsWater(x, y, floors_->Level())) || BlocksLaying(objects)) {
        return true;
    }

    const auto previousFloor = floors_->At(x, y);
    const auto nextValue = ToolSupport::CheckedWord(pattern);
    setSlot(targetByte, nextValue);
    if (bothSides) {
        if (getSlot(otherByte) != nextValue) setSlot(otherByte, nextValue);
    } else if (previousFloor != 0xff) {
        setSlot(otherByte, previousFloor);
    }
    floors_->Set(x, y, static_cast<std::uint16_t>(pattern == 0 && getSlot(otherByte) == 0 ? 0 : 0xff));
    pending_ += cost;
    changed = true;
    return true;
}

bool FloorTool::FlatTile(int x, int y) const {
    if (!terrain_) return true;
    const auto corners = terrain_->Corners(x, y);
    return corners[0] == corners[1] && corners[0] == corners[2] && corners[0] == corners[3];
}

int FloorTool::Commit() {
    const int amount = pending_;
    budget_->AlterFamilyBudget(ExpenseCategory, amount);
    pending_ = 0;
    return amount;
}

bool FloorTool::Affordable(int cost) const { return cost < 1 || pending_ + cost <= budget_->ReadFamilyBudget(); }

}  // namespace SimsEngine::World
