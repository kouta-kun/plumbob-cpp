#include "SimsSDL/Core/ScenePicking.hpp"

#include <algorithm>
#include <cfenv>
#include <cmath>
#include <limits>
#include <tuple>

namespace SimsSDL {

namespace {
constexpr float StoryLiftPerLevel = 2.95f * 40.0f;  // PlacementPreview
}

std::vector<SceneDrawItem> SceneDrawItem::Ordered(const LotScene& scene) {
    struct Entry {
        std::tuple<int, int, float, int> Key;
        SceneDrawItem Item;
    };
    const int spriteCount = static_cast<int>(scene.Sprites.size());
    std::vector<Entry> entries;
    for (int i = 0; i < spriteCount; i++) {
        const auto& s = scene.Sprites[static_cast<std::size_t>(i)];
        entries.push_back({{LotScene::Elevation(s.Level.value_or(1)), s.Layer.value_or(0),
                            s.Depth.value_or(static_cast<float>(i)), i},
                           {ItemKind::Sprite, i}});
    }
    if (scene.Meshes) {
        for (int i = 0; i < static_cast<int>(scene.Meshes->size()); i++) {
            const auto& m = (*scene.Meshes)[static_cast<std::size_t>(i)];
            entries.push_back(
                {{LotScene::Elevation(m.Level.value_or(1)), m.Layer.value_or(1), m.Depth, spriteCount + i},
                 {ItemKind::Mesh, i}});
        }
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.Key < b.Key; });
    std::vector<SceneDrawItem> result;
    result.reserve(entries.size());
    for (const auto& entry : entries) result.push_back(entry.Item);
    return result;
}

SceneViewport::SceneViewport(const LotScene& scene, Base::Vector2 canvas, float panelHeight, float zoomFactor,
                             float uiScale, Base::Vector2 pan) {
    Size = {canvas.X, std::max(1.0f, canvas.Y - panelHeight)};
    Scale = std::max(uiScale, 0.01f) * zoomFactor;
    const auto clamped = ClampedPan(pan, scene, Scale);
    const auto rawOrigin = (Size - Base::Vector2{scene.Width, scene.Height} * Scale) * 0.5f + clamped;
    // nearbyint rounds halves to even, as MidpointRounding.ToEven does.
    Origin = {std::nearbyint(rawOrigin.X), std::nearbyint(rawOrigin.Y)};
}

Base::Vector2 SceneViewport::ClampedPan(Base::Vector2 pan, const LotScene& scene, float scale) {
    if (scene.LotWidth && scene.LotHeight && *scene.LotWidth > 2 && *scene.LotHeight > 2 && scene.OriginX &&
        scene.OriginY && scale > 0.0f) {
        const Base::Vector2 size{static_cast<float>(*scene.LotWidth), static_cast<float>(*scene.LotHeight)};
        const Base::Vector2 origin{*scene.OriginX, *scene.OriginY};
        const auto centre = Base::Vector2{scene.Width, scene.Height} * 0.5f;
        const Base::Vector2 projected{centre.X - pan.X / scale + origin.X - 34.0f,
                                      centre.Y - pan.Y / scale + origin.Y - 158.0f};
        const int topVisibleStory = scene.RoofsVisible == true
                                        ? std::max(scene.SelectedLevel(), scene.Stories.value_or(1))
                                        : scene.SelectedLevel();
        const float extraLift = static_cast<float>(std::max(0, topVisibleStory - 1)) * StoryLiftPerLevel;
        const Base::Vector2 camera0{projected.Y / 32.0f + projected.X / 64.0f,
                                    projected.Y / 32.0f - projected.X / 64.0f};
        const float liftShift =
            extraLift > 0.0f
                ? std::clamp(32.0f * std::max(1.0f - camera0.X, 1.0f - camera0.Y), 0.0f, extraLift)
                : 0.0f;
        const Base::Vector2 lifted{projected.X, projected.Y + liftShift};
        const Base::Vector2 camera{lifted.Y / 32.0f + lifted.X / 64.0f, lifted.Y / 32.0f - lifted.X / 64.0f};
        auto source = LotPoint(scene.Camera(), camera, size);
        source = {std::min(std::max(source.X, 1.0f), size.X - 1.0f), std::min(std::max(source.Y, 1.0f), size.Y - 1.0f)};
        const auto clamped = ProjectedPoint(scene.Camera(), source, size) - origin - Base::Vector2{0.0f, liftShift};
        return (centre - clamped) * scale;
    }
    const auto limit = Base::Vector2{scene.Width, scene.Height} * (scale * 0.5f);
    return {std::min(std::max(pan.X, -limit.X), limit.X), std::min(std::max(pan.Y, -limit.Y), limit.Y)};
}

std::vector<Base::Vector4> ComputeMeshBounds(const std::vector<LotScene::Mesh>& meshes) {
    constexpr float most = std::numeric_limits<float>::max();
    std::vector<Base::Vector4> bounds;
    bounds.reserve(meshes.size());
    for (const auto& mesh : meshes) {
        Base::Vector4 box{most, most, -most, -most};
        for (const auto& v : mesh.Vertices)
            box = {std::min(box.X, v.X), std::min(box.Y, v.Y), std::max(box.Z, v.X), std::max(box.W, v.Y)};
        bounds.push_back(box);
    }
    return bounds;
}

}  // namespace SimsSDL
