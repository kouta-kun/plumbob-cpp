#pragma once

#include <cstdint>
#include <span>

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {
class IFamilyBudget;
}

namespace SimsEngine::World {

class FloorCatalog;
class LotFloors;
class LotPool;
class LotTerrain;
class LotTiles;
class LotWalls;
class LotWater;
class RoomMap;

class FloorTool {
public:
    static constexpr int ExpenseCategory = 7;

    FloorTool(Simulation::SimulationWorld& world, LotFloors& floors, const FloorCatalog& catalog,
              Simulation::IFamilyBudget& budget, const LotTerrain* terrain = nullptr, LotPool* pool = nullptr,
              const LotTiles* tiles = nullptr, LotWalls* walls = nullptr, const LotWater* water = nullptr)
        : world_(&world), floors_(&floors), catalog_(&catalog), budget_(&budget), terrain_(terrain), pool_(pool),
          tiles_(tiles), walls_(walls), water_(water) {}

    int Pending() const { return pending_; }
    bool InsufficientFunds() const { return insufficientFunds_; }

    int Rectangle(int fromX, int fromY, int toX, int toY, int pattern, int half = 0);
    int Fill(const RoomMap& rooms, int x, int y, int pattern, int half = 0);
    bool Tile(int x, int y, int pattern, bool& changed, int half = 0, bool bothDiagonalSides = false);
    int Commit();

private:
    static constexpr double RefundFactor = 0.800000011920929;

    bool DiagonalTile(int x, int y, int pattern, int half, bool bothSides, std::span<std::uint8_t> wall,
                      bool& changed);
    bool FlatTile(int x, int y) const;
    bool Affordable(int cost) const;
    bool Refuse() {
        insufficientFunds_ = true;
        return false;
    }

    Simulation::SimulationWorld* world_;
    LotFloors* floors_;
    const FloorCatalog* catalog_;
    Simulation::IFamilyBudget* budget_;
    const LotTerrain* terrain_;
    LotPool* pool_;
    const LotTiles* tiles_;
    LotWalls* walls_;
    const LotWater* water_;
    int pending_ = 0;
    bool insufficientFunds_ = false;
};

}  // namespace SimsEngine::World
