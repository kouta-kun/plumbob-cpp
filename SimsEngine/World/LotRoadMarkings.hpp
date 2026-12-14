#pragma once

#include <cstdint>
#include <span>

namespace SimsEngine::World {

class LotRoadMarkings {
public:
    static constexpr std::uint16_t LineAlongX = 10;
    static constexpr std::uint16_t LineAlongY = 11;

    static int AlignWithRuns(std::span<std::uint16_t> floors, int size);

private:
    static int Run(std::span<const std::uint16_t> floors, int size, int x, int y, int dx, int dy);
};

}  // namespace SimsEngine::World
