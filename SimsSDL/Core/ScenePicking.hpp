#pragma once

// ScenePicking.cs: so far draw order, the viewport and mesh bounds. Picking itself comes with the live lot.
#include <optional>
#include <vector>

#include "SimsSDL/Core/LotScene.hpp"

namespace SimsSDL {

struct SceneDrawItem {
    enum class ItemKind : std::uint8_t { Sprite, Mesh };

    ItemKind Kind = ItemKind::Sprite;
    int Index = 0;

    bool IsSprite() const { return Kind == ItemKind::Sprite; }
    static std::vector<SceneDrawItem> Ordered(const LotScene& scene);
};

struct SceneViewport {
    Base::Vector2 Size;
    float Scale = 1;
    Base::Vector2 Origin;

    SceneViewport(const LotScene& scene, Base::Vector2 canvas, float panelHeight, float zoomFactor, float uiScale,
                  Base::Vector2 pan);
    static Base::Vector2 ClampedPan(Base::Vector2 pan, const LotScene& scene, float scale);
};

// Screen bounds as (minX, minY, maxX, maxY); a mesh with no vertices gets an empty box.
std::vector<Base::Vector4> ComputeMeshBounds(const std::vector<LotScene::Mesh>& meshes);

}  // namespace SimsSDL
