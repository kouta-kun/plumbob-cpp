#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {
class IFamilyBudget;
}

namespace SimsEngine::World {

class LotFloors;
class LotFoundation;
class LotPool;
class LotTerrain;
class LotTiles;
class LotWalls;
class LotWater;
class WallCatalog;

class WallTool {
public:
    static constexpr int ExpenseCategory = 7;
    static constexpr int ScaffoldStyle = 0xff;
    static constexpr int CrossesFoundationEdge = 0x40;

    WallTool(Simulation::SimulationWorld& world, LotWalls& walls, const LotTerrain& terrain, const WallCatalog& catalog,
             Simulation::IFamilyBudget& budget, const LotPool* pool = nullptr, const LotTiles* tiles = nullptr,
             const LotWater* water = nullptr, LotFloors* floors = nullptr)
        : world_(&world), walls_(&walls), terrain_(&terrain), catalog_(&catalog), budget_(&budget), pool_(pool),
          tiles_(tiles), water_(water), floors_(floors) {}

    bool Scaffold = false;
    const LotFoundation* Foundation = nullptr;

    int Pending() const { return pending_; }
    bool InsufficientFunds() const { return insufficientFunds_; }
    int Refused() const { return refused_; }
    int Error() const { return error_; }

    int Line(int fromX, int fromY, int toX, int toY, int style, int pattern, bool erase);
    int Rectangle(int x, int y, int width, int height, int style, int pattern);
    bool Erase(int x, int y, int bit, LotFloors* overrideFloors = nullptr);
    int Commit();

private:
    struct WallEdge {
        int X, Y, Bit;
    };
    struct PortalEdge {
        int OwnerX, OwnerY;
        std::uint8_t OwnerBit;
        int ExpectedStyle;
    };
    // A local wall bit of an object and the placement flag that selects it.
    using FlagTable = std::array<std::pair<std::uint32_t, std::uint16_t>, 4>;

    static constexpr double RefundFactor = 0.800000011920929;
    static constexpr int OpeningObjectType = 8;
    static constexpr int CursorObjectType = 9;
    static constexpr std::array<int, 6> OpeningStyles{3, 5, 6, 15, 22, 23};
    static constexpr std::array<int, 4> FenceStyles{2, 12, 13, 14};
    static constexpr FlagTable ClearFlags{{{1, 0x800}, {8, 0x400}, {2, 0x100}, {4, 0x200}}};
    static constexpr FlagTable OpeningFlags{{{1, 8}, {8, 4}, {2, 1}, {4, 2}}};

    bool Add(int x, int y, int bit, int style, int pattern, std::uint8_t reference);
    bool TrySellOpening(int x, int y, int bit, int& refund);
    std::vector<PortalEdge> CollectPortalWallEdges(Simulation::XObject* item);
    void ResetPortalWallEdges(const std::vector<PortalEdge>& edges);
    bool SegmentBlockedBySimOrInUseObject(int x, int y, int bit, bool diagonal);
    static bool OpensOn(const Simulation::XObject* item, int bit);
    static std::vector<WallEdge> Edges(int fromX, int fromY, int toX, int toY);
    bool CrossesFoundation(const std::vector<WallEdge>& edges) const;
    bool DiagonalConflict(int x, int y, int bit);
    bool TileTestFails(int x, int y, int bit);
    bool Unbuildable(int x, int y, int bit, bool diagonal) const;
    bool PoolBlocks(int x, int y, int bit, bool diagonal) const;
    bool WaterBlocks(int x, int y, int bit, bool diagonal) const;
    bool Fail(int code);
    void Validate(int x, int y);
    std::vector<Simulation::XObject*> EdgeObjects(int x, int y, int bit, const FlagTable& table);

    Simulation::SimulationWorld* world_;
    LotWalls* walls_;
    const LotTerrain* terrain_;
    const WallCatalog* catalog_;
    Simulation::IFamilyBudget* budget_;
    const LotPool* pool_;
    const LotTiles* tiles_;
    const LotWater* water_;
    LotFloors* floors_;
    int pending_ = 0;
    bool insufficientFunds_ = false;
    int refused_ = 0;
    int error_ = 0;
};

}  // namespace SimsEngine::World
