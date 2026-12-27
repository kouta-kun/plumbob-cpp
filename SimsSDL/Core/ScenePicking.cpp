#include "Base/FloatClass.hpp"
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

std::vector<Base::Vector4> ComputeMeshBounds(const LotScene::MeshList& meshes) {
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

namespace {

float Alpha(const LotScene& scene, int texture, Base::Vector2 uv, bool repeating, const PickMask& mask) {
    const auto& info = scene.Textures.at(static_cast<std::size_t>(texture));
    if (mask.empty()) return 0.0f;
    const Base::Vector2 at = repeating ? Base::Vector2{uv.X - std::floor(uv.X), uv.Y - std::floor(uv.Y)}
                                       : Base::Vector2{std::clamp(uv.X, 0.0f, 1.0f), std::clamp(uv.Y, 0.0f, 1.0f)};
    const Base::Vector2 p{at.X * info.Width - 0.5f, at.Y * info.Height - 0.5f};
    const int x = static_cast<int>(std::floor(p.X)), y = static_cast<int>(std::floor(p.Y));
    const float fx = p.X - x, fy = p.Y - y;
    const auto sample = [&](int sx, int sy) {
        const int column = repeating ? (sx % info.Width + info.Width) % info.Width : std::clamp(sx, 0, info.Width - 1);
        const int row = repeating ? (sy % info.Height + info.Height) % info.Height : std::clamp(sy, 0, info.Height - 1);
        return mask.at(static_cast<std::size_t>(row * info.Width + column)) / 255.0f;
    };
    const float top = sample(x, y) * (1 - fx) + sample(x + 1, y) * fx;
    const float bottom = sample(x, y + 1) * (1 - fx) + sample(x + 1, y + 1) * fx;
    return top * (1 - fy) + bottom * fy;
}

// Between the wall's edges at the two sides of its texture, whatever is transparent there.
bool IsInsideWallSpan(const LotScene& scene, int texture, Base::Vector2 uv, const PickMask& mask) {
    const auto& info = scene.Textures.at(static_cast<std::size_t>(texture));
    if (info.Width < 2 || info.Height < 2 || mask.empty()) return false;
    const auto span = [&](int column) -> std::optional<std::pair<float, float>> {
        int first = -1, last = -1;
        for (int row = 0; row < info.Height; row++) {
            if (mask.at(static_cast<std::size_t>(row * info.Width + column)) >= 64) {
                if (first < 0) first = row;
                last = row;
            }
        }
        if (first < 0) return std::nullopt;
        return std::pair{static_cast<float>(first), static_cast<float>(last + 1)};
    };
    const auto left = span(std::min(1, info.Width - 1)), right = span(std::max(0, info.Width - 2));
    if (!left || !right) return false;
    const float t = std::clamp(uv.X, 0.0f, 1.0f);
    const float top = left->first * (1 - t) + right->first * t;
    const float bottom = left->second * (1 - t) + right->second * t;
    const float y = uv.Y * info.Height;
    return y >= top && y <= bottom;
}

}  // namespace

std::optional<LotScene::WallSide> PickWall(const LotScene& scene, const std::vector<SceneDrawItem>& items,
                                           Base::Vector2 point, LotZoom zoom,
                                           const std::function<const PickMask&(int texture)>& masks) {
    if (!(point.X >= 0 && point.Y >= 0 && point.X < scene.Width && point.Y < scene.Height)) return std::nullopt;
    float solidDepth = 1.0f, fallbackDepth = 1.0f;
    std::optional<LotScene::WallSide> solid, fallback;
    for (const auto item : items) {
        if (!item.IsSprite()) continue;
        const auto& sprite = scene.Sprites[static_cast<std::size_t>(item.Index)];
        if (!sprite.Wall) continue;
        const auto* image = sprite.Image(zoom);
        const Base::Vector2 origin{sprite.X + (image ? image->X : 0.0f), sprite.Y + (image ? image->Y : 0.0f)};
        const Base::Vector2 size{image ? static_cast<float>(image->Width) : sprite.Width,
                                 image ? static_cast<float>(image->Height) : sprite.Height};
        Base::Vector2 uv{(point.X - origin.X) / size.X, (point.Y - origin.Y) / size.Y};
        if (uv.X < 0 || uv.Y < 0 || uv.X >= 1 || uv.Y >= 1) continue;
        if (sprite.Flip) uv.X = 1 - uv.X;

        const int color = image ? image->Texture : sprite.Texture;
        const float opacity = Alpha(scene, color, uv, false, masks(color));
        const auto depthTexture = image ? image->DepthTexture : sprite.DepthTexture;
        if (depthTexture && sprite.DepthNear && sprite.DepthFar) {
            const auto& info = scene.Textures.at(static_cast<std::size_t>(*depthTexture));
            const int x = std::min(info.Width - 1, static_cast<int>(uv.X * info.Width));
            const int y = std::min(info.Height - 1, static_cast<int>(uv.Y * info.Height));
            const auto raw = masks(*depthTexture).at(static_cast<std::size_t>(y * info.Width + x));
            const float near = *sprite.DepthNear, far = *sprite.DepthFar;
            if (opacity >= 0.25f && raw != 255) {
                const float depth = near + (far - near) * raw / 254.0f;
                if (depth <= solidDepth) {
                    solidDepth = depth;
                    solid = sprite.Wall;
                }
            }
            if (opacity >= 0.25f || IsInsideWallSpan(scene, color, uv, masks(color))) {
                const float depth = raw != 255 ? near + (far - near) * raw / 254.0f : near + (far - near) * uv.X;
                if (depth <= fallbackDepth) {
                    fallbackDepth = depth;
                    fallback = sprite.Wall;
                }
            }
        } else if (opacity >= 0.01f) {
            solid = sprite.Wall;
        }
    }
    return solid ? solid : fallback;
}

namespace {

// What is drawn on top at a point: an object, or the side of a foundation (an object of none).
struct ObjectHit {
    std::optional<int> Object;
    std::optional<FoundationSide> Side;
};

ObjectHit PickTop(const LotScene& scene, const std::vector<SceneDrawItem>& items,
                  const std::vector<Base::Vector4>& meshBounds, Base::Vector2 point, LotZoom zoom,
                  const std::function<const PickMask&(int texture)>& masks) {
    if (!(point.X >= 0 && point.Y >= 0 && point.X < scene.Width && point.Y < scene.Height)) return {};
    float storedDepth = 1.0f;
    ObjectHit visible;

    for (const auto item : items) {
        const auto index = static_cast<std::size_t>(item.Index);
        if (item.IsSprite()) {
            const auto& sprite = scene.Sprites[index];
            if (zoom <= LotZoom::Far && sprite.HideAtFarZoom == true) continue;
            const auto* image = sprite.Image(zoom);
            const Base::Vector2 origin{sprite.X + (image ? image->X : 0.0f), sprite.Y + (image ? image->Y : 0.0f)};
            const Base::Vector2 size{image ? static_cast<float>(image->Width) : sprite.Width,
                                     image ? static_cast<float>(image->Height) : sprite.Height};
            Base::Vector2 uv{(point.X - origin.X) / size.X, (point.Y - origin.Y) / size.Y};
            if (uv.X < 0 || uv.Y < 0 || uv.X >= 1 || uv.Y >= 1) continue;
            if (sprite.Flip) uv.X = 1 - uv.X;

            const int color = image ? image->Texture : sprite.Texture;
            const auto depthTexture = image ? image->DepthTexture : sprite.DepthTexture;
            const float opacity = Alpha(scene, color, uv, false, masks(color));
            if (depthTexture && sprite.DepthNear && sprite.DepthFar) {
                if (opacity < 0.25f) continue;
                const auto& info = scene.Textures.at(static_cast<std::size_t>(*depthTexture));
                const int x = std::min(info.Width - 1, static_cast<int>(uv.X * info.Width));
                const int y = std::min(info.Height - 1, static_cast<int>(uv.Y * info.Height));
                const auto raw = masks(*depthTexture).at(static_cast<std::size_t>(y * info.Width + x));
                if (raw == 255) continue;
                const float depth = *sprite.DepthNear + (*sprite.DepthFar - *sprite.DepthNear) * raw / 254.0f;
                if (depth > storedDepth) continue;
                storedDepth = depth;
            } else if (opacity < 0.01f) {
                continue;
            }
            const int id = sprite.Wall ? 0 : sprite.ObjectID.value_or(0);
            visible = ObjectHit{id == 0 ? std::nullopt : std::optional<int>(id), std::nullopt};
        } else {
            if (!scene.Meshes || index >= scene.Meshes->size()) continue;
            const auto& mesh = (*scene.Meshes)[index];
            if (index < meshBounds.size()) {
                const auto& box = meshBounds[index];
                if (point.X < box.X || point.Y < box.Y || point.X > box.Z || point.Y > box.W) continue;
            }
            const bool usesDepth = mesh.Unlit != true || mesh.Raised == true ||
                                   (mesh.Floor && mesh.Floor->Pattern == 65535) || mesh.Level.value_or(1) > 1;
            for (std::size_t offset = 0; offset + 2 < mesh.Vertices.size(); offset += 3) {
                const auto &a = mesh.Vertices[offset], &b = mesh.Vertices[offset + 1], &c = mesh.Vertices[offset + 2];
                const float abx = b.X - a.X, aby = b.Y - a.Y, acx = c.X - a.X, acy = c.Y - a.Y;
                const float rx = point.X - a.X, ry = point.Y - a.Y;
                const float determinant = abx * acy - aby * acx;
                if (std::abs(determinant) <= 0.000001f) continue;
                const float wb = (rx * acy - ry * acx) / determinant, wc = (abx * ry - aby * rx) / determinant;
                const float wa = 1 - wb - wc;
                if (wa < 0 || wb < 0 || wc < 0) continue;
                const float depth = a.Z * wa + b.Z * wb + c.Z * wc;
                if (usesDepth && depth > storedDepth) continue;
                const Base::Vector2 uv{a.U * wa + b.U * wb + c.U * wc, a.V * wa + b.V * wb + c.V * wc};
                const int texture = mesh.TextureFor(zoom);
                if (Alpha(scene, texture, uv, mesh.Roof.has_value(), masks(texture)) < 0.01f) continue;
                if (usesDepth) storedDepth = depth;
                if (mesh.FoundationSide && mesh.FoundationSide->size() == 3)
                    visible = ObjectHit{std::nullopt, FoundationSide{(*mesh.FoundationSide)[0], (*mesh.FoundationSide)[1],
                                                                     (*mesh.FoundationSide)[2]}};
                else
                    visible = ObjectHit{mesh.ObjectID == 0 ? std::nullopt : std::optional<int>(mesh.ObjectID),
                                        std::nullopt};
            }
        }
    }
    return visible;
}

}  // namespace

std::optional<int> PickObject(const LotScene& scene, const std::vector<SceneDrawItem>& items,
                              const std::vector<Base::Vector4>& meshBounds, Base::Vector2 point, LotZoom zoom,
                              const std::function<const PickMask&(int texture)>& masks) {
    return PickTop(scene, items, meshBounds, point, zoom, masks).Object;
}

std::optional<FoundationSide> PickFoundationSide(const LotScene& scene, const std::vector<SceneDrawItem>& items,
                                                 const std::vector<Base::Vector4>& meshBounds, Base::Vector2 point,
                                                 LotZoom zoom,
                                                 const std::function<const PickMask&(int texture)>& masks) {
    return PickTop(scene, items, meshBounds, point, zoom, masks).Side;
}

std::optional<GroundTile> PickGroundTile(const LotScene& scene, Base::Vector2 point) {
    const int width = scene.LotWidth.value_or(0), height = scene.LotHeight.value_or(0);
    const auto* vertices = scene.ConstructionVertices();
    if (width < 1 || width > 128 || height < 1 || height > 128 || !vertices ||
        vertices->size() != static_cast<std::size_t>(width * height * 6))
        return std::nullopt;
    const auto& diagonals = scene.FloorDiagonals;
    if (diagonals && diagonals->size() != static_cast<std::size_t>(width * height)) return std::nullopt;

    const auto inside = [&](std::size_t a, std::size_t b, std::size_t c, Base::Vector2 p) {
        const auto &va = (*vertices)[a], &vb = (*vertices)[b], &vc = (*vertices)[c];
        const float abx = vb.X - va.X, aby = vb.Y - va.Y, acx = vc.X - va.X, acy = vc.Y - va.Y;
        const float determinant = abx * acy - aby * acx;
        if (!Base::IsFinite(determinant) || std::abs(determinant) <= 0.000001f) return false;
        const float u = ((p.X - va.X) * acy - (p.Y - va.Y) * acx) / determinant;
        const float v = (abx * (p.Y - va.Y) - aby * (p.X - va.X)) / determinant;
        return u >= -0.00001f && v >= -0.00001f && u + v <= 1.00001f;
    };
    const Base::Vector2 lotSize{static_cast<float>(width), static_cast<float>(height)};
    std::optional<GroundTile> best;
    float bestDepth = -std::numeric_limits<float>::infinity();
    for (int index = width * height - 1; index >= 0; index--) {
        const GroundTile tile{index % width, index / width};
        const auto centre = CameraPoint(scene.Camera(), {tile.X + 0.5f, tile.Y + 0.5f}, lotSize);
        const float depth = centre.X + centre.Y;
        if (depth <= bestDepth) continue;

        // A diagonal tile may have its halves at different heights.
        const auto start = static_cast<std::size_t>(index) * 6;
        const int split = diagonals ? (*diagonals)[static_cast<std::size_t>(index)] : 0;
        const int first = split == 32 ? 1 : 3;
        const float firstLift = split ? scene.FloorLift(tile.X, tile.Y, first) : 0.0f;
        const float secondLift = split ? scene.FloorLift(tile.X, tile.Y, first + 1) : 0.0f;
        bool hit;
        if (firstLift != secondLift) {
            const auto inHalf = [&](int half, Base::Vector2 p) {
                static constexpr int Corners[5][3] = {{0, 1, 2}, {0, 1, 2}, {3, 4, 5}, {0, 1, 4}, {1, 2, 4}};
                const auto& corners = Corners[half];
                return inside(start + static_cast<std::size_t>(corners[0]), start + static_cast<std::size_t>(corners[1]),
                              start + static_cast<std::size_t>(corners[2]), p);
            };
            const int raised = firstLift > secondLift ? first : first + 1;
            const int lowered = raised == first ? first + 1 : first;
            hit = inHalf(raised, point + Base::Vector2{0, std::max(firstLift, secondLift)}) ||
                  inHalf(lowered, point + Base::Vector2{0, std::min(firstLift, secondLift)});
        } else {
            hit = inside(start, start + 1, start + 2, point) || inside(start + 3, start + 4, start + 5, point);
        }
        if (hit) {
            best = tile;
            bestDepth = depth;
        }
    }
    return best;
}

}  // namespace SimsSDL
