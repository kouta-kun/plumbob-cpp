#pragma once

#include <utility>

#include "SimsEngine/World/LotWalls.hpp"

namespace SimsEngine::World {

// Whether a wall stands on the tile's diagonal, or between it and a neighbour that is flooded or about to be.
template <typename Flooded>
bool WallBlocksFlooding(LotWalls& walls, int x, int y, int left, int top, int right, int bottom,
                        const Flooded& flooded) {
    if ((walls.At(x, y)[0] & 0x30) != 0) return true;
    static constexpr std::pair<int, int> Directions[] = {{-1, 0}, {0, -1}, {1, 0}, {0, 1}};
    for (const auto& [dx, dy] : Directions) {
        const int nx = x + dx;
        const int ny = y + dy;
        const bool inside = nx >= left && nx <= right && ny >= top && ny <= bottom;
        if (!inside && !flooded(nx, ny)) continue;
        const int edge = dx < 0   ? walls.At(x, y)[0] & 1
                         : dy < 0 ? walls.At(x, y)[0] & 2
                         : dx > 0 ? (walls.At(x, y)[0] & 4) | (walls.At(nx, ny)[0] & 1)
                                  : (walls.At(x, y)[0] & 8) | (walls.At(nx, ny)[0] & 2);
        if (edge != 0) return true;
    }
    return false;
}

}  // namespace SimsEngine::World
