#pragma once

#include <array>
#include <cstdint>

namespace SimsSimulation {

struct TerrainColor {
    std::uint8_t R = 0;
    std::uint8_t G = 0;
    std::uint8_t B = 0;
    friend bool operator==(const TerrainColor&, const TerrainColor&) = default;

    static TerrainColor Lerp(TerrainColor a, TerrainColor b, float amount);
};

// Indexed 0 through 7 by lot terrain type: 0, 2, and 4 for grass; 1 for beach sand; 3 for snow; 5 for magic dark
// grass; 6 for magic autumn grass; and 7 for magic cloud.
struct TerrainColors {
    static const std::array<TerrainColor, 8> LightGreen;
    static const std::array<TerrainColor, 8> LightBrown;
    static const std::array<TerrainColor, 8> DarkGreen;
    static const std::array<TerrainColor, 8> DarkBrown;
};

}  // namespace SimsSimulation
