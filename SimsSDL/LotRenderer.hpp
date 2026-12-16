#pragma once

// LotRenderer.cs: so far one still frame of a lot and its surroundings. Not ported yet: the sprite atlas, placement grids and ghosts, wall paint, previews, upscaling and plugin passes.
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "SimsSDL/Core/LotScene.hpp"
#include "SimsSDL/Core/SceneAnimation.hpp"
#include "SimsSDL/Core/ScenePicking.hpp"
#include "SimsSDL/GPU.hpp"
#include "SimsSDL/UI/UIDraw.hpp"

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

    // Quads drawn over the lot by the next Encode. UploadOverlay must have run for them.
    std::vector<UIDraw> Overlay;
    // Makes textures of those in Overlay that are new or have changed; call inside GPU.BatchingUploads.
    void UploadOverlay();

    LotZoom Zoom() const { return zoom_; }
    // Jumps to the level; StepSmoothZoom glides there after SetZoom with instant off.
    void SetZoom(LotZoom zoom, bool instant = true);
    void StepSmoothZoom(double dtSeconds, bool instant = false);
    Base::Vector2 Pan() const { return pan_; }
    void SetPan(Base::Vector2 pan);
    LotZoom EffectiveVisualZoom() const;
    const std::string& SceneRoot() const { return sceneRoot_; }
    const LotScene* Scene() const { return scene_ ? &*scene_ : nullptr; }

    // With keepSurroundings, the ground, roads and trees around the lot stay as they are.
    void LoadScene(const std::string& path, bool keepSurroundings = false);
    float VisualZoomFactor() const { return visualZoomFactor_; }
    bool IsZoomInterpolating() const { return visualZoomFactor_ != Factor(zoom_); }

    // Points are in pixels of a canvas of the given size.
    std::optional<GroundTile> GroundTileAt(Base::Vector2 point, Base::Vector2 canvas) const;
    std::optional<int> ObjectAt(Base::Vector2 point, Base::Vector2 canvas);
    // Where a place on the lot, in tiles, is shown.
    std::optional<Base::Vector2> ScreenPoint(float x, float y, Base::Vector2 canvas) const;
    std::optional<Base::Vector2> TileCentre(int x, int y, Base::Vector2 canvas) const;
    std::optional<Base::Vector2> CentreGroundTile(int x, int y, Base::Vector2 canvas);
    // Pans so that a place on the lot, raised by some pixels, is in the middle.
    bool CentreOn(float x, float y, float lift, Base::Vector2 canvas);
    // Shown with the next Encode, if it belongs to the scene loaded as `revision`.
    void QueueAnimation(SceneAnimation frame) { pendingAnimation_ = std::move(frame); }
    void SetSceneRevision(long long revision) { sceneRevision_ = revision; }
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
    struct UiTexture {
        std::shared_ptr<UITexture> Source;  // held, so that no other can take its address
        int Version = 0;
        GPUTexturePtr Texture;
        long long LastUsed = 0;
    };
    struct OverlayRun {
        SDL_GPUTexture* Texture = nullptr;
        std::uint32_t FirstInstance = 0, InstanceCount = 0;
    };

    void EvictIdleUiTextures();
    // Fills the overlay's instance buffer and its runs; null when there is nothing to draw.
    GPUBufferPtr PrepareOverlayBatch(SDL_GPUCommandBuffer* command);
    void EncodeOverlayRuns(const GPUBufferPtr& batch, SDL_GPURenderPass* pass, SDL_GPUCommandBuffer* command,
                           Base::Vector2 canvas, SDL_GPUSampleCount sampleCount);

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

    // LotRenderer.cs
    // One upload per file named; files already in the cache are not read again.
    std::vector<GPUTexturePtr> LoadTextures(const std::vector<LotScene::Texture>& textures,
                                            SDL_GPUCommandBuffer* command);
    void ApplyPendingAnimation(SDL_GPUCommandBuffer* command);
    void UpdateDrawLists();
    const PickMask& Mask(int texture);
    // Draws the censor blocks over what has been drawn.
    void EncodeCensorRects(SDL_GPUCommandBuffer* command, const GPUTexture& color, const GPUTexture& depth,
                           bool depthIsMultisampled);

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
    std::string sceneRoot_;
    std::unordered_map<std::string, GPUTexturePtr> textureCache_;  // by file name within sceneRoot_
    // The part of the scene that does not move, which animation frames are added to.
    std::size_t staticTextureCount_ = 0;
    std::vector<LotScene::Sprite> staticSprites_;
    std::vector<LotScene::Mesh> staticMeshes_;
    std::vector<std::optional<MeshSlice>> staticMeshSlices_;
    std::optional<SceneAnimation> pendingAnimation_;
    long long sceneRevision_ = 0;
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
    std::unordered_map<std::string, PickMask> maskCache_;  // by file name within sceneRoot_
    GPUTexturePtr censorColor_, censorSource_, censorDepth_;
    std::unordered_map<const UITexture*, UiTexture> uiTextures_;
    long long uiOverlayFrame_ = 0;
    std::array<GPUBufferPtr, 4> overlayBatchRing_;
    std::size_t overlayBatchRingSlot_ = 0;
    std::vector<SpriteBatchVertex> overlayBatchScratch_;
    std::vector<OverlayRun> overlayRuns_;
};

}  // namespace SimsSDL
