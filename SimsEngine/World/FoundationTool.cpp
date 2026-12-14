#include "SimsEngine/World/FoundationTool.hpp"

#include "SimsEngine/World/RoomMap.hpp"

namespace SimsEngine::World {

const int FoundationTool::TileRefund = static_cast<int>(TilePrice * RefundFactor);
const int FoundationTool::StepsRefund = static_cast<int>(StepsPrice * RefundFactor);

bool FoundationTool::Indoor(const RoomMap& rooms, int x, int y) {
    static constexpr Tile Quadrants[] = {{8, 8}, {4, 4}, {12, 12}, {12, 4}, {4, 12}};
    if (x < 0 || y < 0 || x >= rooms.Width || y >= rooms.Height) return false;
    for (const auto& [sx, sy] : Quadrants) {
        const auto room = rooms.RoomAtPosition(x * 16 + sx, y * 16 + sy);
        if (room != RoomMap::NoRoom && !rooms.IsOutside(room)) return true;
    }
    return false;
}

}  // namespace SimsEngine::World
