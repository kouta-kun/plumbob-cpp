#pragma once

#include <algorithm>
#include <utility>

namespace SimsSimulation {

struct SceneDepth {
    // Tile art depth maps resolve 8 depth8 steps behind the tile edge they stand on; depth-tested floors sit
    // equally far back, so they neither cover that base nor expose the art one story down.
    static constexpr float FloorBias = 0.0005f;

    static float Project(float x, float y, float height) {
        return std::clamp(0.62f - (x + y + height * 0.81649658f) * 0.003f, 0.001f, 0.999f);
    }
    static std::pair<float, float> Sprite(float x, float y, float height) {
        constexpr float HalfStep = 1.0f / 97.97959f;
        return {Project(x + 0.5f + 200.5f * HalfStep, y + 0.5f + 200.5f * HalfStep, height),
                Project(x + 0.5f - 53.5f * HalfStep, y + 0.5f - 53.5f * HalfStep, height)};
    }
};

}  // namespace SimsSimulation
