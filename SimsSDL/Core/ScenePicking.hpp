#pragma once

// ScenePicking.cs: draw order, the viewport, mesh bounds and picking objects. Picking walls and foundation sides
// comes with buy and build. GroundTile is in BuildBrushes.hpp with the GroundTilePicker.
#include <functional>
#include <optional>
#include <vector>

#include "SimsSDL/Core/BuildBrushes.hpp"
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

// The alpha of each pixel of a texture, or the depth bytes of a depth texture.
using PickMask = std::vector<std::uint8_t>;

// The object drawn at a point of the scene, if any. Walls and the like hide what is behind them.
std::optional<int> PickObject(const LotScene& scene, const std::vector<SceneDrawItem>& items,
                              const std::vector<Base::Vector4>& meshBounds, Base::Vector2 point, LotZoom zoom,
                              const std::function<const PickMask&(int texture)>& masks);

// The wall drawn at a point of the scene, if any.
std::optional<LotScene::WallSide> PickWall(const LotScene& scene, const std::vector<SceneDrawItem>& items,
                                           Base::Vector2 point, LotZoom zoom,
                                           const std::function<const PickMask&(int texture)>& masks);

// The tile of the current floor at a point of the scene.
std::optional<GroundTile> PickGroundTile(const LotScene& scene, Base::Vector2 point);

}  // namespace SimsSDL
