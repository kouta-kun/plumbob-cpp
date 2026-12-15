#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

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

struct PoolToolResult {
    bool Applied = false;
    std::string Command;
    int Changed = 0;
    int Charge = 0;
    std::optional<std::string> Refused;
    bool InsufficientFunds = false;
    int Budget = 0;
};

class PoolTool {
public:
    static constexpr int ExpenseCategory = 7;

    PoolTool(Simulation::SimulationWorld& world, LotFloors& floors, LotPool& pools, const LotTiles& tiles,
             const LotTerrain& terrain, LotWalls& walls, const FloorCatalog& catalog, Simulation::IFamilyBudget& budget,
             std::function<bool(int)> isPoolAccessory = nullptr, const LotWater* water = nullptr)
        : world_(&world), floors_(&floors), pools_(&pools), tiles_(&tiles), terrain_(&terrain), walls_(&walls),
          catalog_(&catalog), budget_(&budget), isPoolAccessory_(std::move(isPoolAccessory)), water_(water) {}

    PoolToolResult Rectangle(int fromX, int fromY, int toX, int toY, bool erase);

private:
    static constexpr std::uint16_t PoolPattern = 65535;
    static constexpr int CursorObjectType = 9;
    static constexpr int WindowBuildModeType = 2;
    static constexpr int PoolAccessoryBuildModeType = 7;

    std::optional<std::string> DepoolRefusal(int x, int y);
    bool WallBlocks(int x, int y, int left, int top, int right, int bottom);
    bool SameCorners(int x, int y, const std::array<std::uint8_t, 4>& reference) const;
    PoolToolResult Refused(const std::string& reason, bool insufficientFunds = false);

    Simulation::SimulationWorld* world_;
    LotFloors* floors_;
    LotPool* pools_;
    const LotTiles* tiles_;
    const LotTerrain* terrain_;
    LotWalls* walls_;
    const FloorCatalog* catalog_;
    Simulation::IFamilyBudget* budget_;
    std::function<bool(int)> isPoolAccessory_;
    const LotWater* water_;
};

}  // namespace SimsEngine::World
