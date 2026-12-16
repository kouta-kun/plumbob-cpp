// LotRenderer.GeometryAndGrid.cs: mesh and terrain buffers. Grids, ghosts and zooming come later.
#include <array>
#include <cmath>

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

}  // namespace

// The depth of each terrain vertex, from the tile corner it sits on.
std::optional<std::vector<float>> TerrainDepth(const LotScene& scene) {
    if (!scene.LotWidth || !scene.LotHeight || !scene.TerrainVertices) return std::nullopt;
    const int width = *scene.LotWidth, height = *scene.LotHeight;
    const auto count = scene.TerrainVertices->size();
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
    const std::vector<LotScene::Mesh>& meshes, std::optional<FloorDepthSlice>* floorDepth) {
    if (floorDepth) floorDepth->reset();
    std::vector<std::optional<MeshSlice>> slices(meshes.size());
    std::vector<AvatarVertex> combined, floors;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges(meshes.size());
    int floorTexture = 0;
    for (std::size_t i = 0; i < meshes.size(); i++) {
        const auto& vertices = meshes[i].Vertices;
        ranges[i] = {static_cast<std::uint32_t>(combined.size()), static_cast<std::uint32_t>(vertices.size())};
        const bool biased = IsBiasedFloor(meshes[i]);
        for (const auto& v : vertices) {
            combined.push_back(ToAvatarVertex(v));
            if (!biased) continue;
            auto lowered = combined.back();
            lowered.Position.Z -= FloorBias;
            lowered.Uv = {0.5f, 0.5f};
            floors.push_back(lowered);
        }
        if (biased && !vertices.empty()) floorTexture = meshes[i].Texture;
    }
    const auto total = static_cast<std::uint32_t>(combined.size());
    combined.insert(combined.end(), floors.begin(), floors.end());
    const auto buffer = GPU.MakeStorageBuffer(combined);
    if (!buffer) return slices;
    if (floorDepth && !floors.empty())
        *floorDepth = FloorDepthSlice{{buffer, total, static_cast<std::uint32_t>(floors.size())}, floorTexture};
    for (std::size_t i = 0; i < meshes.size(); i++)
        if (ranges[i].second != 0) slices[i] = MeshSlice{buffer, ranges[i].first, ranges[i].second};
    return slices;
}

GPUBufferPtr LotRenderer::MakeTerrain(const std::vector<LotScene::TerrainVertex>& vertices,
                                      const std::optional<std::vector<float>>& depths, bool skipOuterSkirtRing) {
    if (vertices.empty()) return nullptr;
    const auto unit = [](std::uint8_t component) { return component / 255.0f; };
    const int lotW = scene_->LotWidth.value_or(0), lotH = scene_->LotHeight.value_or(0);
    const bool canSkipRing = skipOuterSkirtRing && lotW > 2 && lotH > 2 &&
                             vertices.size() == static_cast<std::size_t>(lotW) * static_cast<std::size_t>(lotH) * 6;
    std::vector<TerrainVertex> buffer;
    buffer.reserve(vertices.size());
    for (std::size_t index = 0; index < vertices.size(); index++) {
        if (canSkipRing) {
            const int tile = static_cast<int>(index / 6);
            const int tx = tile % lotW, ty = tile / lotW;
            if (tx == 0 || ty == 0 || tx == lotW - 1 || ty == lotH - 1) continue;
        }
        const auto& vertex = vertices[index];
        const Base::Vector4 light{unit(vertex.R), unit(vertex.G), unit(vertex.B), 1.0f};
        const Base::Vector4 dark =
            vertex.DR ? Base::Vector4{unit(*vertex.DR), unit(vertex.DG.value_or(0)), unit(vertex.DB.value_or(0)), 1.0f}
                      : Base::Vector4{light.X * 0.2f, light.Y * 0.45f, light.Z * 0.15f, 1.0f};
        const float depth = depths && index < depths->size() ? (*depths)[index] : 1.0f;
        buffer.push_back({{vertex.X, vertex.Y}, {unit(vertex.Grass.value_or(0)), depth}, light, dark});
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
                terrainBuffer_ = MakeTerrain(*scene_->TerrainVertices, TerrainDepth(*scene_), true);
            surroundingsTerrain_ = MakeTerrain(surroundings.Terrain, surroundings.Depths);
            const auto slices = MakeCombinedMeshes(surroundings.Roads);
            surroundingsRoads_.clear();
            for (std::size_t i = 0; i < slices.size(); i++)
                if (slices[i]) surroundingsRoads_.emplace_back(std::move(surroundings.Roads[i]), *slices[i]);
        },
        command);
    surroundingsDecorations_ = std::move(surroundings.Decorations);
    surroundingsMargin_ = margin;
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

}  // namespace SimsSDL
