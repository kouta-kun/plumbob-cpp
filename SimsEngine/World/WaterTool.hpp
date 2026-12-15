#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include "SimsEngine/World/PoolTool.hpp"

namespace SimsEngine::World {

class WaterTool {
public:
    static constexpr int ExpenseCategory = 7;

    WaterTool(Simulation::SimulationWorld& world, LotWater& water, LotFloors& floors, const LotPool& pools,
              const LotTiles& tiles, const LotTerrain& terrain, LotWalls& walls, const FloorCatalog& catalog,
              Simulation::IFamilyBudget& budget, std::function<bool(int)> isWaterObject = nullptr)
        : world_(&world), water_(&water), floors_(&floors), pools_(&pools), tiles_(&tiles), terrain_(&terrain),
          walls_(&walls), catalog_(&catalog), budget_(&budget), isWaterObject_(std::move(isWaterObject)) {}

    PoolToolResult Rectangle(int fromX, int fromY, int toX, int toY, bool erase);

private:
    bool WallBlocks(int x, int y, int left, int top, int right, int bottom);
    bool SameCorners(int x, int y, const std::array<std::uint8_t, 4>& reference) const;
    PoolToolResult Refused(const std::string& reason, bool erase, bool insufficientFunds = false);

    Simulation::SimulationWorld* world_;
    LotWater* water_;
    LotFloors* floors_;
    const LotPool* pools_;
    const LotTiles* tiles_;
    const LotTerrain* terrain_;
    LotWalls* walls_;
    const FloorCatalog* catalog_;
    Simulation::IFamilyBudget* budget_;
    std::function<bool(int)> isWaterObject_;
};

}  // namespace SimsEngine::World
