#include "SimsEngine/Simulation/FanSeasonsLocations.hpp"

#include <algorithm>
#include <cstdlib>

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::Simulation {

const std::array<FanSeasonsLocations::Cell, 7> FanSeasonsLocations::AdultFootprint = {
    {{0, 0}, {-1, 1}, {0, 1}, {1, 1}, {-1, 2}, {0, 2}, {1, 2}}};
const std::array<FanSeasonsLocations::Cell, 5> FanSeasonsLocations::ChildFootprint = {
    {{0, 0}, {-1, 1}, {0, 1}, {1, 1}, {0, 2}}};
const std::array<int, 8> FanSeasonsLocations::DirectionX = {0, 1, 1, 1, 0, -1, -1, -1};
const std::array<int, 8> FanSeasonsLocations::DirectionY = {-1, -1, 0, 1, 1, 1, 0, -1};

bool FanSeasonsLocations::Find(SimulationWorld& world, XObject* item, std::uint8_t mode, XObject* near,
                               TreeStack* stack) {
    const auto* found = world.LotRoomMaps.Find(Level);
    if (!found) return false;
    const auto map = *found;
    if (mode == OnRoad) {
        const int x = item->Position.X >> 4;
        const int y = item->Position.Y >> 4;
        return item->Position.Height == Level && x >= 0 && y >= 0 && x < map->Width && y < map->Height &&
               IsRoad(world, *map, x, y);
    }
    Footprint footprint;
    if (mode == OutdoorGround)
        footprint = AdultFootprint;
    else if (mode == OutdoorGroundSmall)
        footprint = ChildFootprint;
    return Find(world, *map, item, mode == OutdoorFloor, mode == OutdoorFloor ? nullptr : near, footprint, stack);
}

bool FanSeasonsLocations::Find(SimulationWorld& world, const World::RoomMap& map, XObject* item, bool floorOnly,
                               XObject* near, Footprint footprint, TreeStack* stack) {
    const int direction = (*item)[ObjectData::Direction] & 7;
    std::vector<Tile> candidates;
    for (int x = 1; x < map.Width - 1; x++)
        for (int y = 1; y < map.Height - 1; y++) {
            if (floorOnly && Floor(map, x, y) == 0) continue;
            bool bare = true;
            for (const auto cell : footprint) {
                const auto [cx, cy] = CellTile(x, y, direction, cell);
                if (!IsBareOutdoorGround(world, map, cx, cy)) {
                    bare = false;
                    break;
                }
            }
            if (!bare || IsRoad(world, map, x, y) || !IsOutdoor(map, x, y)) continue;
            candidates.push_back({x, y});
        }
    if (candidates.empty()) return false;
    std::size_t start = 0;
    if (near) {
        const int nx = near->Position.X >> 4;
        const int ny = near->Position.Y >> 4;
        std::ranges::stable_sort(candidates, {}, [nx, ny](const Tile& c) {
            return (c.X - nx) * (c.X - nx) + (c.Y - ny) * (c.Y - ny);
        });
    } else {
        start = world.NextRandom() % static_cast<std::uint32_t>(candidates.size());
    }
    for (std::size_t i = 0; i < candidates.size(); i++) {
        const auto [x, y] = candidates[(start + i) % candidates.size()];
        if (!FootprintFits(world, map, item, x, y, direction, footprint, stack)) continue;
        const ObjectPosition at{(x << 4) | 8, (y << 4) | 8, Level};
        if (!world.CanPlaceObject(item, at, stack)) continue;
        world.PlaceObject(item, at, stack);
        return true;
    }
    return false;
}

bool FanSeasonsLocations::FootprintFits(SimulationWorld& world, const World::RoomMap& map, XObject* item, int x,
                                        int y, int direction, Footprint footprint, TreeStack* stack) {
    for (std::size_t k = 0; k < footprint.size(); k++) {
        const auto [cx, cy] = CellTile(x, y, direction, footprint[k]);
        for (const auto other : footprint) {
            const auto [mx, my] = CellTile(x, y, direction, other);
            if (std::abs(mx - cx) + std::abs(my - cy) == 1 && WallBetween(map, cx, cy, mx, my)) return false;
        }
        if (UnderOtherImprint(world, item, cx, cy)) return false;
        if (k > 0 && !world.CanPlaceObject(item, ObjectPosition{(cx << 4) | 8, (cy << 4) | 8, Level}, stack))
            return false;
    }
    return true;
}

FanSeasonsLocations::Tile FanSeasonsLocations::CellTile(int x, int y, int direction, Cell cell) {
    const int back = (direction + 4) & 7;
    const int side = (direction + 2) & 7;
    return {x + cell.Back * DirectionX[back] + cell.Side * DirectionX[side],
            y + cell.Back * DirectionY[back] + cell.Side * DirectionY[side]};
}

bool FanSeasonsLocations::UnderOtherImprint(SimulationWorld& world, XObject* item, int cx, int cy) {
    if (!item->TypeRecord) return false;
    const int guid = item->TypeRecord->Key;
    for (const auto& [id, other] : world.Objects) {
        if (other == item || !other->TypeRecord || other->TypeRecord->Key != guid || other->Position.Height != Level)
            continue;
        const int ox = other->Position.X >> 4;
        const int oy = other->Position.Y >> 4;
        if (std::abs(ox - cx) > 2 || std::abs(oy - cy) > 2) continue;
        for (const auto cell : AdultFootprint) {
            const auto tile = CellTile(ox, oy, (*other)[ObjectData::Direction] & 7, cell);
            if (tile.X == cx && tile.Y == cy) return true;
        }
    }
    return false;
}

bool FanSeasonsLocations::WallBetween(const World::RoomMap& map, int x, int y, int nx, int ny) {
    const int own = Segments(map, x, y);
    if ((own & 0x30) != 0) return true;
    const int other = Segments(map, nx, ny);
    const int dx = nx - x;
    const int dy = ny - y;
    if (dx == -1 && dy == 0) return (own & 1) != 0 || (other & 4) != 0;
    if (dx == 1 && dy == 0) return (own & 4) != 0 || (other & 1) != 0;
    if (dx == 0 && dy == -1) return (own & 2) != 0 || (other & 8) != 0;
    if (dx == 0 && dy == 1) return (own & 8) != 0 || (other & 2) != 0;
    return false;
}

int FanSeasonsLocations::Segments(const World::RoomMap& map, int x, int y) {
    if (x < 0 || y < 0 || x >= map.Width || y >= map.Height) return 0;
    const auto wall = map.RuntimeWallAt(x, y);
    return wall ? wall->Segments : 0;
}

std::uint16_t FanSeasonsLocations::Floor(const World::RoomMap& map, int x, int y) {
    const auto floor = map.FloorGridWordOrZeroAt(x, y);
    return floor >= 65534 ? std::uint16_t{0} : floor;
}

bool FanSeasonsLocations::IsRoad(SimulationWorld& world, const World::RoomMap& map, int x, int y) {
    const auto floor = Floor(map, x, y);
    if (floor >= 9 && floor <= 11) return true;
    const bool locked = world.LotTileFlags && !world.LotTileFlags->InsideLot(x, y);
    return locked && floor != 0 && floor != 12;
}

bool FanSeasonsLocations::IsOutdoor(const World::RoomMap& map, int x, int y) {
    const auto room = map.RoomAt(x, y);
    return room == World::RoomMap::NoRoom || map.IsOutside(room);
}

bool FanSeasonsLocations::IsBareOutdoorGround(SimulationWorld& world, const World::RoomMap& map, int x, int y) {
    return x >= 1 && y >= 1 && x < map.Width - 1 && y < map.Height - 1 && Floor(map, x, y) == 0 &&
           !IsRoad(world, map, x, y) && IsOutdoor(map, x, y);
}

}  // namespace SimsEngine::Simulation
