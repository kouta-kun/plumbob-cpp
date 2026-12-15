#include "SimsEngine/World/WallTool.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>

#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsEngine/World/ToolSupport.hpp"
#include "SimsEngine/World/WallCatalog.hpp"

namespace SimsEngine::World {

using Formats::ObjdField;
using Simulation::ObjectData;
using Simulation::SimulationWorld;
using Simulation::XObject;
using ToolSupport::Definition;
using ToolSupport::Flags;
using ToolSupport::IsPerson;

namespace {

template <std::size_t N>
bool Contains(const std::array<int, N>& values, int value) {
    return std::ranges::find(values, value) != values.end();
}
bool IsDiagonal(int bit) { return bit == 0x10 || bit == 0x20; }
// The tile on the other side of a north or west wall.
std::pair<int, int> Across(int x, int y, int bit) {
    return bit == 1 ? std::pair{x - 1, y} : std::pair{x, y - 1};
}
int Turns(const XObject* item) { return ((*item)[ObjectData::Direction] & 7) >> 1; }

}  // namespace

int WallTool::Line(int fromX, int fromY, int toX, int toY, int style, int pattern, bool erase) {
    Validate(fromX, fromY);
    Validate(toX, toY);
    const int dx = toX - fromX;
    const int dy = toY - fromY;
    if (dx != 0 && dy != 0 && std::abs(dx) != std::abs(dy))
        throw Base::NotSupportedException("A wall line must be axis-aligned or 45-degree diagonal");
    if (dx == 0 && dy == 0) return 0;
    if (!erase && !catalog_->Contains(style))
        throw Base::ArgumentException("Wall style " + std::to_string(style) + " is not in the build catalog");
    if (pattern < 0 || pattern > 255) throw Base::ArgumentException("Wall pattern must fit a byte");

    const auto edges = Edges(fromX, fromY, toX, toY);

    insufficientFunds_ = false;
    if (!erase && CrossesFoundation(edges)) {
        Fail(CrossesFoundationEdge);
        return 0;
    }

    const auto reference = terrain_->ReferenceHeight(fromX, fromY);
    int applied = 0;
    for (const auto& [x, y, bit] : edges)
        if (erase ? Erase(x, y, bit) : Add(x, y, bit, style, pattern, reference)) applied++;
    return applied;
}

int WallTool::Rectangle(int x, int y, int width, int height, int style, int pattern) {
    if (width <= 0 || height <= 0 || width > 128 || height > 128)
        throw Base::ArgumentException("A wall rectangle must have positive extents no greater than 128 tiles");
    struct Side {
        int FromX, FromY, ToX, ToY;
    };
    const std::array<Side, 4> corners{{{x, y, x + width, y},
                                       {x, y, x, y + height},
                                       {x, y + height, x + width, y + height},
                                       {x + width, y, x + width, y + height}}};
    if (std::ranges::any_of(corners, [this](const Side& side) {
            return CrossesFoundation(Edges(side.FromX, side.FromY, side.ToX, side.ToY));
        })) {
        insufficientFunds_ = false;
        Fail(CrossesFoundationEdge);
        return 0;
    }
    int changed = 0;
    bool insufficientFunds = false;
    for (const auto& [fromX, fromY, toX, toY] : corners) {
        changed += Line(fromX, fromY, toX, toY, style, pattern, false);
        insufficientFunds |= insufficientFunds_;
    }
    insufficientFunds_ = insufficientFunds;
    return changed;
}

bool WallTool::Add(int x, int y, int bit, int style, int pattern, std::uint8_t reference) {
    const auto record = walls_->At(x, y);
    const bool diagonal = IsDiagonal(bit);
    if ((record[0] & bit) != 0) {
        const int slot = bit == 1 ? 2 : 3;
        if (Scaffold || diagonal || !Contains(OpeningStyles, record[slot])) return false;
        int sold = 0;
        if (!TrySellOpening(x, y, bit, sold)) return false;
        record[slot] = 1;
        pending_ -= sold;
        return true;
    }
    if (diagonal ? (record[0] & 0x33) != 0 : (record[0] & 0x30) != 0) return Fail(0xb);
    if (SegmentBlockedBySimOrInUseObject(x, y, bit, diagonal)) return Fail(0xb);
    if (!Contains(FenceStyles, style)) {
        bool flat = terrain_->IsFlatAt(x, y, reference);
        if (!diagonal) {
            const auto [nx, ny] = Across(x, y, bit);
            flat &= terrain_->IsFlatAt(nx, ny, reference);
        }
        if (!flat) return Fail(0x11);
    }
    if (tiles_ && !tiles_->InsideLot(x, y)) return Fail(0);
    if (TileTestFails(x, y, bit)) return Fail(0);
    if (tiles_ && !Contains(FenceStyles, style) && Unbuildable(x, y, bit, diagonal)) return Fail(0x20);
    if (diagonal) {
        if (std::ranges::any_of(world_->ObjectsAtTile(x, y, walls_->Level()), [](const XObject* item) {
                return !IsPerson(item) && Definition(item, ObjdField::Type) != CursorObjectType;
            }))
            return Fail(0xb);
    } else if (!EdgeObjects(x, y, bit, ClearFlags).empty()) {
        return Fail(0xb);
    }
    if (pool_ && PoolBlocks(x, y, bit, diagonal)) return Fail(0x1d);
    if (water_ && WaterBlocks(x, y, bit, diagonal)) return Fail(0x1d);
    if (DiagonalConflict(x, y, bit)) return Fail(0);
    const int cost = catalog_->Price(style);
    if (cost >= 1 && pending_ + cost > budget_->ReadFamilyBudget()) {
        insufficientFunds_ = true;
        return Fail(0);
    }
    record[0] |= static_cast<std::uint8_t>(bit);
    const bool scaffold = Scaffold && !Contains(FenceStyles, style);
    if (scaffold) {
        style = ScaffoldStyle;
        pattern = ScaffoldStyle;
    }
    if (diagonal) {
        walls_->SetStyle(x, y, 0, 0);
        walls_->SetPattern(x, y, 4, 0);
        walls_->SetStyle(x, y, 1, static_cast<std::uint16_t>(style));
        walls_->SetPattern(x, y, bit == 0x10 ? 7 : 6, static_cast<std::uint16_t>(pattern));
        if (scaffold) walls_->SetPattern(x, y, bit == 0x10 ? 6 : 7, ScaffoldStyle);
    } else {
        const auto [nx, ny] = Across(x, y, bit);
        walls_->SetStyle(x, y, bit == 1 ? 0 : 1, static_cast<std::uint16_t>(style));
        walls_->SetPattern(x, y, bit == 1 ? 4 : 5, static_cast<std::uint16_t>(pattern));
        walls_->At(nx, ny)[0] |= static_cast<std::uint8_t>(bit == 1 ? 4 : 8);
        if (scaffold) walls_->SetPattern(nx, ny, bit == 1 ? 7 : 6, ScaffoldStyle);
    }
    pending_ += cost;
    return true;
}

bool WallTool::Erase(int x, int y, int bit, LotFloors* overrideFloors) {
    const auto record = walls_->At(x, y);
    if ((record[0] & bit) == 0) return false;
    const bool diagonal = IsDiagonal(bit);
    if (!diagonal) {
        const auto unsellable = [this](XObject* item) {
            return Definition(item, ObjdField::Type) == OpeningObjectType && !world_->CanSellObject(item);
        };
        const auto onTile = world_->ObjectsAtTile(x, y, walls_->Level());
        if (std::ranges::any_of(onTile,
                                [&](XObject* item) { return !IsPerson(item) && unsellable(item); }) ||
            std::ranges::any_of(EdgeObjects(x, y, bit, OpeningFlags), unsellable))
            return Fail(0x23);
        if (std::ranges::any_of(EdgeObjects(x, y, bit, OpeningFlags), [](const XObject* item) {
                return Definition(item, ObjdField::Type) != OpeningObjectType;
            }))
            return Fail(0xb);
    }
    const int style = walls_->GetStyle(x, y, !diagonal && bit == 1 ? 0 : 1);
    int objectRefund = 0;
    if (!diagonal && Contains(OpeningStyles, style) && TrySellOpening(x, y, bit, objectRefund))
        walls_->SetStyle(x, y, bit == 1 ? 0 : 1, 1);
    const int refund = static_cast<int>(objectRefund + catalog_->Price(style) * RefundFactor);
    if (diagonal) {
        // Erasing a diagonal wall on a split floor (0xFF) restores the flat pattern.
        auto* targetFloors = overrideFloors ? overrideFloors : floors_;
        if (targetFloors && targetFloors->At(x, y) == 0xff) {
            const auto diagonalPattern = walls_->GetPattern(x, y, 4);
            targetFloors->Set(x, y, diagonalPattern != 0 ? diagonalPattern : walls_->GetStyle(x, y, 0));
        }
    }
    record[0] &= static_cast<std::uint8_t>(~bit);
    if (!diagonal) {
        const auto [nx, ny] = Across(x, y, bit);
        walls_->At(nx, ny)[0] &= static_cast<std::uint8_t>(bit == 1 ? ~4 : ~8);
        walls_->SetPattern(nx, ny, bit == 1 ? 7 : 6, 0);
    }
    pending_ -= refund;
    return true;
}

bool WallTool::TrySellOpening(int x, int y, int bit, int& refund) {
    XObject* item = nullptr;
    for (auto* candidate : world_->ObjectsAtTile(x, y, walls_->Level()))
        if (!IsPerson(candidate) && Definition(candidate, ObjdField::Type) == OpeningObjectType &&
            OpensOn(candidate, bit)) {
            item = candidate;
            break;
        }
    if (!item)
        for (auto* candidate : EdgeObjects(x, y, bit, OpeningFlags))
            if (Definition(candidate, ObjdField::Type) == OpeningObjectType) {
                item = candidate;
                break;
            }
    if (!item || !world_->CanSellObject(item)) {
        refund = 0;
        return false;
    }
    const auto portalWallEdges = CollectPortalWallEdges(item);
    refund = static_cast<int>(world_->ObjectSaleValue(item) * RefundFactor + 0.5);
    world_->DemolishObject(item, true);
    ResetPortalWallEdges(portalWallEdges);
    return true;
}

std::vector<WallTool::PortalEdge> WallTool::CollectPortalWallEdges(XObject* item) {
    static constexpr auto StyleField = static_cast<std::size_t>(ObjdField::WallStyle);
    std::vector<PortalEdge> edges;
    const auto members = world_->MultiTileMembers(item);
    const bool hasExplicitWallStyle = std::ranges::any_of(members, [](const XObject* member) {
        return member->Definition.size() > StyleField && member->Definition[StyleField] != 0;
    });
    for (const auto* member : members) {
        const std::int16_t expectedStyle =
            member->Definition.size() > StyleField ? member->Definition[StyleField] : std::int16_t{0};
        if (hasExplicitWallStyle && expectedStyle == 0) continue;
        if (member->Position.Height != walls_->Level()) continue;
        const int tileX = member->Position.X >> 4;
        const int tileY = member->Position.Y >> 4;
        if (tileX <= 0 || tileY <= 0 || tileX >= LotWalls::Size - 1 || tileY >= LotWalls::Size - 1) continue;
        const auto flags = Flags(member, ObjectData::WallPlacementFlags);
        const int turns = Turns(member);
        for (const auto& [local, flag] : OpeningFlags) {
            if ((flags & flag) == 0) continue;
            PortalEdge edge{-1, -1, 0, expectedStyle};
            switch (SimulationWorld::RotatePlacementWallBit(local, turns)) {
                case 1: edge = {tileX, tileY, 1, expectedStyle}; break;
                case 2: edge = {tileX, tileY, 2, expectedStyle}; break;
                case 4: edge = {tileX + 1, tileY, 1, expectedStyle}; break;
                case 8: edge = {tileX, tileY + 1, 2, expectedStyle}; break;
                default: break;
            }
            if (edge.OwnerBit == 0 || edge.OwnerX < 0 || edge.OwnerY < 0 || edge.OwnerX >= LotWalls::Size ||
                edge.OwnerY >= LotWalls::Size)
                continue;
            edges.push_back(edge);
        }
    }
    return edges;
}

void WallTool::ResetPortalWallEdges(const std::vector<PortalEdge>& edges) {
    for (const auto& edge : edges) {
        const auto cell = walls_->At(edge.OwnerX, edge.OwnerY);
        if ((cell[0] & edge.OwnerBit) == 0) continue;
        const int styleIndex = edge.OwnerBit == 1 ? 2 : 3;
        if (Contains(OpeningStyles, cell[styleIndex]) ||
            (edge.ExpectedStyle > 0 && edge.ExpectedStyle <= 0xff &&
             cell[styleIndex] == static_cast<std::uint8_t>(edge.ExpectedStyle)))
            cell[styleIndex] = 1;
    }
}

bool WallTool::SegmentBlockedBySimOrInUseObject(int x, int y, int bit, bool diagonal) {
    std::vector<std::pair<int, int>> candidates{{x, y}};
    if (!diagonal) candidates.push_back(Across(x, y, bit));
    for (const auto& [tx, ty] : candidates) {
        if (tx < 1 || ty < 1 || tx > LotWalls::Size - 2 || ty > LotWalls::Size - 2) continue;
        for (auto* item : world_->ObjectsAtTile(tx, ty, walls_->Level())) {
            if ((*item)[ObjectData::Hidden] != 0) continue;
            if (IsPerson(item) || Definition(item, ObjdField::Type) == 2 || (*item)[ObjectData::UseCount] > 0)
                return true;
            if (std::ranges::any_of(world_->MultiTileMembers(item),
                                    [](const XObject* member) { return (*member)[ObjectData::UseCount] > 0; }))
                return true;
        }
    }
    return false;
}

bool WallTool::OpensOn(const XObject* item, int bit) {
    const auto flags = Flags(item, ObjectData::WallPlacementFlags);
    const int turns = Turns(item);
    for (const auto& [local, flag] : OpeningFlags)
        if ((flags & flag) != 0 &&
            SimulationWorld::RotatePlacementWallBit(local, turns) == static_cast<std::uint32_t>(bit))
            return true;
    return false;
}

std::vector<WallTool::WallEdge> WallTool::Edges(int fromX, int fromY, int toX, int toY) {
    const int dx = toX - fromX;
    const int dy = toY - fromY;
    std::vector<WallEdge> edges;
    if (dy == 0) {
        for (int x = std::min(fromX, toX); x < std::max(fromX, toX); x++) edges.push_back({x, fromY, 2});
    } else if (dx == 0) {
        for (int y = std::min(fromY, toY); y < std::max(fromY, toY); y++) edges.push_back({fromX, y, 1});
    } else {
        const int leftX = fromX < toX ? fromX : toX;
        const int leftY = fromX < toX ? fromY : toY;
        const bool rising = (dx > 0) == (dy > 0);
        for (int i = 0; i < std::abs(dx); i++)
            edges.push_back(rising ? WallEdge{leftX + i, leftY + i, 0x20} : WallEdge{leftX + i, leftY - i - 1, 0x10});
    }
    return edges;
}

bool WallTool::CrossesFoundation(const std::vector<WallEdge>& edges) const {
    if (!Foundation || walls_->Level() != 1 || edges.size() < 2) return false;
    const auto lift = [this](const WallEdge& edge) {
        if (edge.Bit == 1) return Foundation->EdgeLift(edge.X, edge.Y, edge.X - 1, edge.Y);
        if (edge.Bit == 2) return Foundation->EdgeLift(edge.X, edge.Y, edge.X, edge.Y - 1);
        return Foundation->TileTopLift(edge.X, edge.Y);
    };
    const float first = lift(edges[0]);
    return std::ranges::any_of(edges, [&](const WallEdge& edge) { return lift(edge) != first; });
}

int WallTool::Commit() {
    const int amount = pending_;
    if (amount != 0) budget_->AlterFamilyBudget(ExpenseCategory, amount);
    pending_ = 0;
    return amount;
}

bool WallTool::DiagonalConflict(int x, int y, int bit) {
    const auto has = [this](int tx, int ty, int mask) {
        return tx >= 1 && tx <= LotWalls::Size - 2 && ty >= 1 && ty <= LotWalls::Size - 2 &&
               (walls_->At(tx, ty)[0] & mask) != 0;
    };
    switch (bit) {
        case 1: return has(x - 1, y - 1, 0x10) || has(x, y + 1, 0x10) || has(x, y - 1, 0x20) || has(x - 1, y + 1, 0x20);
        case 2: return has(x - 1, y - 1, 0x10) || has(x + 1, y, 0x10) || has(x - 1, y, 0x20) || has(x + 1, y - 1, 0x20);
        case 0x10: return has(x - 1, y - 1, 4 | 8) || has(x + 1, y + 1, 1 | 2);
        case 0x20: return has(x - 1, y + 1, 2 | 4) || has(x + 1, y - 1, 1 | 8);
        default: return false;
    }
}

bool WallTool::TileTestFails(int x, int y, int bit) {
    if (IsDiagonal(bit)) return (walls_->At(x, y)[0] & 0xf) != 0;
    const auto [nx, ny] = Across(x, y, bit);
    return (walls_->At(nx, ny)[0] & 0x30) != 0;
}

bool WallTool::Unbuildable(int x, int y, int bit, bool diagonal) const {
    if (tiles_->Buildable(x, y, walls_->Level())) return false;
    if (diagonal) return true;
    const auto [nx, ny] = Across(x, y, bit);
    return !tiles_->Buildable(nx, ny, walls_->Level());
}

bool WallTool::PoolBlocks(int x, int y, int bit, bool diagonal) const {
    if (!pool_->IsPool(x, y, walls_->Level())) return false;
    if (diagonal) return true;
    const auto [nx, ny] = Across(x, y, bit);
    return pool_->IsPool(nx, ny, walls_->Level());
}

bool WallTool::WaterBlocks(int x, int y, int bit, bool diagonal) const {
    if (!water_->IsWater(x, y, walls_->Level())) return false;
    if (diagonal) return true;
    const auto [nx, ny] = Across(x, y, bit);
    return water_->IsWater(nx, ny, walls_->Level());
}

bool WallTool::Fail(int code) {
    refused_++;
    if (error_ == 0 && code != 0) error_ = code;
    return false;
}

void WallTool::Validate(int x, int y) {
    if (x < 1 || y < 1 || x > LotWalls::Size - 2 || y > LotWalls::Size - 2)
        throw Base::ArgumentException("A wall must start and end inside the lot border");
    if (std::ranges::any_of(world_->ObjectsAtTile(x, y, walls_->Level()), IsPerson))
        throw Base::ArgumentException("A Sim is standing on the wall's end tile");
}

std::vector<XObject*> WallTool::EdgeObjects(int x, int y, int bit, const FlagTable& table) {
    const auto [nx, ny] = Across(x, y, bit);
    struct Side {
        int X, Y;
        std::uint32_t Mask;
    };
    const Side sides[] = {{x, y, static_cast<std::uint32_t>(bit)}, {nx, ny, bit == 1 ? 4u : 8u}};
    std::vector<XObject*> found;
    for (const auto& side : sides)
        for (auto* item : world_->ObjectsAtTile(side.X, side.Y, walls_->Level())) {
            if (IsPerson(item)) continue;
            const auto flags = Flags(item, ObjectData::WallPlacementFlags);
            const int turns = Turns(item);
            for (const auto& [local, flag] : table)
                if ((flags & flag) != 0 && SimulationWorld::RotatePlacementWallBit(local, turns) == side.Mask) {
                    found.push_back(item);
                    break;
                }
        }
    return found;
}

}  // namespace SimsEngine::World
