// The part of FoundationTool.cs that changes the live world. Kept apart so that the rest links without it.
#include <algorithm>
#include <deque>

#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/World/FoundationTool.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsEngine/World/TerrainTool.hpp"
#include "SimsEngine/World/ToolSupport.hpp"

namespace SimsEngine::World {

using Formats::ObjdField;
using Simulation::ObjectData;
using Simulation::XObject;
using ToolSupport::Checked;
using ToolSupport::Definition;
using ToolSupport::Flags;
using ToolSupport::IsPerson;

FoundationToolResult FoundationTool::Rectangle(int fromX, int fromY, int toX, int toY, bool erase, int height,
                                               std::uint16_t pattern) {
    const std::string command = erase ? "FOUNDATION_ERASE" : "FOUNDATION_RECT";
    const auto rect = Bounds(fromX, fromY, toX, toY);
    if (!rect) return Refused(command, "outside-lot");
    std::vector<Tile> area;
    for (int x = rect->Left; x <= rect->Right; x++)
        for (int y = rect->Top; y <= rect->Bottom; y++) area.emplace_back(x, y);
    return Raise(command, area, terrain_->ReferenceHeight(fromX, fromY), erase, false, height, pattern);
}

FoundationToolResult FoundationTool::House(int x, int y, bool erase, int height, std::uint16_t pattern) {
    const std::string command = erase ? "FOUNDATION_HOUSE_ERASE" : "FOUNDATION_HOUSE";
    if (!InLot(x, y)) return Refused(command, "outside-lot");
    const auto* found = world_->LotRoomMaps.Find(1);
    if (!found || !Indoor(**found, x, y)) return Refused(command, "not-a-house");
    const RoomMap& rooms = **found;
    std::vector<Tile> house;
    std::set<Tile> seen{{x, y}};
    std::deque<Tile> queue{{x, y}};
    while (!queue.empty()) {
        const Tile tile = queue.front();
        queue.pop_front();
        house.push_back(tile);
        for (const auto& [dx, dy] : LotFoundation::Directions) {
            const Tile next{tile.first + dx, tile.second + dy};
            if (Indoor(rooms, next.first, next.second) && seen.insert(next).second) queue.push_back(next);
        }
    }
    std::map<Tile, int> halves;
    for (const auto& [hx, hy] : house) {
        const int diagonal = walls_->At(hx, hy)[0] & 0x30;
        if (diagonal == 0) continue;
        const int first = diagonal == 0x20 ? 1 : 3;
        const int second = diagonal == 0x20 ? 2 : 4;
        const bool firstIndoor = IndoorAt(rooms, hx, hy, HalfCentre(first));
        const bool secondIndoor = IndoorAt(rooms, hx, hy, HalfCentre(second));
        if (firstIndoor != secondIndoor) halves[{hx, hy}] = firstIndoor ? first : second;
    }
    return Raise(command, house, terrain_->ReferenceHeight(x, y), erase, !erase, height, pattern, halves);
}

FoundationToolResult FoundationTool::Raise(const std::string& command, const std::vector<Tile>& area,
                                           std::uint8_t reference, bool erase, bool doorSteps, int height,
                                           std::uint16_t pattern, const std::map<Tile, int>& halves) {
    const auto halfAt = [&](const Tile& tile) {
        const auto found = halves.find(tile);
        return found == halves.end() ? 0 : found->second;
    };
    std::vector<Tile> changed;
    for (const auto& [x, y] : area) {
        if (erase ? !foundation_->IsFoundation(x, y)
                  : foundation_->Matches(x, y, height, pattern) && foundation_->RaisedHalf(x, y) == halfAt({x, y}))
            continue;
        if (!tiles_->InsideLot(x, y)) return Refused(command, "unbuildable");
        if (!erase) {
            if (!tiles_->Buildable(x, y, 1)) return Refused(command, "unbuildable");
            if (!leveller_ && !terrain_->IsFlatAt(x, y, reference)) return Refused(command, "uneven");
            if (foundation_->IsSteps(x, y)) return Refused(command, "occupied");
            if (pools_->Occupies(x, y, 1)) return Refused(command, "pool");
            if (water_->IsWater(x, y, 1)) return Refused(command, "water");
        }
        changed.emplace_back(x, y);
    }
    if (changed.empty()) return Refused(command, erase ? "not-foundation" : "already-foundation");

    const auto apply = [&](LotFoundation& target, int x, int y) {
        if (erase)
            target.SetFoundation(x, y, false);
        else if (halves.contains({x, y}))
            target.SetHalfFoundation(x, y, halfAt({x, y}), height, pattern);
        else
            target.SetFoundation(x, y, true, height, pattern);
    };
    auto after = foundation_->Clone();
    const int rebuilt = static_cast<int>(std::ranges::count_if(
        changed, [&](const Tile& tile) { return foundation_->IsFoundation(tile.first, tile.second); }));
    for (const auto& [x, y] : changed) apply(after, x, y);
    if (StraddlesEdge(changed, after)) return Refused(command, "straddles-edge");

    const auto ground = terrain_->Snapshot();
    if (!erase && leveller_) {
        leveller_->LevelUnder(changed, reference);
        if (leveller_->Refused()) return Refused(command, "uneven");
        if (leveller_->InsufficientFunds()) return Refused(command, "insufficient-funds", true);
    }
    const int levelling = erase || !leveller_ ? 0 : leveller_->Pending();

    struct Step {
        int X, Y, Direction;
    };
    std::vector<Step> steps;
    if (doorSteps) {
        for (const auto& [x, y, direction] : DoorEdges().Ordered) {
            const auto [dx, dy] = LotFoundation::Directions.at(static_cast<std::size_t>(direction));
            const int insideX = x + dx, insideY = y + dy;
            if (!after.RaisedAtEdge(insideX, insideY, (direction + 2) & 3) || after.Occupies(x, y)) continue;
            if (std::ranges::any_of(steps, [&](const Step& step) { return step.X == x && step.Y == y; })) continue;
            if (!InLot(x, y) || !tiles_->InsideLot(x, y) || !tiles_->Buildable(x, y, 1) ||
                !terrain_->IsFlatAt(x, y, reference))
                continue;
            if (Occupied(x, y) || pools_->Occupies(x, y, 1) || water_->IsWater(x, y, 1) ||
                (walls_->At(x, y)[0] & 0x30) != 0)
                continue;
            steps.push_back({x, y, direction});
        }
    }

    const auto orphans = erase ? OrphanedSteps(after) : std::vector<Tile>{};
    const auto count = [](const auto& list) { return static_cast<std::int64_t>(list.size()); };
    const int charge =
        erase ? -Checked(TileRefund * count(changed) + StepsRefund * count(orphans))
              : Checked(TilePrice * (count(changed) - rebuilt) + (TilePrice - TileRefund) * std::int64_t{rebuilt} +
                        StepsPrice * count(steps));
    if (charge > 0 && charge + levelling > budget_->ReadFamilyBudget()) {
        terrain_->Restore(ground);
        return Refused(command, "insufficient-funds", true);
    }

    for (const auto& [x, y] : changed) apply(*foundation_, x, y);
    for (const auto& [x, y, direction] : steps) foundation_->SetSteps(x, y, direction);
    for (const auto& [x, y] : orphans) foundation_->SetSteps(x, y, -1);
    if (charge != 0) budget_->AlterFamilyBudget(ExpenseCategory, charge);
    if (levelling != 0) leveller_->Commit();
    const int total = static_cast<int>(changed.size() + steps.size() + orphans.size());
    const int left = budget_->ReadFamilyBudget();
    const bool lowers = erase && std::ranges::any_of(changed, [&](const Tile& tile) {
        return walls_->At(tile.first, tile.second)[0] != 0 || Occupied(tile.first, tile.second);
    });
    return {true, command, total, charge + levelling, std::nullopt, false, left, lowers};
}

FoundationTool::Tile FoundationTool::HalfCentre(int half) {
    switch (half) {
        case 1: return {12, 4};
        case 2: return {4, 12};
        case 3: return {4, 4};
        default: return {12, 12};
    }
}

bool FoundationTool::IndoorAt(const RoomMap& rooms, int x, int y, const Tile& sub) {
    const auto room = rooms.RoomAtPosition(x * 16 + sub.first, y * 16 + sub.second);
    return room != RoomMap::NoRoom && !rooms.IsOutside(room);
}

bool FoundationTool::StraddlesEdge(const std::vector<Tile>& changed, const LotFoundation& after) const {
    const std::set<Tile> touched(changed.begin(), changed.end());
    std::set<std::int16_t> groups;
    for (const auto* item : world_->WalkOrder) {
        if (IsPerson(item) || item->MultiTileMasterId == 0 || (Flags(item, ObjectData::FlagField2) & 0xc000) != 0)
            continue;
        if (touched.contains({item->Position.X >> 4, item->Position.Y >> 4})) groups.insert(item->MultiTileMasterId);
    }
    for (const auto group : groups) {
        std::optional<bool> raised;
        for (const auto* member : world_->WalkOrder) {
            if (member->MultiTileMasterId != group && member->Id != group) continue;
            if ((Flags(member, ObjectData::FlagField2) & 0xc000) != 0) continue;
            const bool memberRaised = after.IsFoundation(member->Position.X >> 4, member->Position.Y >> 4);
            if (raised && *raised != memberRaised) return true;
            raised = memberRaised;
        }
    }
    return false;
}

FoundationTool::DoorEdgeSet FoundationTool::DoorEdges() const {
    DoorEdgeSet edges;
    for (const auto* item : world_->WalkOrder) {
        if (IsPerson(item) || item->Position.Height != 1) continue;
        if ((Flags(item, ObjectData::FlagField2) & 0x8000) == 0 || Definition(item, ObjdField::WallStyle) == 0)
            continue;
        const int x = item->Position.X >> 4;
        const int y = item->Position.Y >> 4;
        const int facing = ((*item)[ObjectData::Direction] & 7) >> 1;
        const int placement = (*item)[ObjectData::WallPlacementFlags];
        for (int bit = 0; bit < 4; bit++) {
            if ((placement & (1 << bit)) == 0) continue;
            const int direction = (facing + bit + 1) & 3;
            const auto [dx, dy] = LotFoundation::Directions[static_cast<std::size_t>(direction)];
            edges.Add({x, y, direction});
            edges.Add({x + dx, y + dy, (direction + 2) & 3});
        }
    }
    return edges;
}

FoundationToolResult FoundationTool::Steps(int fromX, int fromY, int toX, int toY, bool erase) {
    const std::string command = erase ? "FOUNDATION_STEPS_ERASE" : "FOUNDATION_STEPS";
    const auto rect = Bounds(fromX, fromY, toX, toY);
    if (!rect) return Refused(command, "outside-lot");
    struct Step {
        int X, Y, Direction;
    };
    std::vector<Step> changed;
    bool needsDoor = false;
    for (int x = rect->Left; x <= rect->Right; x++)
        for (int y = rect->Top; y <= rect->Bottom; y++) {
            if (erase) {
                if (foundation_->IsSteps(x, y)) changed.push_back({x, y, -1});
                continue;
            }
            if (foundation_->IsFoundation(x, y)) continue;
            const int current = foundation_->StepsDirection(x, y);
            bool walledOff = false;
            const int next = NextStepsDirection(x, y, current, walledOff);
            if (next < 0) {
                if (rect->Left == rect->Right && rect->Top == rect->Bottom)
                    return Refused(command, walledOff ? "needs-door" : "no-foundation-edge");
                needsDoor |= walledOff;
                continue;
            }
            if (next == current) continue;
            if (!tiles_->InsideLot(x, y) || !tiles_->Buildable(x, y, 1) ||
                !terrain_->IsFlatAt(x, y, terrain_->ReferenceHeight(x, y)))
                return Refused(command, "unbuildable");
            if (current < 0 && Occupied(x, y)) return Refused(command, "occupied");
            if (pools_->Occupies(x, y, 1)) return Refused(command, "pool");
            if (water_->IsWater(x, y, 1)) return Refused(command, "water");
            if ((walls_->At(x, y)[0] & 0x30) != 0) return Refused(command, "blocked-by-wall");
            changed.push_back({x, y, next});
        }
    if (changed.empty())
        return Refused(command, erase ? "not-steps" : needsDoor ? "needs-door" : "no-foundation-edge");

    const int charge =
        erase ? -Checked(std::int64_t{StepsRefund} * static_cast<std::int64_t>(changed.size()))
              : Checked(StepsPrice * std::ranges::count_if(changed, [&](const Step& step) {
                    return !foundation_->IsSteps(step.X, step.Y);
                }));
    if (charge > budget_->ReadFamilyBudget()) return Refused(command, "insufficient-funds", true);

    for (const auto& [x, y, direction] : changed) foundation_->SetSteps(x, y, direction);
    if (charge != 0) budget_->AlterFamilyBudget(ExpenseCategory, charge);
    const int left = budget_->ReadFamilyBudget();
    return {true, command, static_cast<int>(changed.size()), charge, std::nullopt, false, left, false};
}

int FoundationTool::NextStepsDirection(int x, int y, int current, bool& walledOff) {
    walledOff = false;
    std::optional<DoorEdgeSet> doors;
    for (int turn = 1; turn <= 4; turn++) {
        const int direction = ((current < 0 ? -1 : current) + turn + 4) % 4;
        const auto [dx, dy] = LotFoundation::Directions[static_cast<std::size_t>(direction)];
        if (!foundation_->RaisedAtEdge(x + dx, y + dy, (direction + 2) & 3)) continue;
        if (EdgeHasWall(x, y, direction)) {
            if (!doors) doors = DoorEdges();
            if (!doors->Contains({x, y, direction})) {
                walledOff = true;
                continue;
            }
        }
        if (terrain_->ReferenceHeight(x, y) != terrain_->ReferenceHeight(x + dx, y + dy)) continue;
        return direction;
    }
    return current;
}

std::vector<FoundationTool::Tile> FoundationTool::OrphanedSteps(const LotFoundation& layout) {
    std::vector<Tile> orphans;
    for (int x = 0; x < LotWalls::Size; x++)
        for (int y = 0; y < LotWalls::Size; y++) {
            const int direction = layout.StepsDirection(x, y);
            if (direction < 0) continue;
            const auto [dx, dy] = LotFoundation::Directions[static_cast<std::size_t>(direction)];
            if (!layout.RaisedAtEdge(x + dx, y + dy, (direction + 2) & 3)) orphans.emplace_back(x, y);
        }
    return orphans;
}

FoundationToolResult FoundationTool::PaintSide(int x, int y, int side, std::uint16_t pattern, bool wholeFoundation,
                                               int sidePrice) {
    const std::string command = "FOUNDATION_PAINT";
    if (!InLot(x, y) || side < 0 || side >= LotFoundation::StepsSide + 4) return Refused(command, "not-foundation");
    const bool steps = foundation_->IsSteps(x, y);
    if (!steps && (!foundation_->IsFoundation(x, y) || side >= LotFoundation::StepsSide))
        return Refused(command, "not-foundation");
    std::vector<Tile> targets{{x, y}};
    if (wholeFoundation) {
        std::set<Tile> seen{{x, y}};
        for (std::size_t index = 0; index < targets.size(); index++)
            for (const auto& [dx, dy] : LotFoundation::Directions) {
                const Tile next{targets[index].first + dx, targets[index].second + dy};
                const bool joins =
                    steps ? foundation_->StepsDirection(next.first, next.second) == foundation_->StepsDirection(x, y)
                          : foundation_->IsFoundation(next.first, next.second);
                if (joins && seen.insert(next).second) targets.push_back(next);
            }
    }
    struct SideTarget {
        int X, Y, Side;
    };
    std::vector<SideTarget> sides;
    for (const auto& [tx, ty] : targets)
        for (int s = 0; s < 4; s++) {
            if (steps ? s != 0 : wholeFoundation ? !Exposed(tx, ty, s) : s != side) continue;
            if (foundation_->SidePattern(tx, ty, s) != pattern) sides.push_back({tx, ty, s});
        }
    if (sides.empty()) return Refused(command, "already-painted");
    const int charge =
        Checked(std::int64_t{std::max(0, sidePrice)} * static_cast<std::int64_t>(sides.size()));
    if (charge > budget_->ReadFamilyBudget()) return Refused(command, "insufficient-funds", true);
    for (const auto& [tx, ty, s] : sides) foundation_->SetSidePattern(tx, ty, s, pattern);
    if (charge != 0) budget_->AlterFamilyBudget(ExpenseCategory, charge);
    const int left = budget_->ReadFamilyBudget();
    return {true, command, static_cast<int>(sides.size()), charge, std::nullopt, false, left, false};
}

bool FoundationTool::Exposed(int x, int y, int side) const {
    const int half = foundation_->RaisedHalf(x, y);
    if (half != 0 && side == LotFoundation::DiagonalSide(half)) return true;
    if (!LotFoundation::HalfTouches(half, side)) return false;
    const auto [dx, dy] = LotFoundation::Directions[static_cast<std::size_t>(side)];
    return !foundation_->RaisedAtEdge(x + dx, y + dy, (side + 2) & 3) ||
           foundation_->TileHeight(x + dx, y + dy) < foundation_->TileHeight(x, y);
}

bool FoundationTool::Occupied(int x, int y) {
    return std::ranges::any_of(world_->ObjectsAtTile(x, y, 1), [](const XObject* item) {
        return (*item)[ObjectData::Hidden] == 0 && Definition(item, ObjdField::Type) != CursorObjectType &&
               (Flags(item, ObjectData::FlagField2) & 0xc000) == 0;
    });
}

bool FoundationTool::EdgeHasWall(int x, int y, int direction) {
    const auto [dx, dy] = LotFoundation::Directions[static_cast<std::size_t>(direction)];
    const int nx = x + dx;
    const int ny = y + dy;
    switch (direction) {
        case 0: return (walls_->At(x, y)[0] & 1) != 0;
        case 1: return (walls_->At(x, y)[0] & 2) != 0;
        case 2: return (walls_->At(x, y)[0] & 4) != 0 || (InLot(nx, ny) && (walls_->At(nx, ny)[0] & 1) != 0);
        default: return (walls_->At(x, y)[0] & 8) != 0 || (InLot(nx, ny) && (walls_->At(nx, ny)[0] & 2) != 0);
    }
}

bool FoundationTool::InLot(int x, int y) { return x >= 0 && x < LotWalls::Size && y >= 0 && y < LotWalls::Size; }

std::optional<FoundationTool::Rect> FoundationTool::Bounds(int fromX, int fromY, int toX, int toY) {
    const int left = std::min(fromX, toX);
    const int right = std::max(fromX, toX);
    const int top = std::min(fromY, toY);
    const int bottom = std::max(fromY, toY);
    if (left < 1 || top < 1 || right >= LotWalls::Size - 1 || bottom >= LotWalls::Size - 1) return std::nullopt;
    return Rect{left, top, right, bottom};
}

FoundationToolResult FoundationTool::Refused(const std::string& command, const std::string& reason,
                                             bool insufficientFunds) {
    return {false, command, 0, 0, reason, insufficientFunds, budget_->ReadFamilyBudget(), false};
}

}  // namespace SimsEngine::World
