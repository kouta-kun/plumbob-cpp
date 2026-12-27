#pragma once

// LotSurroundings.cs: the ground, roads, sidewalks, water and trees beyond the lot's edge. The plugin scenery
// instance list is left out with the plugin host.
#include <deque>
#include <cstdint>
#include <vector>

#include "SimsSDL/Core/LotScene.hpp"

namespace SimsSDL {

struct LotSurroundings {
    std::deque<LotScene::TerrainVertex> Terrain;  // each point of the ground once; in pieces, for small heaps
    std::vector<float> Depths;                     // one per point
    std::deque<std::uint32_t> Indices;                // the ground's triangles, three points each
    LotScene::MeshList Roads;
    std::vector<LotScene::Sprite> Decorations;  // sorted by depth
    int SurfaceMaskWidth = 0, SurfaceMaskHeight = 0, SurfaceMaskMargin = 0;
    std::vector<std::uint8_t> SurfaceMask;

    // Empty when the scene carries no terrain for its whole lot.
    LotSurroundings(const LotScene& scene, int margin);
};

}  // namespace SimsSDL
