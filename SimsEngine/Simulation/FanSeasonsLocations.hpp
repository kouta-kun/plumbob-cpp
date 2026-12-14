#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include <span>

namespace SimsEngine::Simulation {

class FanSeasonsLocations {
public:
    static constexpr std::uint8_t OutdoorFloor = 7;
    static constexpr std::uint8_t OutdoorOffRoad = 8;
    static constexpr std::uint8_t OutdoorGround = 9;
    static constexpr std::uint8_t OutdoorGroundSmall = 10;
    static constexpr std::uint8_t OnRoad = 11;

private:
    struct Cell {
        int Side = 0;
        int Back = 0;
    };
    struct Tile {
        int X = 0;
        int Y = 0;
    };
    using Footprint = std::span<const Cell>;

    static constexpr int Level = 1;
    static const std::array<Cell, 7> AdultFootprint;
    static const std::array<Cell, 5> ChildFootprint;
    static const std::array<int, 8> DirectionX;
    static const std::array<int, 8> DirectionY;

public:
    static bool Handles(std::uint8_t mode) { return mode >= OutdoorFloor && mode <= OnRoad; }
    static bool Find(SimulationWorld& world, XObject* item, std::uint8_t mode, XObject* near, TreeStack* stack);

private:
    static bool Find(SimulationWorld& world, const World::RoomMap& map, XObject* item, bool floorOnly, XObject* near,
                     Footprint footprint, TreeStack* stack);
    static bool FootprintFits(SimulationWorld& world, const World::RoomMap& map, XObject* item, int x, int y,
                              int direction, Footprint footprint, TreeStack* stack);
    static Tile CellTile(int x, int y, int direction, Cell cell);
    static bool UnderOtherImprint(SimulationWorld& world, XObject* item, int cx, int cy);
    static bool WallBetween(const World::RoomMap& map, int x, int y, int nx, int ny);
    static int Segments(const World::RoomMap& map, int x, int y);
    static std::uint16_t Floor(const World::RoomMap& map, int x, int y);
    static bool IsRoad(SimulationWorld& world, const World::RoomMap& map, int x, int y);
    static bool IsOutdoor(const World::RoomMap& map, int x, int y);
    static bool IsBareOutdoorGround(SimulationWorld& world, const World::RoomMap& map, int x, int y);
};

}  // namespace SimsEngine::Simulation
