#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/World/LotFoundation.hpp"

namespace SimsEngine::Simulation {
class IFamilyBudget;
}

namespace SimsEngine::World {

class LotTiles;
class LotTerrain;
class LotWalls;
class LotPool;
class LotWater;
class TerrainTool;
class RoomMap;

struct FoundationToolResult {
    bool Applied = false;
    std::string Command;
    int Changed = 0;
    int Charge = 0;
    std::optional<std::string> Refused;
    bool InsufficientFunds = false;
    int Budget = 0;
    bool Lowers = false;
};

// Only Indoor is defined so far (FoundationTool.cpp); the rest needs the simulation world.
class FoundationTool {
public:
    using Tile = std::pair<int, int>;
    using Edge = std::tuple<int, int, int>;  // (X, Y, Direction)

    static constexpr int ExpenseCategory = 7;
    static constexpr int TilePrice = 20;
    static constexpr int StepsPrice = 60;
    static const int TileRefund;
    static const int StepsRefund;

    static bool Indoor(const RoomMap& rooms, int x, int y);

private:
    static constexpr double RefundFactor = 0.800000011920929;
};

}  // namespace SimsEngine::World
