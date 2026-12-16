#pragma once

// SceneAnimation (SceneModels.cs): what moves, replacing the previous frame's on top of a loaded scene. Overhead
// feedback, skill meters and the voxel map come with the interface.
#include <optional>
#include <vector>

#include "SimsSDL/Core/LotScene.hpp"

namespace SimsSDL {

struct SceneAnimation {
    long long BaseRevision = 0, Sequence = 0;
    int TextureStart = 0;  // Textures replaces everything from here on
    std::vector<LotScene::Texture> Textures;
    std::vector<LotScene::Sprite> Sprites;
    std::vector<LotScene::Mesh> Meshes;
    std::vector<LotScene::CensorRect> CensorRects;
    std::optional<SceneLighting> Lighting;
    std::optional<std::vector<int>> NonInteractiveObjectIds;
};

}  // namespace SimsSDL
