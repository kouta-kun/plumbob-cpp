#include "SimsEngine/World/LotRoofGrid.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::World {

using Simulation::LotGeometry;
using Simulation::ObjectData;
using Simulation::XObject;

RoofGrid LotRoofGrid::Build(const Formats::IffFile& lot, int level, const std::vector<XObject*>& objects, bool grow) {
    auto grid = Seed(lot, level, objects);
    grid.Plan(grow);
    return grid;
}

RoofGrid LotRoofGrid::Build(const Formats::IffFile& lot, int level, const std::vector<XObject*>& objects,
                            const RoofGrid* upperRoof) {
    auto grid = Seed(lot, level, objects);
    grid.Plan(upperRoof);
    return grid;
}

RoofGrid LotRoofGrid::Seed(const Formats::IffFile& lot, int level, const std::vector<XObject*>& objects) {
    if (level < 1 || level > LotGeometry::MaxSupportedStories) throw Base::ArgumentOutOfRangeException("level");
    const auto rooms = RoomMap::Build(lot, level, LotWalls::Size, LotWalls::Size);
    const auto terrain = LotTerrain::Read(lot);
    const int upperLevel = level + 1;
    std::optional<LotFloors> upperFloors;
    if (upperLevel <= LotGeometry::MaxSupportedStories && LotFloors::HasStoredArray(lot, upperLevel))
        upperFloors.emplace(LotFloors::Read(lot, upperLevel));
    std::map<std::pair<int, int>, std::vector<const XObject*>> localObjects;
    std::set<std::pair<int, int>> upperObjects;
    for (const auto* item : objects) {
        const std::pair<int, int> tile{item->Position.X >> 4, item->Position.Y >> 4};
        if (item->Position.Height == level) localObjects[tile].push_back(item);
        if (item->Position.Height == upperLevel) upperObjects.insert(tile);
    }
    const auto anyLocal = [&](std::pair<int, int> tile, const auto& predicate) {
        const auto found = localObjects.find(tile);
        return found != localObjects.end() && std::ranges::any_of(found->second, predicate);
    };
    std::map<std::uint16_t, bool> roofable;
    for (const auto room : rooms.RoomIds) {
        const auto tiles = rooms.TilesInRoom(room);
        const bool flat = std::ranges::all_of(tiles, [&](const auto& tile) {
            return terrain.IsFlatAt(tile.first, tile.second, terrain.ReferenceHeight(tile.first, tile.second));
        });
        const bool roomOverride = (room & 0x3ff) != 0 && std::ranges::any_of(tiles, [&](const auto& tile) {
            return anyLocal(tile, [](const XObject* item) {
                return (*item)[ObjectData::Hidden] == 0 && item->RoomWord84() >= 0 &&
                       (*item)[ObjectData::Category] == 8;
            });
        });
        roofable[room] = flat && (roomOverride || !rooms.IsOutside(room));
    }
    std::vector<DrawnRoof> drawn;
    for (const auto& roof : LotRoofPlan::Read(lot).OnLevel(level))
        if (roof.Shape != RoofShape::Dormer) drawn.push_back(roof);
    if (!drawn.empty()) {
        for (const auto room : rooms.RoomIds) {
            if (!roofable[room]) continue;
            int tiles = 0, covered = 0;
            for (const auto& [x, y] : rooms.TilesInRoom(room)) {
                tiles++;
                if (std::ranges::any_of(drawn, [&](const DrawnRoof& roof) { return roof.Covers(x, y); })) covered++;
            }
            if (covered * 2 >= tiles) roofable[room] = false;
        }
    }
    const auto isRoofable = [&](std::uint16_t room) {
        const auto found = roofable.find(room);
        return found != roofable.end() && found->second;
    };
    RoofGrid grid(LotWalls::Size * 2);
    for (int x = 0; x < LotWalls::Size; x++)
        for (int y = 0; y < LotWalls::Size; y++) {
            const auto room = rooms.RoomAt(x, y);
            bool has = false;
            if (room != RoomMap::NoRoom) {
                has = isRoofable(room);
            } else if (const auto pair = rooms.AdjacentRoomsAtTile(x, y)) {
                has = isRoofable(pair->first) || isRoofable(pair->second);
            }
            const bool blocked =
                upperLevel <= LotGeometry::MaxSupportedStories &&
                ((upperFloors && upperFloors->At(x, y) != 0) ||
                 (upperObjects.contains({x, y}) && anyLocal({x, y}, [](const XObject* item) {
                      return item->TypeRecord && item->TypeRecord->AutonomyAlternativeTypeFlag == StairsBuildModeType;
                  })));
            for (int dy = 0; dy < 2; dy++)
                for (int dx = 0; dx < 2; dx++) grid.Seed(y * 2 + dy, x * 2 + dx, has && !blocked, blocked);
        }
    return grid;
}

}  // namespace SimsEngine::World
