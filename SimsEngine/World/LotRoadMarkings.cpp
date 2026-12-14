#include "SimsEngine/World/LotRoadMarkings.hpp"

#include <vector>

#include "SimsEngine/World/LotSupport.hpp"

namespace SimsEngine::World {

int LotRoadMarkings::AlignWithRuns(std::span<std::uint16_t> floors, int size) {
    std::vector<int> turned;
    std::vector<int> undecided;
    int kept = 0;
    for (int x = 0; x < size; x++)
        for (int y = 0; y < size; y++) {
            const int index = x * size + y;
            const auto floor = LotSupport::At(floors, index);
            if (floor != LineAlongX && floor != LineAlongY) continue;
            const int alongX = Run(floors, size, x, y, 1, 0);
            const int alongY = Run(floors, size, x, y, 0, 1);
            if (alongX == alongY)
                undecided.push_back(index);
            else if (floor == (alongX > alongY ? LineAlongX : LineAlongY))
                kept++;
            else
                turned.push_back(index);
        }
    if (static_cast<int>(turned.size()) > kept) turned.insert(turned.end(), undecided.begin(), undecided.end());
    for (const int index : turned) floors[index] ^= 1;
    return static_cast<int>(turned.size());
}

int LotRoadMarkings::Run(std::span<const std::uint16_t> floors, int size, int x, int y, int dx, int dy) {
    int count = 1;
    for (int sign = -1; sign <= 1; sign += 2) {
        int cx = x + dx * sign;
        int cy = y + dy * sign;
        while (cx >= 0 && cy >= 0 && cx < size && cy < size) {
            const auto floor = LotSupport::At(floors, cx * size + cy);
            if (floor != LineAlongX && floor != LineAlongY) break;
            count++;
            cx += dx * sign;
            cy += dy * sign;
        }
    }
    return count;
}

}  // namespace SimsEngine::World
