#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {
class IFamilyBudget;
}

namespace SimsEngine::World {

class LotFloors;
class LotPool;
class LotTerrain;
class LotTiles;
class LotWalls;
class LotWater;

class TerrainTool {
public:
    using Vertex = std::pair<int, int>;

    static constexpr int ExpenseCategory = 7;
    static constexpr int MaximumHeight = 0x40;

    TerrainTool(Simulation::SimulationWorld& world, LotTerrain& terrain, Simulation::IFamilyBudget& budget,
                int unitPrice, const LotTiles* tiles = nullptr, const LotPool* pool = nullptr,
                const std::vector<LotFloors>* floors = nullptr, std::vector<LotWalls>* walls = nullptr,
                const LotWater* water = nullptr)
        : world_(&world), terrain_(&terrain), budget_(&budget), unitPrice_(unitPrice), tiles_(tiles), pool_(pool),
          floors_(floors), walls_(walls), water_(water) {}

    int Pending() const { return pending_; }
    bool InsufficientFunds() const { return insufficientFunds_; }
    bool Refused() const { return refused_; }

    int Raise(int x, int y, int target);
    int SmoothRaise(int x, int y, int delta, std::function<int()> nextRandom = nullptr);
    int LevelUnder(const std::vector<Vertex>& area, int height);
    int Level(int left, int top, int right, int bottom, int height);
    int Commit();

private:
    struct Bounds {
        int Left, Top, Right, Bottom;
    };

    static constexpr int Slope = 5;
    static constexpr std::array<Vertex, 4> Neighbours{{{-1, 0}, {0, -1}, {1, 0}, {0, 1}}};

    int Apply(const std::vector<Vertex>& vertices, const std::function<int(int, int)>& target,
              const std::vector<Vertex>& frontier, const std::optional<Bounds>& levelBounds = std::nullopt);
    static Vertex MemberTile(Simulation::SimulationWorld& world, Simulation::XObject* member);
    int Refuse(const Base::Bytes& saved);
    bool Editable(int x, int y, bool checkObjects = true, const std::optional<Bounds>& levelBounds = std::nullopt);

    Simulation::SimulationWorld* world_;
    LotTerrain* terrain_;
    Simulation::IFamilyBudget* budget_;
    int unitPrice_;
    const LotTiles* tiles_;
    const LotPool* pool_;
    const std::vector<LotFloors>* floors_;
    std::vector<LotWalls>* walls_;
    const LotWater* water_;
    int pending_ = 0;
    bool insufficientFunds_ = false;
    bool refused_ = false;
};

}  // namespace SimsEngine::World
