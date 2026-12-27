#pragma once

// LotSurroundings.cs: the ground, roads, sidewalks, water and trees beyond the lot's edge. The plugin scenery
// instance list is left out with the plugin host.
#include <cstdint>
#include <vector>

#include "SimsSDL/Core/LotScene.hpp"

namespace SimsSDL {

struct LotSurroundings {
    std::vector<LotScene::TerrainVertex> Terrain;  // each point of the ground once
    std::vector<float> Depths;                     // one per point
    std::vector<std::uint32_t> Indices;            // the ground's triangles, three points each
    std::vector<LotScene::Mesh> Roads;
    std::vector<LotScene::Sprite> Decorations;  // sorted by depth
    int SurfaceMaskWidth = 0, SurfaceMaskHeight = 0, SurfaceMaskMargin = 0;
    std::vector<std::uint8_t> SurfaceMask;

    // Empty when the scene carries no terrain for its whole lot.
    LotSurroundings(const LotScene& scene, int margin);
};

}  // namespace SimsSDL
