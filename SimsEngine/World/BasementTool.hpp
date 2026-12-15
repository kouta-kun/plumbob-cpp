#pragma once

#include <optional>
#include <string>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {
class IFamilyBudget;
}

namespace SimsEngine::World {

class FloorCatalog;
class LotWalls;
class WallCatalog;

struct BasementToolResult {
    bool Applied = false;
    std::string Command;
    int Changed = 0;
    int Charge = 0;
    std::optional<std::string> Refused;
    bool InsufficientFunds = false;
    int Budget = 0;
    std::optional<Formats::IffFile> Lot;
};

class BasementTool {
public:
    static constexpr int ExpenseCategory = 7;
    static constexpr int TilePrice = 30;
    static constexpr int WallStyle = 1;

    BasementTool(Simulation::SimulationWorld& world, const Formats::IffFile& lot, const FloorCatalog& floorCatalog,
                 const WallCatalog& wallCatalog, Simulation::IFamilyBudget& budget)
        : world_(&world), lot_(&lot), floorCatalog_(&floorCatalog), wallCatalog_(&wallCatalog), budget_(&budget) {}

    BasementToolResult Dig(int fromX, int fromY, int toX, int toY, int floorPattern);
    BasementToolResult Fill(int fromX, int fromY, int toX, int toY);

private:
    static constexpr int Level = Simulation::LotGeometry::BasementLevel;
    static constexpr int CursorObjectType = 9;

    struct Rect {
        int Left, Top, Right, Bottom;
    };

    static bool HasWall(LotWalls& walls, int fromX, int fromY, int toX);
    static std::optional<Rect> Bounds(int fromX, int fromY, int toX, int toY);
    bool OpensWall(int fromX, int fromY, int toX);
    bool UpperStoryUsesBasementLevel();
    bool Occupied(int x, int y);
    BasementToolResult Refused(const std::string& command, const std::string& reason, bool insufficientFunds = false);

    Simulation::SimulationWorld* world_;
    const Formats::IffFile* lot_;
    const FloorCatalog* floorCatalog_;
    const WallCatalog* wallCatalog_;
    Simulation::IFamilyBudget* budget_;
};

}  // namespace SimsEngine::World
