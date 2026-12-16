#pragma once

// LotRenderer.cs: so far one still frame of a lot and its surroundings. Not ported yet: the sprite atlas, placement grids and ghosts, wall paint, censor boxes, overlays, previews, upscaling, plugin passes,
// animation frames and picking.
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsSDL/Core/LotScene.hpp"
#include "SimsSDL/Core/ScenePicking.hpp"
#include "SimsSDL/GPU.hpp"

namespace SimsSDL {

// The depth of each terrain vertex of the lot, from the tile corner it sits on.
std::optional<std::vector<float>> TerrainDepth(const LotScene& scene);

class LotRenderer {
public:
    explicit LotRenderer(GPUContext& gpu) : GPU(gpu) {}

    GPUContext& GPU;

    float UIScale = 2.0f;
    bool LightingEnabled = true;
    bool AmbientEnabled = true;
    bool ShadowsEnabled = true;
    bool LiveMode = false;
    int TerrainDetail = 2;
    int CharacterDetail = 2;
    bool AntiAliasedSprites = true;
    bool SmoothSpriteEdges = true;

    LotZoom Zoom() const { return zoom_; }
    // Jumps to the level; StepSmoothZoom glides there after SetZoom with instant off.
    void SetZoom(LotZoom zoom, bool instant = true);
    void StepSmoothZoom(double dtSeconds, bool instant = false);
    Base::Vector2 Pan() const { return pan_; }
    void SetPan(Base::Vector2 pan);
    LotZoom EffectiveVisualZoom() const;
    const LotScene* Scene() const { return scene_ ? &*scene_ : nullptr; }

    void LoadScene(const std::string& path);
    void Encode(SDL_GPUCommandBuffer* command, const GPUTexture& color, const GPUTexture& depth,
                const GPUTexture* msaaColor = nullptr, const GPUTexture* msaaDepth = nullptr);

private:
    struct MeshSlice {
        GPUBufferPtr Buffer;
        std::uint32_t FirstVertex = 0, VertexCount = 0;
    };
    struct FloorDepthSlice {
        MeshSlice Slice;
        int Texture = 0;
    };
    enum class SpritePassMode { Single, OpaqueCore, EdgeFringe };

    LotZoom AssetZoomForScale(float scale) const;
    std::optional<SceneViewport> Viewport(Base::Vector2 canvas) const;
    Base::Vector4 EffectiveOutsideTint() const;
    Base::Vector4 EffectiveRoomTint(std::optional<int> room) const;
    float SpriteQualityBits() const { return SmoothSpriteEdges ? 0.25f : 0.0f; }
    float SpriteCoreModeFlag() const { return AntiAliasedSprites ? 1.0f + SpriteQualityBits() : 0.0f; }
    float SpriteFringeModeFlag() const { return AntiAliasedSprites ? 2.0f + SpriteQualityBits() : -1.0f; }

    // LotRenderer.GeometryAndGrid.cs
    std::vector<std::optional<MeshSlice>> MakeCombinedMeshes(const std::vector<LotScene::Mesh>& meshes,
                                                             std::optional<FloorDepthSlice>* floorDepth = nullptr);
    // Depths come with the vertices of the surroundings; without them they follow from the lot's tiles.
    GPUBufferPtr MakeTerrain(const std::vector<LotScene::TerrainVertex>& vertices,
                             const std::optional<std::vector<float>>& depths, bool skipOuterSkirtRing = false);
    // Grows the ground, roads and trees around the lot to cover the canvas.
    void UpdateSurroundings(Base::Vector2 canvas, SDL_GPUCommandBuffer* command);
    std::pair<GPUBufferPtr, GPUTexturePtr> DepthResetQuad();

    // LotRenderer.LotPass.cs
    void EncodeLot(SDL_GPURenderPass* pass, SDL_GPUCommandBuffer* command, Base::Vector2 canvas,
                   SDL_GPUSampleCount sampleCount);
    void EncodeTranslucentAvatars(SDL_GPURenderPass* pass, SDL_GPUCommandBuffer* command, Base::Vector2 canvas,
                                  const SceneViewport& viewport, SDL_GPUSampleCount sampleCount);
    SDL_GPURenderPass* BeginPass(SDL_GPUCommandBuffer* command, const GPUTexture& color, const GPUTexture& depth,
                                 const GPUTexture* resolveColor);

    LotZoom zoom_ = LotZoom::Near;
    float visualZoomFactor_ = Factor(LotZoom::Near);
    Base::Vector2 pan_;

    std::optional<LotScene> scene_;
    std::vector<GPUTexturePtr> sceneTextures_;
    GPUBufferPtr terrainBuffer_, surroundingsTerrain_;
    std::vector<std::pair<LotScene::Mesh, MeshSlice>> surroundingsRoads_;
    std::vector<LotScene::Sprite> surroundingsDecorations_;
    int surroundingsMargin_ = 0;
    std::vector<std::optional<MeshSlice>> meshSlices_;
    std::vector<Base::Vector4> meshBounds_;
    std::optional<FloorDepthSlice> floorDepth_;
    std::vector<SceneDrawItem> drawItems_, buriedItems_;
    std::vector<int> activeShadowSpriteIndices_;
    GPUBufferPtr depthResetBuffer_;
    GPUTexturePtr depthResetTexture_;
};

}  // namespace SimsSDL
