#pragma once

#include <array>
#include <cstdint>

#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/WallpaperCatalog.hpp"

namespace SimsEngine::Simulation {
class IFamilyBudget;
}

namespace SimsEngine::World {

class LotTiles;
class RoomMap;

class WallpaperTool {
public:
    WallpaperTool(LotWalls& walls, const WallpaperCatalog& catalog, Simulation::IFamilyBudget& budget,
                  const LotTiles* tiles = nullptr)
        : walls_(&walls), catalog_(&catalog), budget_(&budget), tiles_(tiles) {}

    static constexpr int ExpenseCategory = 7;
    static constexpr int FenceError = 0x2e;

private:
    static constexpr double RefundFactor = 0.800000011920929;
    static constexpr std::array<int, 4> FenceStyles{2, 12, 13, 14};

public:
    static bool CanChangeStyle(std::uint8_t style);

    int Pending() const { return pending_; }
    bool InsufficientFunds() const { return insufficientFunds_; }
    int Error() const { return error_; }

    bool Dot(int x, int y, int bit, int side, int pattern, bool erase);
    int Fill(const RoomMap& rooms, int x, int y, int pattern, bool erase, int side = 0);
    int Commit();

private:
    LotWalls* walls_;
    const WallpaperCatalog* catalog_;
    Simulation::IFamilyBudget* budget_;
    const LotTiles* tiles_;
    int pending_ = 0;
    bool insufficientFunds_ = false;
    int error_ = 0;
};

}  // namespace SimsEngine::World
