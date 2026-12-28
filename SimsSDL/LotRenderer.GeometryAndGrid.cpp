// LotRenderer.GeometryAndGrid.cs: mesh and terrain buffers, the build grid, placement and ghosts. The wall, floor
// and foundation brushes are not ported.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <set>

#include "Base/FloatClass.hpp"
#include "Base/File.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/LotSurroundings.hpp"
#include "SimsSDL/LotRenderer.hpp"

namespace SimsSDL {

namespace {

constexpr float FloorBias = 0.0005f;  // SimsSimulation.SceneDepth

// MeshSurfaceKind(mesh) == SurfaceFlat (LotRenderer.SurfaceInfo.cs), and not a pool or water floor: such a floor
// is copied, nudged towards the camera, for depth-only passes.
bool IsBiasedFloor(const LotScene::Mesh& mesh) {
    if (mesh.Indicator == true || mesh.Roof || mesh.Unlit != true) return false;
    if (mesh.Floor && mesh.Floor->Pattern >= 65534) return false;
    if (mesh.FoundationSide && mesh.FoundationSide->size() == 3 && (*mesh.FoundationSide)[2] < 4) return false;
    if (mesh.FoundationTop) return true;
    const bool flatDepth = mesh.Raised != true && (!mesh.Floor || (mesh.Floor->Pattern != 65535 && mesh.Level.value_or(1) == 1));
    return mesh.Floor && !flatDepth;
}

AvatarVertex ToAvatarVertex(const LotScene::MeshVertex& v) {
    return {{v.X, v.Y, v.Z, 1.0f}, {v.U, v.V}, {}, {v.NX, v.NY, v.NZ, 0.0f}};
}

TerrainVertex Flat(Base::Vector2 position, Base::Vector4 color) { return {position, {}, color, {}}; }

// The floor bitmap with its magenta keyed out and the empty edges filled from the nearest pixel, so that the
// brush shows no seams (BleedFloorBitmap).
Base::Bytes BleedFloorBitmap(const SimsBitmap& bitmap) {
    Base::Bytes bytes = bitmap.Rgba();
    const int width = bitmap.Width(), height = bitmap.Height();
    for (std::size_t i = 0; i + 3 < bytes.size(); i += 4)
        if (bytes[i] == 255 && bytes[i + 1] == 0 && bytes[i + 2] == 255) bytes[i + 3] = 0;

    int firstOpaqueRow = -1, lastOpaqueRow = -1;
    for (int py = 0; py < height; py++) {
        const std::size_t rowStart = static_cast<std::size_t>(py) * static_cast<std::size_t>(width);
        int firstX = -1, lastX = -1;
        for (int px = 0; px < width; px++) {
            if (bytes[(rowStart + static_cast<std::size_t>(px)) * 4 + 3] == 0) continue;
            if (firstX < 0) firstX = px;
            lastX = px;
        }
        if (firstX < 0) continue;
        if (firstOpaqueRow < 0) firstOpaqueRow = py;
        lastOpaqueRow = py;

        const auto fill = [&](int from, int to, int source) {
            const std::size_t at = (rowStart + static_cast<std::size_t>(source)) * 4;
            for (int px = from; px < to; px++) {
                const std::size_t dst = (rowStart + static_cast<std::size_t>(px)) * 4;
                bytes[dst] = bytes[at];
                bytes[dst + 1] = bytes[at + 1];
                bytes[dst + 2] = bytes[at + 2];
                bytes[dst + 3] = 255;
            }
        };
        fill(0, firstX, firstX);
        fill(lastX + 1, width, lastX);
    }
    const std::size_t rowBytes = static_cast<std::size_t>(width) * 4;
    if (firstOpaqueRow > 0)
        for (int py = 0; py < firstOpaqueRow; py++)
            std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(firstOpaqueRow) * rowBytes),
                        rowBytes, bytes.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(py) * rowBytes));
    if (lastOpaqueRow >= 0 && lastOpaqueRow < height - 1)
        for (int py = lastOpaqueRow + 1; py < height; py++)
            std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(lastOpaqueRow) * rowBytes),
                        rowBytes, bytes.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(py) * rowBytes));
    return SpritePixels::PremultipliedSRGB(bytes);
}

void AppendEdgeQuad(std::vector<TerrainVertex>& vertices, Base::Vector2 a, Base::Vector2 b, float halfWidth,
                    Base::Vector4 color) {
    const Base::Vector2 delta = b - a;
    const float lenSq = delta.X * delta.X + delta.Y * delta.Y;
    if (lenSq < 1e-4f) return;
    const float invLen = halfWidth / std::sqrt(lenSq);
    const Base::Vector2 n{-delta.Y * invLen, delta.X * invLen};
    const Base::Vector2 a0 = a - n, a1 = a + n, b0 = b - n, b1 = b + n;
    for (const auto& point : {a0, b0, b1, b1, a1, a0}) vertices.push_back(Flat(point, color));
}

struct Diamond {
    Base::Vector2 Top, Right, Bottom, Left;
    Base::Vector2 Centre() const { return (Top + Right + Bottom + Left) * 0.25f; }
};

void AppendDiamondOutline(std::vector<TerrainVertex>& vertices, const Diamond& d, float insetRatio,
                          Base::Vector4 color) {
    const Base::Vector2 center = d.Centre();
    const auto inset = [&](Base::Vector2 p) { return p + (center - p) * insetRatio; };
    const Base::Vector2 top = inset(d.Top), right = inset(d.Right), bottom = inset(d.Bottom), left = inset(d.Left);
    const auto quad = [&](Base::Vector2 o0, Base::Vector2 o1, Base::Vector2 i1, Base::Vector2 i0) {
        for (const auto& point : {o0, o1, i1, i1, i0, o0}) vertices.push_back(Flat(point, color));
    };
    quad(d.Top, d.Right, right, top);
    quad(d.Right, d.Bottom, bottom, right);
    quad(d.Bottom, d.Left, left, bottom);
    quad(d.Left, d.Top, top, left);
}

void AppendUnplaceableSymbol(std::vector<TerrainVertex>& vertices, const Diamond& d, Base::Vector4 color) {
    const Base::Vector2 center = d.Centre();
    constexpr int segments = 16;
    constexpr float outerRadius = 12.5f, innerRadius = 9.5f;
    constexpr float pi = 3.14159265f;
    for (int i = 0; i < segments; i++) {
        const float a0 = i * (pi * 2.0f / segments), a1 = (i + 1) * (pi * 2.0f / segments);
        const Base::Vector2 d0{std::cos(a0), std::sin(a0)}, d1{std::cos(a1), std::sin(a1)};
        const Base::Vector2 o0 = center + d0 * outerRadius, o1 = center + d1 * outerRadius;
        const Base::Vector2 i0 = center + d0 * innerRadius, i1 = center + d1 * innerRadius;
        for (const auto& point : {o0, o1, i1, i1, i0, o0}) vertices.push_back(Flat(point, color));
    }
    const float slash = innerRadius * 0.78f;
    AppendEdgeQuad(vertices, center + Base::Vector2{-slash, -slash}, center + Base::Vector2{slash, slash}, 1.6f, color);
}

}  // namespace

// The depth of each terrain vertex, from the tile corner it sits on.
std::optional<std::vector<float>> TerrainDepth(const LotScene& scene) {
    if (!scene.LotWidth || !scene.LotHeight || !scene.HasTerrain()) return std::nullopt;
    const int width = *scene.LotWidth, height = *scene.LotHeight;
    const auto count = scene.TerrainCount();
    if (count != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 6) return std::nullopt;

    const int orientation = (scene.CameraOrientation.value_or(0) % 4 + 4) % 4;
    const auto cameraSum = [&](int x, int y) {
        switch (orientation) {
            case 0: return x + y;
            case 1: return height - y + x;
            case 2: return width - x + height - y;
            default: return y + width - x;
        }
    };
    constexpr std::array<std::pair<int, int>, 6> corners{{{0, 0}, {1, 0}, {1, 1}, {1, 1}, {0, 1}, {0, 0}}};
    std::vector<float> depths(count);
    for (std::size_t index = 0; index < count; index++) {
        const int tile = static_cast<int>(index / 6);
        const auto [dx, dy] = corners[index % 6];
        const auto sum = static_cast<float>(cameraSum(tile % width + dx, tile / width + dy));
        depths[index] = std::min(0.999f, std::max(0.001f, 0.62f - 0.003f * sum));
    }
    return depths;
}

// Every mesh shares one buffer; an empty slot stands for a mesh with no vertices.
std::vector<std::optional<LotRenderer::MeshSlice>> LotRenderer::MakeCombinedMeshes(
    const LotScene::MeshList& meshes, std::optional<FloorDepthSlice>* floorDepth) {
    if (floorDepth) floorDepth->reset();
    std::vector<std::optional<MeshSlice>> slices(meshes.size());
    // The meshes share vertex buffers of a bounded size (a larger mesh has one to itself): one for all of them is larger
    // than a fragmented 32 MB heap can give.
    constexpr std::size_t Shared = 2048;
    std::vector<Stored<AvatarVertex>::Type> combined, floors;
    combined.reserve(Shared);
    std::size_t floorCount = 0, begin = 0;
    for (const auto& mesh : meshes)
        if (IsBiasedFloor(mesh)) floorCount += mesh.Vertices.size();
    floors.reserve(floorCount);
    int floorTexture = 0;
    const auto flush = [&](std::size_t end) {
        const auto buffer = GPU.MakeStorageBuffer(combined);
        std::uint32_t first = 0;
        for (; buffer && begin < end; begin++) {
            const auto size = static_cast<std::uint32_t>(meshes[begin].Vertices.size());
            if (size != 0) slices[begin] = MeshSlice{buffer, first, size};
            first += size;
        }
        begin = end;
        combined.clear();
    };
    for (std::size_t i = 0; i < meshes.size(); i++) {
        const auto& vertices = meshes[i].Vertices;
        if (!combined.empty() && combined.size() + vertices.size() > Shared) flush(i);
        const bool biased = IsBiasedFloor(meshes[i]);
        for (const auto& v : vertices) {
            auto vertex = ToAvatarVertex(v);
            combined.push_back(GPUContext::Kept(vertex));
            if (!biased) continue;
            vertex.Position.Z -= FloorBias;
            vertex.Uv = {0.5f, 0.5f};
            floors.push_back(GPUContext::Kept(vertex));
        }
        if (biased && !vertices.empty()) floorTexture = meshes[i].Texture;
    }
    flush(meshes.size());
    if (floorDepth && !floors.empty()) {
        const auto count = static_cast<std::uint32_t>(floors.size());
        if (const auto buffer = GPU.MakeStorageBuffer(floors)) *floorDepth = FloorDepthSlice{{buffer, 0, count}, floorTexture};
    }
    return slices;
}

namespace {

Stored<TerrainVertex>::Type KeptGround(const LotScene::TerrainVertex& vertex, float depth) {
    const auto unit = [](std::uint8_t component) { return component / 255.0f; };
    const Base::Vector4 light{unit(vertex.R), unit(vertex.G), unit(vertex.B), 1.0f};
    const Base::Vector4 dark =
        vertex.DR ? Base::Vector4{unit(*vertex.DR), unit(vertex.DG.value_or(0)), unit(vertex.DB.value_or(0)), 1.0f}
                  : Base::Vector4{light.X * 0.2f, light.Y * 0.45f, light.Z * 0.15f, 1.0f};
    return GPUContext::Kept(TerrainVertex{{vertex.X, vertex.Y}, {unit(vertex.Grass.value_or(0)), depth}, light, dark});
}

}  // namespace

GPUBufferPtr LotRenderer::MakeLotTerrain(bool skipOuterSkirtRing, GPUBufferPtr reuse) {
    const std::size_t count = scene_->TerrainCount();
    const auto depths = TerrainDepth(*scene_);
    const auto vertexAt = [this](std::size_t i) { return scene_->TerrainAt(i); };
#ifndef _EE
    static_cast<void>(reuse);
    return MakeTerrain(count, vertexAt, depths, skipOuterSkirtRing, nullptr);
#else
    // The PS2 keeps each grid point once and draws by index. A lot's ground has the same corners at every rebuild, so it
    // is written over the last one where it is.
    const int lotW = scene_->LotWidth.value_or(0), lotH = scene_->LotHeight.value_or(0);
    if (count == 0) return nullptr;
    if (!depths) return MakeTerrain(count, vertexAt, depths, skipOuterSkirtRing, nullptr);
    const bool skipRing = skipOuterSkirtRing && lotW > 2 && lotH > 2;
    // The tiles the surroundings draw stay in as empty triangles, all on a point of their own.
    const auto skipped = [&](std::size_t corner) {
        const int tile = static_cast<int>(corner / 6);
        const int tx = tile % lotW, ty = tile / lotW;
        return skipRing && (tx == 0 || ty == 0 || tx == lotW - 1 || ty == lotH - 1);
    };
    std::vector<std::uint16_t> indices;
    if (reuse && reuse.use_count() == 1) indices = std::move(reuse->Indices);
    indices.resize(count);

    // First which corners are one point. Depth does not matter in a tile whose corners are all one vertex: it has no area.
    std::size_t points = skipRing ? 1 : 0;
    bool flat = false;
    // The vertices of the tiles that can be looked back at, so that each is worked out once.
    std::vector<LotScene::TerrainVertex> recent((static_cast<std::size_t>(lotW) + 2) * 6);
    const auto vertexOf = [&](std::size_t corner) -> LotScene::TerrainVertex& { return recent[corner % recent.size()]; };
    for (std::size_t corner = 0; corner < count; corner++) {
        if (corner % 6 == 0) {
            flat = true;
            for (std::size_t i = 0; i < 6; i++) {
                vertexOf(corner + i) = vertexAt(corner + i);
                flat = flat && vertexOf(corner + i) == vertexOf(corner);
            }
        }
        if (skipped(corner)) {
            indices[corner] = 0;
            continue;
        }
        const auto& vertex = vertexOf(corner);
        const bool shared = Base::EarlierTileCorners(corner, static_cast<std::size_t>(lotW), [&](std::size_t earlier) {
            const bool ownTile = earlier / 6 == corner / 6;
            if (skipped(earlier) || ((*depths)[earlier] != (*depths)[corner] && !(flat && ownTile)) ||
                !(vertexOf(earlier) == vertex))
                return false;
            indices[corner] = indices[earlier];
            return true;
        });
        if (!shared) indices[corner] = static_cast<std::uint16_t>(points++);
    }

    auto buffer = GPU.MakeIndexedTerrainInPlace(static_cast<int>(count), points, std::move(reuse));
    buffer->Indices = std::move(indices);
    auto* into = reinterpret_cast<Stored<TerrainVertex>::Type*>(buffer->Cpu.data());
    std::size_t next = 0;
    if (skipRing) into[next++] = {};
    for (std::size_t corner = 0; corner < count; corner++)
        if (!skipped(corner) && buffer->Indices[corner] == next)
            into[next++] = KeptGround(vertexAt(corner), (*depths)[corner]);
    if (std::getenv("SIMS_MEM_TRACE")) std::fprintf(stderr, "MEMMARK ground: %zu corners, %zu points\n", count, points);
    return buffer;
#endif
}

GPUBufferPtr LotRenderer::MakeTerrain(std::size_t count, const std::function<LotScene::TerrainVertex(std::size_t)>& vertexAt,
                                      const std::optional<std::vector<float>>& depths, bool skipOuterSkirtRing,
                                      const std::deque<std::uint32_t>* indices, GPUBufferPtr reuse) {
    if (count == 0) return nullptr;
    const int lotW = scene_->LotWidth.value_or(0), lotH = scene_->LotHeight.value_or(0);
    const bool canSkipRing = skipOuterSkirtRing && lotW > 2 && lotH > 2 &&
                             count == static_cast<std::size_t>(lotW) * static_cast<std::size_t>(lotH) * 6;
    std::vector<Stored<TerrainVertex>::Type> buffer;
    // The PS2 keeps each point once and draws by index; elsewhere the corners are written out.
#ifdef _EE
    // Written where it is drawn from: a copy made on the way would be as large again. Only the surroundings come here
    // with indices, and they keep the whole ring.
    if (indices && count <= 0x10000) {
        auto kept = GPU.MakeIndexedTerrainInPlace(static_cast<int>(indices->size()), count, std::move(reuse));
        auto* into = reinterpret_cast<Stored<TerrainVertex>::Type*>(kept->Cpu.data());
        for (std::size_t i = 0; i < count; i++)
            into[i] = KeptGround(vertexAt(i), depths && i < depths->size() ? (*depths)[i] : 1.0f);
        kept->Indices.assign(indices->begin(), indices->end());
        return kept;
    }
#endif
    static_cast<void>(reuse);
    const std::size_t corners = indices ? indices->size() : count;
    buffer.reserve(corners);
    for (std::size_t corner = 0; corner < corners; corner++) {
        const std::size_t index = indices ? (*indices)[corner] : corner;
        if (canSkipRing) {
            const int tile = static_cast<int>(index / 6);
            const int tx = tile % lotW, ty = tile / lotW;
            if (tx == 0 || ty == 0 || tx == lotW - 1 || ty == lotH - 1) continue;
        }
        const float depth = depths && index < depths->size() ? (*depths)[index] : 1.0f;
        buffer.push_back(KeptGround(vertexAt(index), depth));
    }
    return GPU.MakeStorageBuffer(buffer);
}

void LotRenderer::UpdateSurroundings(Base::Vector2 canvas, SDL_GPUCommandBuffer* command) {
    if (!scene_) return;
    const float scale = std::max(0.01f, UIScale * std::min(Factor(zoom_), visualZoomFactor_));
    const int margin = static_cast<int>(std::ceil((canvas.X + canvas.Y) / (32.0f * scale))) + 8;
    if (margin <= surroundingsMargin_) return;

    const bool first = surroundingsMargin_ == 0;
    LotSurroundings surroundings(*scene_, margin);
    GPU.BatchingUploads(
        [&] {
            // The surroundings draw the lot's outermost ring themselves.
            if (first && !surroundings.Terrain.empty())
                terrainBuffer_ = MakeLotTerrain(true, std::move(terrainBuffer_));
            surroundingsTerrain_ = MakeTerrain(
                surroundings.Terrain.size(), [&](std::size_t i) { return surroundings.Terrain[i]; }, surroundings.Depths, false,
                &surroundings.Indices, std::move(surroundingsTerrain_));
            const auto slices = MakeCombinedMeshes(surroundings.Roads);
            surroundingsRoads_.clear();
            for (std::size_t i = 0; i < slices.size(); i++)
                if (slices[i]) surroundingsRoads_.emplace_back(std::move(surroundings.Roads[i]), *slices[i]);
        },
        command);
    surroundingsDecorations_ = std::move(surroundings.Decorations);
    surroundingsMargin_ = margin;
    surroundingsInputs_ = LotSurroundings::Inputs(*scene_);
    // Kept only where nothing but roads draws with the scene's textures.
    surroundingsKeepable_ = surroundingsDecorations_.empty() && !surroundings.ReadsSprites;
    surroundingsTextures_.clear();
    for (const auto& [mesh, slice] : surroundingsRoads_) {
        for (const int texture : {mesh.Texture, mesh.NearTexture.value_or(mesh.Texture),
                                  mesh.FarTexture.value_or(mesh.Texture)})
            if (texture >= 0 && texture < static_cast<int>(scene_->Textures.size()))
                surroundingsTextures_.emplace_back(texture, scene_->Textures[static_cast<std::size_t>(texture)].File);
        if (mesh.FloorShadow || mesh.FloorShadowNear || mesh.FloorShadowFar) surroundingsKeepable_ = false;
    }
}

std::pair<GPUBufferPtr, GPUTexturePtr> LotRenderer::DepthResetQuad() {
    if (!depthResetBuffer_) {
        std::vector<AvatarVertex> vertices;
        for (const auto corner : {Base::Vector2{0, 0}, Base::Vector2{1, 0}, Base::Vector2{0, 1}, Base::Vector2{0, 1},
                                  Base::Vector2{1, 0}, Base::Vector2{1, 1}})
            vertices.push_back({{corner.X, corner.Y, 1.0f, 1.0f}, {}, {}, {}});
        depthResetBuffer_ = GPU.MakeStorageBuffer(vertices);
    }
    if (!depthResetTexture_) {
        const Base::Bytes white{255, 255, 255, 255};
        depthResetTexture_ = GPU.UploadTextures({{1, 1, false, &white}}).front();
    }
    return {depthResetBuffer_, depthResetTexture_};
}

// --- the Sim picture of the family creation screen --------------------------------------------------------------------

void LotRenderer::UpdateAppearancePreview(const HouseholdAppearancePreview& preview, const std::vector<Base::Bytes>& pixels,
                                          int key) {
    preview.Validate();
    if (pixels.size() != preview.Textures.size())
        throw ContentError("Household preview texture data does not match its manifest");

    std::vector<Base::Bytes> prepared;
    std::vector<GPUContext::Image> images;
    prepared.reserve(preview.Textures.size());
    for (std::size_t i = 0; i < preview.Textures.size(); i++) {
        const auto& metadata = preview.Textures[i];
#ifdef _EE
        if (metadata.Encoding == "gsi") {  // the "pixels" are the picture as the GS draws it
            GPUContext::Image image{metadata.Width, metadata.Height};
            image.Native = std::make_shared<const Base::Bytes>(pixels[i]);
            images.push_back(std::move(image));
            continue;
        }
#endif
        prepared.push_back(SpritePixels::PremultipliedSRGB(pixels[i]));
        images.push_back({metadata.Width, metadata.Height, false, &prepared.back()});
    }
    std::vector<GPUTexturePtr> uploaded;
    GPU.BatchingUploads([&] { uploaded = GPU.UploadTextures(images, std::vector<bool>(images.size(), true)); });

    float minX = std::numeric_limits<float>::infinity(), maxX = -std::numeric_limits<float>::infinity();
    float minY = minX, maxY = maxX;
    bool hasVertex = false;
    PreviewMeshes result;
    for (const auto& mesh : preview.Meshes) {
        result.Textures.push_back(uploaded[static_cast<std::size_t>(mesh.Texture)]);
        result.VertexCounts.push_back(static_cast<int>(mesh.Vertices.size()));
        for (const auto& v : mesh.Vertices) {
            hasVertex = true;
            if (v.X < minX) minX = v.X;
            if (v.X > maxX) maxX = v.X;
            if (v.Y < minY) minY = v.Y;
            if (v.Y > maxY) maxY = v.Y;
        }
    }
    result.Bounds = hasVertex ? CGRect{minX, minY, maxX - minX, maxY - minY} : CGRect{0, 0, 1, 1};
    float maxTurntableSpan = 0;
    GPU.BatchingUploads([&] {
        result.Buffers =
            MakeMeshes(preview.Meshes, preview.PreviewScale, preview.MaxProjectedY, preview.CenterV, maxTurntableSpan);
    });
    result.MaxTurntableSpan = std::max(static_cast<float>(result.Bounds.Width), maxTurntableSpan);
    previews_[key] = std::move(result);
}

void LotRenderer::ClearAppearancePreview(std::optional<int> key) {
    if (key)
        previews_.erase(*key);
    else
        previews_.clear();
}

std::vector<GPUBufferPtr> LotRenderer::MakeMeshes(const LotScene::MeshList& meshes, float previewScale,
                                                  float maxProjectedY, float centerV, float& maxTurntableSpan) {
    const bool hasTurntableBasis = previewScale > 0.0f && Base::IsFinite(previewScale) && Base::IsFinite(maxProjectedY) &&
                                   Base::IsFinite(centerV);
    float maxRadius = 0.0f;
    std::vector<GPUBufferPtr> result;
    result.reserve(meshes.size());
    for (const auto& mesh : meshes) {
        std::vector<AvatarVertex> vertices(mesh.Vertices.size());
        for (std::size_t i = 0; i < mesh.Vertices.size(); i++) {
            const auto& v = mesh.Vertices[i];
            Base::Vector2 padding;
            if (hasTurntableBasis) {
                const float pointY = maxProjectedY - (0.97f - v.Y) / previewScale;
                const float vCoord = (((0.62f - v.Z) / 0.003f) + 0.0204124145f * (pointY - 158.0f)) / 1.32659863f;
                const float sv = 32.0f * previewScale * (vCoord - centerV);
                const float su = v.X - 0.5f;
                const float radius = std::sqrt(su * su + sv * sv);
                if (radius > maxRadius) maxRadius = radius;
                padding = {sv, previewScale};
            }
            vertices[i] = {{v.X, v.Y, v.Z, 1.0f}, {v.U, v.V}, padding, {v.NX, v.NY, v.NZ, 0.0f}};
        }
        result.push_back(GPU.MakeStorageBuffer(vertices));
    }
    maxTurntableSpan = maxRadius * 2.0f;
    return result;
}

// --- placement and ghosts ----------------------------------------------------------------------------------------

void LotRenderer::SetGhost(Ghost& ghost, std::optional<PlacementPreview::GhostData> data) {
    if (!data) {
        ghost = {};
        return;
    }
    const auto& textures = data->Scene.Textures;
    std::vector<std::string> keys;
    keys.reserve(textures.size());
    for (const auto& texture : textures) keys.push_back(texture.File);
    if (keys != ghost.Keys || ghost.Textures.size() != textures.size()) {
        const auto pixels = LotScene::ReadPixels(textures, sceneRoot_);
        std::vector<Base::Bytes> prepared;
        std::vector<GPUContext::Image> images;
        prepared.reserve(textures.size());
        for (std::size_t i = 0; i < textures.size(); i++) {
            const auto& texture = textures[i];
#ifdef _EE
            if (texture.Encoding == "gsi") {
                GPUContext::Image image{texture.Width, texture.Height};
                image.Native = std::make_shared<const Base::Bytes>(pixels[i]);
                images.push_back(std::move(image));
                continue;
            }
#endif
            prepared.push_back(texture.IsDepth() ? pixels[i]
                                                 : SpritePixels::PremultipliedSRGB(pixels[i], false, false, true,
                                                                                   texture.Width, texture.Height));
            images.push_back({texture.Width, texture.Height, texture.IsDepth(), &prepared.back()});
        }
        std::vector<GPUTexturePtr> uploaded;
        if (!images.empty()) GPU.BatchingUploads([&] { uploaded = GPU.UploadTextures(images); });
        ghost.Textures = std::move(uploaded);
        ghost.Keys = std::move(keys);
    }
    ghost.Data = std::move(data);
}

void LotRenderer::SetBrushVertices(std::vector<TerrainVertex> vertices) {
    placementBuffer_ = nullptr;
    upperPlacementBuffer_ = nullptr;
    placementGhost_ = {};
    floorBrushBuffer_ = nullptr;
    if (!vertices.empty()) GPU.BatchingUploads([&] { placementBuffer_ = GPU.MakeStorageBuffer(vertices); });
}

void LotRenderer::UpdateWallBrush(const std::optional<WallBrushSelection>& line) {
    if (!line || !scene_) return SetBrushVertices({});
    const Base::Vector4 color = line->Deleting() ? Base::Vector4{0.35f, 0.12f, 0.02f, 0.4f}
                                                 : Base::Vector4{0.06f, 0.12f, 0.32f, 0.4f};
    std::vector<TerrainVertex> vertices;
    for (const auto& point : line->Geometry(*scene_)) vertices.push_back(Flat({point.X, point.Y}, color));
    SetBrushVertices(std::move(vertices));
}

void LotRenderer::UpdateFloorBrush(const std::optional<FloorBrushSelection>& rectangle, bool deleting,
                                   const std::optional<std::string>& textureFile) {
    if (!rectangle || !scene_) return SetBrushVertices({});
    if (!deleting && !rectangle->Water() && textureFile) {
        const std::filesystem::path file(*textureFile);
        const auto path = std::filesystem::path(sceneRoot_) / file;
        if (!textureFile->empty() && file.filename() == file && std::filesystem::exists(path)) {
            const auto textured = rectangle->TexturedGeometry(*scene_);
            SetBrushVertices({});
            if (textured.empty()) return;
            std::vector<AvatarVertex> vertices;
            for (const auto& item : textured)
                vertices.push_back({{item.Vertex.X, item.Vertex.Y, 1.0f, 1.0f}, item.UV, {}, {0.0f, 1.0f, 0.0f, 0.0f}});
            const auto key = path.string();
            GPU.BatchingUploads([&] {
                if (key != floorBrushTextureKey_ || !floorBrushTexture_) {
                    const SimsBitmap bitmap(Base::ReadAllBytes(key));
                    const Base::Bytes pixels = BleedFloorBitmap(bitmap);
                    floorBrushTexture_ = GPU.UploadTextures({{bitmap.Width(), bitmap.Height(), false, &pixels}}).front();
                    floorBrushTextureKey_ = key;
                }
                floorBrushBuffer_ = GPU.MakeStorageBuffer(vertices);
            });
            return;
        }
    }
    const Base::Vector4 color = deleting ? Base::Vector4{0.35f, 0.12f, 0.02f, 0.4f}
                                         : Base::Vector4{0.06f, 0.12f, 0.32f, 0.4f};
    std::vector<TerrainVertex> vertices;
    for (const auto& point : rectangle->Geometry(*scene_)) vertices.push_back(Flat({point.X, point.Y}, color));
    SetBrushVertices(std::move(vertices));
}

void LotRenderer::UpdateFoundationBrush(const FloorBrushRectangle& rectangle, float lift, bool refused) {
    if (!scene_) return SetBrushVertices({});
    const auto block = FoundationBrush::Block(*scene_, rectangle, lift);
    std::vector<TerrainVertex> vertices;
    for (const auto& item : block) {
        const float shade = item.Face == FoundationBrush::Face::Top ? 1.0f
                            : item.Face == FoundationBrush::Face::Left ? 0.72f : 0.5f;
        const Base::Vector3 tone = (refused ? Base::Vector3{0.42f, 0.08f, 0.03f} : Base::Vector3{0.07f, 0.15f, 0.40f}) * shade;
        vertices.push_back(Flat(item.Point, {tone.X, tone.Y, tone.Z, 0.34f}));
    }
    SetBrushVertices(std::move(vertices));
}

void LotRenderer::UpdateFoundationSideBrush(const std::optional<FoundationSide>& side, bool deleting) {
    if (!side || !scene_) {
        if (foundationSideBrush_) {
            foundationSideBrush_.reset();
            SetBrushVertices({});
        }
        return;
    }
    const std::tuple key{side->X, side->Y, side->Side, deleting, sceneRevision_};
    if (foundationSideBrush_ == key) return;
    const bool steps = side->Side >= SimsEngine::World::LotFoundation::StepsSide;
    const Base::Vector4 wash = deleting ? Base::Vector4{0.42f, 0.08f, 0.03f, 0.4f} : Base::Vector4{0.07f, 0.15f, 0.40f, 0.4f};
    std::vector<TerrainVertex> vertices;
    if (scene_->Meshes)
        for (const auto& mesh : *scene_->Meshes) {
            if (!mesh.FoundationSide || mesh.FoundationSide->size() != 3) continue;
            const int x = (*mesh.FoundationSide)[0], y = (*mesh.FoundationSide)[1], edge = (*mesh.FoundationSide)[2];
            if (x != side->X || y != side->Y ||
                (steps ? edge < SimsEngine::World::LotFoundation::StepsSide : edge != side->Side))
                continue;
            for (const auto& vertex : mesh.Vertices) vertices.push_back(Flat({vertex.X, vertex.Y}, wash));
        }
    SetBrushVertices(std::move(vertices));
    foundationSideBrush_ = key;
}

void LotRenderer::UpdatePlacement(const PlacementPreview* preview) {
    placementIsValid_.reset();
    placementBuffer_ = nullptr;
    upperPlacementBuffer_ = nullptr;
    floorBrushBuffer_ = nullptr;
    if (!preview || !scene_) {
        placementGhost_ = {};
        return;
    }

    const auto diamonds = preview->TileDiamonds(*scene_);
    placementIsValid_ = preview->Valid;
    std::vector<TerrainVertex> lower, upper;
    const Base::Vector4 yellow{1.0f, 1.0f, 0.0f, 1.0f}, red{1.0f, 0.0f, 0.0f, 1.0f};
    const int selectedLevel = scene_->SelectedLevel();
    for (const auto& tile : diamonds) {
        auto& target = LotScene::Elevation(tile.Level) > LotScene::Elevation(selectedLevel) ? upper : lower;
        const Diamond diamond{tile.Top, tile.Right, tile.Bottom, tile.Left};
        AppendDiamondOutline(target, diamond, 0.14f, yellow);
        if (!preview->Valid) AppendUnplaceableSymbol(target, diamond, red);
    }
    GPU.BatchingUploads([&] {
        placementBuffer_ = GPU.MakeStorageBuffer(lower);
        upperPlacementBuffer_ = GPU.MakeStorageBuffer(upper);
    });
    SetGhost(placementGhost_, preview->Ghost);
}

void LotRenderer::UpdateBuildCursor(std::optional<PlacementPreview::GhostData> ghost) {
    if (ghost) ghost->Validate();
    SetGhost(buildCursor_, std::move(ghost));
}

void LotRenderer::UpdateWallPaintPreview(std::optional<PlacementPreview::GhostData> ghost) {
    wallPaintByWall_.clear();
    if (ghost) ghost->Validate(true);
    SetGhost(wallPaint_, std::move(ghost));
    if (!wallPaint_.Data) return;
    const auto& sprites = wallPaint_.Data->Scene.Sprites;
    for (std::size_t i = 0; i < sprites.size(); i++)
        if (sprites[i].Wall) wallPaintByWall_.try_emplace(KeyOf(*sprites[i].Wall), i);
}

// --- the build grid ----------------------------------------------------------------------------------------------

void LotRenderer::SetBuildableAreas(std::optional<BuildableArea> level1, std::optional<BuildableArea> level2) {
    if (buildableLevel1_ == level1 && buildableLevel2_ == level2) return;
    buildableLevel1_ = std::move(level1);
    buildableLevel2_ = std::move(level2);
    buildGridDirty_ = true;
}

void LotRenderer::RebuildBuildGridBuffers(SDL_GPUCommandBuffer* command) {
    buildGridDirty_ = false;
    buildGridLevel1_ = nullptr;
    buildGridLevel2_ = nullptr;
    buildGridFoundation_ = nullptr;
    if (!scene_ || !scene_->LotWidth || !scene_->LotHeight || !scene_->HasTerrain()) return;
    const LotScene& scene = *scene_;
    const int width = *scene.LotWidth, height = *scene.LotHeight;
    if (scene.TerrainCount() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 6) return;

    const int heightStride = width + 1;
    const auto* heights =
        scene.TerrainHeights &&
                scene.TerrainHeights->size() == static_cast<std::size_t>(heightStride) * static_cast<std::size_t>(height + 1)
            ? &*scene.TerrainHeights
            : nullptr;
    const auto corners = [&](int x, int y, float raised) {
        const auto start = static_cast<std::size_t>(y * width + x) * 6;
        const auto at = [&](std::size_t i) {
            const auto vertex = scene.TerrainAt(start + i);
            return Base::Vector2{vertex.X, vertex.Y - raised};
        };
        return Diamond{at(0), at(1), at(2), at(4)};
    };
    const auto flatTile = [](const Diamond& d) {
        return Base::DistanceSquared(d.Top, d.Bottom) <= 1.0f;
    };

    // The original terrain grid dots black every 2nd pixel on flat tiles and every 4th on slopes.
    const Base::Vector4 flatGridColor{0.0f, 0.0f, 0.0f, 0.5f}, slopedGridColor{0.0f, 0.0f, 0.0f, 0.25f};
    constexpr float gridHalfWidth = 0.45f;
    const auto& area = buildableLevel1_;

    std::vector<TerrainVertex> level1;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            if (area && !area->Contains(x, y)) continue;
            const Diamond d = corners(x, y, 0.0f);
            if (flatTile(d)) continue;
            bool flat = true;
            if (heights) {
                const auto at = [&](int cx, int cy) { return (*heights)[static_cast<std::size_t>(cy * heightStride + cx)]; };
                const int h00 = at(x, y);
                flat = at(x + 1, y) == h00 && at(x, y + 1) == h00 && at(x + 1, y + 1) == h00;
            }
            const Base::Vector4 color = flat ? flatGridColor : slopedGridColor;
            AppendEdgeQuad(level1, d.Top, d.Left, gridHalfWidth, color);
            AppendEdgeQuad(level1, d.Top, d.Right, gridHalfWidth, color);
            const bool closeRight = area ? !area->Contains(x + 1, y) : x == width - 1;
            const bool closeBottom = area ? !area->Contains(x, y + 1) : y == height - 1;
            if (closeRight) AppendEdgeQuad(level1, d.Right, d.Bottom, gridHalfWidth, color);
            if (closeBottom) AppendEdgeQuad(level1, d.Left, d.Bottom, gridHalfWidth, color);
        }
    }

    // The top of a foundation that has no floor on it.
    std::vector<TerrainVertex> slab;
    if (scene.Meshes) {
        std::set<std::pair<int, int>> bare, floored;
        for (const auto& mesh : *scene.Meshes) {
            const auto& top = mesh.FoundationTop;
            if (top && top->size() == 3 && (*top)[2] == 0 && (*top)[0] >= 0 && (*top)[0] < width && (*top)[1] >= 0 &&
                (*top)[1] < height)
                bare.emplace((*top)[0], (*top)[1]);
            else if (mesh.Floor && mesh.Floor->Level.value_or(1) == 1)
                floored.emplace(mesh.Floor->X, mesh.Floor->Y);
        }
        for (const auto& tile : floored) bare.erase(tile);
        for (const auto& [x, y] : bare) {
            if (area && !area->Contains(x, y)) continue;
            const Diamond d = corners(x, y, 0.0f);
            AppendEdgeQuad(slab, d.Top, d.Left, gridHalfWidth, flatGridColor);
            AppendEdgeQuad(slab, d.Top, d.Right, gridHalfWidth, flatGridColor);
            if (!bare.count({x + 1, y})) AppendEdgeQuad(slab, d.Right, d.Bottom, gridHalfWidth, flatGridColor);
            if (!bare.count({x, y + 1})) AppendEdgeQuad(slab, d.Left, d.Bottom, gridHalfWidth, flatGridColor);
        }
    }

    std::vector<TerrainVertex> upperGrid;
    const int selectedLevel = scene.SelectedLevel();
    if (selectedLevel >= 2 && buildableLevel2_) {
        std::set<std::pair<int, int>> floorUpper;
        if (scene.Meshes)
            for (const auto& mesh : *scene.Meshes)
                if (mesh.Floor && mesh.Floor->Level.value_or(1) == selectedLevel)
                    floorUpper.emplace(mesh.Floor->X, mesh.Floor->Y);

        // The original empty upper tile: white top edges, black bottom edges, a faint fill.
        const Base::Vector4 fill{0.0f, 0.0f, 0.0f, 0.125f}, white{1.0f, 1.0f, 1.0f, 1.0f}, black{0.0f, 0.0f, 0.0f, 1.0f};
        const float lift = LotScene::Elevation(selectedLevel) * PlacementPreview::StoryLiftPerLevel;
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                if (!buildableLevel2_->Contains(x, y) || floorUpper.count({x, y})) continue;
                const auto index = static_cast<std::size_t>(y * width + x);
                const float raised =
                    lift + (scene.OverhangLift && index < scene.OverhangLift->size() ? (*scene.OverhangLift)[index] : 0.0f);
                const Diamond d = corners(x, y, raised);
                if (flatTile(d)) continue;
                for (const auto& point : {d.Top, d.Right, d.Bottom, d.Bottom, d.Left, d.Top})
                    upperGrid.push_back(Flat(point, fill));
                AppendEdgeQuad(upperGrid, d.Top, d.Left, gridHalfWidth, white);
                AppendEdgeQuad(upperGrid, d.Top, d.Right, gridHalfWidth, white);
                AppendEdgeQuad(upperGrid, d.Right, d.Bottom, gridHalfWidth, black);
                AppendEdgeQuad(upperGrid, d.Left, d.Bottom, gridHalfWidth, black);
            }
        }
    }

    GPU.BatchingUploads(
        [&] {
            buildGridLevel1_ = GPU.MakeStorageBuffer(level1);
            buildGridFoundation_ = GPU.MakeStorageBuffer(slab);
            buildGridLevel2_ = GPU.MakeStorageBuffer(upperGrid);
        },
        command);
}

}  // namespace SimsSDL
