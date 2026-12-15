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

// FoundationTool.cpp holds what stands alone; FoundationTool.World.cpp what needs the simulation world.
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

    FoundationTool(Simulation::SimulationWorld& world, LotFoundation& foundation, const LotTiles& tiles,
                   LotTerrain& terrain, LotWalls& walls, const LotPool& pools, const LotWater& water,
                   Simulation::IFamilyBudget& budget, TerrainTool* leveller = nullptr)
        : world_(&world), foundation_(&foundation), tiles_(&tiles), terrain_(&terrain), walls_(&walls),
          pools_(&pools), water_(&water), budget_(&budget), leveller_(leveller) {}

    FoundationToolResult Rectangle(int fromX, int fromY, int toX, int toY, bool erase,
                                   int height = LotFoundation::DefaultUnits,
                                   std::uint16_t pattern = LotFoundation::DefaultPattern);
    FoundationToolResult House(int x, int y, bool erase, int height = LotFoundation::DefaultUnits,
                               std::uint16_t pattern = LotFoundation::DefaultPattern);
    FoundationToolResult Steps(int fromX, int fromY, int toX, int toY, bool erase);
    FoundationToolResult PaintSide(int x, int y, int side, std::uint16_t pattern, bool wholeFoundation, int sidePrice);

private:
    struct Rect {
        int Left, Top, Right, Bottom;
    };
    // Kept in the order added, which decides between two doors sharing a step.
    struct DoorEdgeSet {
        std::vector<Edge> Ordered;
        std::set<Edge> Seen;
        void Add(const Edge& edge) {
            if (Seen.insert(edge).second) Ordered.push_back(edge);
        }
        bool Contains(const Edge& edge) const { return Seen.contains(edge); }
    };

    static constexpr double RefundFactor = 0.800000011920929;
    static constexpr int CursorObjectType = 9;

    FoundationToolResult Raise(const std::string& command, const std::vector<Tile>& area, std::uint8_t reference,
                               bool erase, bool doorSteps, int height, std::uint16_t pattern,
                               const std::map<Tile, int>& halves = {});
    static Tile HalfCentre(int half);
    static bool IndoorAt(const RoomMap& rooms, int x, int y, const Tile& sub);
    bool StraddlesEdge(const std::vector<Tile>& changed, const LotFoundation& after) const;
    DoorEdgeSet DoorEdges() const;
    int NextStepsDirection(int x, int y, int current, bool& walledOff);
    static std::vector<Tile> OrphanedSteps(const LotFoundation& layout);
    bool Exposed(int x, int y, int side) const;
    bool Occupied(int x, int y);
    bool EdgeHasWall(int x, int y, int direction);
    static bool InLot(int x, int y);
    static std::optional<Rect> Bounds(int fromX, int fromY, int toX, int toY);
    FoundationToolResult Refused(const std::string& command, const std::string& reason,
                                 bool insufficientFunds = false);

    Simulation::SimulationWorld* world_;
    LotFoundation* foundation_;
    const LotTiles* tiles_;
    LotTerrain* terrain_;
    LotWalls* walls_;
    const LotPool* pools_;
    const LotWater* water_;
    Simulation::IFamilyBudget* budget_;
    TerrainTool* leveller_;
};

}  // namespace SimsEngine::World
