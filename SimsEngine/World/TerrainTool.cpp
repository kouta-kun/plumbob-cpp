#include "SimsEngine/World/TerrainTool.hpp"

#include <algorithm>
#include <cstdlib>
#include <random>
#include <set>

#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsEngine/World/ToolSupport.hpp"

namespace SimsEngine::World {

using Formats::ObjdField;
using Simulation::ObjectData;
using Simulation::XObject;
using ToolSupport::Definition;
using ToolSupport::Flags;

namespace {

// Whether an object moves with the ground it is levelled on.
bool Carried(const XObject* item) {
    return (*item)[ObjectData::Hidden] == 0 && Definition(item, ObjdField::MasterId) != 0 &&
           (Flags(item, ObjectData::PlacementFlags) & 0x100) == 0;
}

int DefaultRandom() {
    static std::mt19937 engine{std::random_device{}()};
    return static_cast<int>(engine() % 0x8000);
}

}  // namespace

int TerrainTool::Raise(int x, int y, int target) {
    const std::vector<Vertex> vertex{{x, y}};
    return Apply(vertex, [target](int, int) { return target; }, vertex);
}

int TerrainTool::SmoothRaise(int x, int y, int delta, std::function<int()> nextRandom) {
    const std::function<int()> rng = nextRandom ? std::move(nextRandom) : DefaultRandom;
    refused_ = false;
    insufficientFunds_ = false;
    const auto outerSaved = terrain_->Snapshot();
    const int outerPending = pending_;

    const auto centeredJitter = [&] {
        const int u1 = static_cast<int>(static_cast<std::uint32_t>(rng()) % 4);
        const int u2 = static_cast<int>(static_cast<std::uint32_t>(rng()) % 4);
        const int m = std::min(u1, u2);
        return (rng() & 1) != 0 ? -m : m;
    };

    const auto inside = [](int vx, int vy) {
        return vx >= 2 && vx <= LotWalls::Size - 2 && vy >= 2 && vy <= LotWalls::Size - 2;
    };

    const auto trySmoothVertex = [&](int vx, int vy) {
        if (!inside(vx, vy) || !Editable(vx, vy)) {
            refused_ = true;
            return false;
        }
        int sum = 0;
        int count = 0;
        for (const auto& [dx, dy] : Neighbours) {
            if (!inside(vx + dx, vy + dy)) continue;
            sum += terrain_->Height(vx + dx, vy + dy);
            count++;
        }
        const int current = terrain_->Height(vx, vy);
        const int target = std::clamp((sum / count + current) / 2 + delta, 0, MaximumHeight);
        if (target == current) return true;
        Raise(vx, vy, target);
        return !refused_ && !insufficientFunds_;
    };

    const auto abandon = [&] {
        terrain_->Restore(outerSaved);
        pending_ = outerPending;
        return 0;
    };

    for (int iteration = 0; iteration < 7; iteration++) {
        const int rx = x + centeredJitter();
        const int ry = y + centeredJitter();
        if (!inside(rx, ry)) continue;
        for (const auto& [dx, dy] : Neighbours) {
            if (!inside(rx + dx, ry + dy)) continue;
            if (!trySmoothVertex(rx + dx, ry + dy)) return abandon();
        }
        if (!trySmoothVertex(rx, ry) || !trySmoothVertex(rx, ry)) return abandon();
    }

    int changedCount = 0;
    for (int vx = 0; vx < LotWalls::Size; vx++)
        for (int vy = 0; vy < LotWalls::Size; vy++)
            if (terrain_->Height(vx, vy) != outerSaved[static_cast<std::size_t>((vx * LotWalls::Size + vy) * 4 + 1)])
                changedCount++;
    return changedCount;
}

int TerrainTool::LevelUnder(const std::vector<Vertex>& area, int height) {
    std::vector<Vertex> vertices;
    std::set<Vertex> seen;
    for (const auto& [x, y] : area)
        for (const Vertex& vertex : {Vertex{x, y}, Vertex{x + 1, y}, Vertex{x, y + 1}, Vertex{x + 1, y + 1}})
            if (seen.insert(vertex).second && terrain_->Height(vertex.first, vertex.second) != height)
                vertices.push_back(vertex);
    refused_ = false;
    insufficientFunds_ = false;
    return vertices.empty() ? 0 : Apply(vertices, [height](int, int) { return height; }, vertices);
}

int TerrainTool::Level(int left, int top, int right, int bottom, int height) {
    std::vector<Vertex> vertices;
    for (int x = left; x <= right; x++)
        for (int y = top; y <= bottom; y++) vertices.emplace_back(x, y);
    std::vector<Vertex> ring;
    for (const auto& [x, y] : vertices)
        if (x == left || x == right || y == top || y == bottom) ring.emplace_back(x, y);
    return Apply(vertices, [height](int, int) { return height; }, ring, Bounds{left, top, right, bottom});
}

int TerrainTool::Apply(const std::vector<Vertex>& vertices, const std::function<int(int, int)>& target,
                       const std::vector<Vertex>& frontier, const std::optional<Bounds>& levelBounds) {
    refused_ = false;
    insufficientFunds_ = false;
    const auto saved = terrain_->Snapshot();
    int cost = 0;
    std::set<Vertex> changed;
    std::set<Vertex> processed;
    for (const auto& [x, y] : vertices) {
        const bool checkObjects = !levelBounds || x == levelBounds->Left || x == levelBounds->Right ||
                                  y == levelBounds->Top || y == levelBounds->Bottom;
        if (!Editable(x, y, checkObjects, levelBounds)) return Refuse(saved);
        const int height = std::clamp(target(x, y), 0, MaximumHeight);
        const int current = terrain_->Height(x, y);
        if (height == current) continue;
        cost += std::abs(current - height) * unitPrice_;
        terrain_->SetHeight(x, y, static_cast<std::uint8_t>(height));
        changed.insert({x, y});
    }
    if (levelBounds) {
        const auto& rect = *levelBounds;
        for (int tx = rect.Left; tx < rect.Right; tx++)
            for (int ty = rect.Top; ty < rect.Bottom; ty++)
                for (auto* item : world_->ObjectsAtTile(tx, ty, 1)) {
                    if (!Carried(item)) continue;
                    for (auto* member : world_->MultiTileMembers(item)) {
                        const auto [mx, my] = MemberTile(*world_, member);
                        if (mx < rect.Left || mx >= rect.Right || my < rect.Top || my >= rect.Bottom)
                            return Refuse(saved);
                    }
                    cost += 5;
                }
    }
    for (const auto& vertex : vertices)
        if (std::ranges::find(frontier, vertex) == frontier.end()) processed.insert(vertex);
    std::vector<Vertex> pending = frontier;
    for (std::size_t index = 0; index < pending.size(); index++) {
        const Vertex vertex = pending[index];
        processed.insert(vertex);
        const int height = terrain_->Height(vertex.first, vertex.second);
        for (const auto& [dx, dy] : Neighbours) {
            const Vertex neighbour{vertex.first + dx, vertex.second + dy};
            if (neighbour.first < 2 || neighbour.second < 2 || neighbour.first > LotWalls::Size - 2 ||
                neighbour.second > LotWalls::Size - 2)
                continue;
            const int difference = terrain_->Height(neighbour.first, neighbour.second) - height;
            if (std::abs(difference) <= Slope || std::ranges::find(pending, neighbour) != pending.end()) continue;
            if (processed.contains(neighbour) || !Editable(neighbour.first, neighbour.second)) return Refuse(saved);
            const int clamped = std::clamp(difference > 0 ? height + Slope : height - Slope, 0, MaximumHeight);
            terrain_->SetHeight(neighbour.first, neighbour.second, static_cast<std::uint8_t>(clamped));
            cost += (std::abs(difference) - Slope) * unitPrice_;
            changed.insert(neighbour);
            pending.push_back(neighbour);
        }
    }
    if (cost > 0 && pending_ + cost > budget_->ReadFamilyBudget()) {
        insufficientFunds_ = true;
        terrain_->Restore(saved);
        return 0;
    }
    pending_ += cost;
    return static_cast<int>(changed.size());
}

TerrainTool::Vertex TerrainTool::MemberTile(Simulation::SimulationWorld& world, XObject* member) {
    const int shiftedX = member->Position.X >> 4;
    const int shiftedY = member->Position.Y >> 4;
    if (member->Position.X >= LotWalls::Size || member->Position.Y >= LotWalls::Size)
        return {shiftedX, shiftedY};
    const auto there = world.ObjectsAtTile(shiftedX, shiftedY, std::max(1, member->Position.Height));
    if (std::ranges::find(there, member) != there.end()) return {shiftedX, shiftedY};
    return {member->Position.X, member->Position.Y};
}

int TerrainTool::Refuse(const Base::Bytes& saved) {
    refused_ = true;
    terrain_->Restore(saved);
    return 0;
}

bool TerrainTool::Editable(int x, int y, bool checkObjects, const std::optional<Bounds>& levelBounds) {
    if (x < 2 || y < 2 || x > LotWalls::Size - 2 || y > LotWalls::Size - 2) return false;
    for (const auto& [tileX, tileY] : {Vertex{x, y}, Vertex{x - 1, y}, Vertex{x - 1, y - 1}, Vertex{x, y - 1}}) {
        if (tiles_ && !tiles_->InsideLot(tileX, tileY)) return false;
        if (world_->LotFoundation && world_->LotFoundation->Occupies(tileX, tileY)) return false;
        if (floors_ && std::ranges::any_of(*floors_, [&](const LotFloors& level) {
                return level.At(tileX, tileY) != 0;
            }))
            return false;
        if (walls_ &&
            std::ranges::any_of(*walls_, [&](LotWalls& level) { return level.At(tileX, tileY)[0] != 0; }))
            return false;
        if (pool_ && pool_->Occupies(tileX, tileY, 1)) return false;
        if (water_ && water_->IsWater(tileX, tileY, 1)) return false;
        if (checkObjects) {
            const bool isInterior = levelBounds && tileX >= levelBounds->Left && tileX < levelBounds->Right &&
                                    tileY >= levelBounds->Top && tileY < levelBounds->Bottom;
            for (int level = 1; level <= world_->MaxIndexedLevel; level++)
                if (std::ranges::any_of(world_->ObjectsAtTile(tileX, tileY, level), [&](const XObject* item) {
                        return !(isInterior && level == 1 && Carried(item)) &&
                               (Flags(item, ObjectData::PlacementFlags) & 1) == 0;
                    }))
                    return false;
        }
    }
    return true;
}

int TerrainTool::Commit() {
    const int amount = pending_;
    budget_->AlterFamilyBudget(ExpenseCategory, amount);
    pending_ = 0;
    return amount;
}

}  // namespace SimsEngine::World
