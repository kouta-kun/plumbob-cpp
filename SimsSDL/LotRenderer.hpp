#pragma once

// LotRenderer.cs: a lot, its surroundings, and the placement grid and ghosts over it. Not ported yet: the sprite atlas, floor brushes, upscaling and plugin passes.
#include <functional>
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "SimsSDL/Core/BuildBrushes.hpp"
#include "SimsSDL/Core/HouseholdCreation.hpp"
#include "SimsSDL/Core/CatalogAndPlacementModels.hpp"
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
    // Drops the textures nothing shows and the picking masks, both read again when wanted. Only between frames.
    void ReleaseUnusedTextures();
    // Experimental (ps2/client.cpp): drops the scene and everything made from it or that can be uploaded again. Nothing
    // is drawn until LoadScene has run again. Only between frames.
    void DropRebuildable();
    float VisualZoomFactor() const { return visualZoomFactor_; }
    bool IsZoomInterpolating() const { return visualZoomFactor_ != Factor(zoom_); }

    // Points are in pixels of a canvas of the given size.
    std::optional<FloorTileHit> FloorHitAt(Base::Vector2 point, Base::Vector2 canvas) const;
    std::optional<GroundTile> GroundTileAt(Base::Vector2 point, Base::Vector2 canvas) const;
    std::optional<SceneViewport> SceneViewportAt(Base::Vector2 canvas) const { return Viewport(canvas); }  // C#: SceneViewport
    // The corner of the tiles nearest the point; the wall one prefers the end of a foundation edge (not ported).
    std::optional<LotVertex> LotVertexAt(Base::Vector2 point, Base::Vector2 canvas) const;
    std::optional<LotVertex> WallVertexAt(Base::Vector2 point, Base::Vector2 canvas) const;
    int ViewLevel() const { return scene_ ? scene_->SelectedLevel() : 1; }
    // The pixels of the canvas for one unit of the scene.
    std::optional<float> ViewportScale(Base::Vector2 canvas) const {
        const auto viewport = Viewport(canvas);
        return viewport ? std::optional<float>(viewport->Scale) : std::nullopt;
    }
    int StoryCount() const { return scene_ ? scene_->Stories.value_or(2) : 2; }
    // The side of a foundation drawn at the point (on the first floor only).
    std::optional<FoundationSide> FoundationSideAt(Base::Vector2 point, Base::Vector2 canvas);
    // LotRenderer.Roofs.cs: the ground tile seen when the point is taken for one raised by some units, the tile a roof
    // is based on (the roof tool draws one story above the view), and the lift of a foundation at a tile.
    static constexpr float StoryUnits = 2.95f;
    std::optional<GroundTile> TileAtAltitude(Base::Vector2 point, Base::Vector2 canvas, float unitsAboveViewFloor) const;
    float FoundationLiftAt(GroundTile tile) const;
    std::optional<GroundTile> RoofBaseTileAt(Base::Vector2 point, Base::Vector2 canvas, int storiesBelowView = 0,
                                             std::optional<float> planeLift = std::nullopt) const;
    std::optional<int> ObjectAt(Base::Vector2 point, Base::Vector2 canvas);
    std::optional<LotScene::WallSide> WallAt(Base::Vector2 point, Base::Vector2 canvas);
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

    // Buy and build drawing (LotRenderer.GeometryAndGrid.cs). The Update functions upload at once, and throw on
    // data that does not fit; nothing is shown until the matching Shows flag is set.
    bool ShowsPlacement = false;   // the tile grid, footprint diamonds and wall paint preview
    bool ShowsGhost = false;       // the object held over the lot
    bool ShowsBuildCursor = false;
    std::optional<Base::Vector2> BuildCursorTip;  // where the wallpaper brush's bristles go, in canvas pixels
    // The footprint and ghost of a previewObject answer; null takes them away.
    void UpdatePlacement(const PlacementPreview* preview);
    std::optional<bool> PlacementIsValid() const { return placementIsValid_; }
    // The wall or floor being dragged; null takes it away. A floor with a texture file shows the floor itself.
    void UpdateWallBrush(const std::optional<WallBrushSelection>& line);
    void UpdateFloorBrush(const std::optional<FloorBrushSelection>& rectangle, bool deleting = false,
                          const std::optional<std::string>& textureFile = std::nullopt);
    // The raised block of a foundation drawn from a rectangle; refused shows it red.
    void UpdateFoundationBrush(const FloorBrushRectangle& rectangle, float lift, bool refused);
    // One side of a foundation (the steps are all of a tile's), washed blue or red; null takes it away.
    void UpdateFoundationSideBrush(const std::optional<FoundationSide>& side, bool deleting);
    void UpdateBuildCursor(std::optional<PlacementPreview::GhostData> ghost);
    bool HasBuildCursor() const { return buildCursor_.Data.has_value(); }
    void UpdateWallPaintPreview(std::optional<PlacementPreview::GhostData> ghost);
    bool HasWallPaintPreview() const { return wallPaint_.Data.has_value(); }
    // The Sim picture of the family creation screen (LotRenderer.GeometryAndGrid.cs). Several can be kept, by key; the
    // picture of key 0 turns. Update throws ContentError on data that does not fit.
    void UpdateAppearancePreview(const HouseholdAppearancePreview& preview, const std::vector<Base::Bytes>& pixels,
                                 int key = 0);
    void LoadAppearancePreview(const HouseholdAppearancePreview& preview, const std::vector<Base::Bytes>& pixels,
                               int key = 0) {
        UpdateAppearancePreview(preview, pixels, key);
    }
    // One picture, or all of them without a key.
    void ClearAppearancePreview(std::optional<int> key = std::nullopt);
    bool HasAppearancePreview(int key = 0) const { return previews_.contains(key); }
    // Where each preview is drawn, in canvas pixels, and the number of the Overlay quad after which they go (the
    // quads after it are drawn over them). Set by the screen that owns the pictures.
    std::optional<std::pair<int, std::map<int, Base::Vector4>>> PreviewPlacement;
    // The turntable swings the picture of key 0 by up to a quarter turn in ten seconds while active.
    float PreviewTurntableYaw() const;
    void AdvancePreviewTurntable(float dtSeconds, bool active);

    // The tiles the grid covers, from a state.
    void SetBuildableAreas(std::optional<BuildableArea> level1, std::optional<BuildableArea> level2);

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
    struct PreviewMeshes {
        std::vector<GPUTexturePtr> Textures;  // one for each mesh
        std::vector<GPUBufferPtr> Buffers;
        std::vector<int> VertexCounts;
        CGRect Bounds;
        float MaxTurntableSpan = 0;
    };
    struct OverlayRun {
        int Phase = 0;  // 0 under the previews, 1 over them
        SDL_GPUTexture* Texture = nullptr;
        std::uint32_t FirstInstance = 0, InstanceCount = 0;
    };

    struct Ghost {
        std::optional<PlacementPreview::GhostData> Data;
        std::vector<GPUTexturePtr> Textures;  // one for each of the ghost scene's
        std::vector<std::string> Keys;        // their file names
    };
    // Takes the new ghost, keeping the textures if the files are the same.
    void SetGhost(Ghost& ghost, std::optional<PlacementPreview::GhostData> data);
    void RebuildBuildGridBuffers(SDL_GPUCommandBuffer* command);
    using WallKey = std::tuple<int, int, int, int, int, int, int>;
    static WallKey KeyOf(const LotScene::WallSide& wall) {
        return {wall.Cut.value_or(-1), wall.X, wall.Y, wall.Level, wall.Direction, wall.Edge.value_or(-1),
                wall.Side.value_or(-1)};
    }
    void EncodePlacementTail(SDL_GPURenderPass* pass, SDL_GPUCommandBuffer* command, Base::Vector2 canvas,
                             const SceneViewport& viewport, SDL_GPUSampleCount sampleCount);

    // Shows a footprint of flat colour (the brushes) and nothing of what was placed.
    void SetBrushVertices(std::vector<TerrainVertex> vertices);

    void EvictIdleUiTextures();
    // Fills the overlay's instance buffer and its runs; null when there is nothing to draw.
    GPUBufferPtr PrepareOverlayBatch(SDL_GPUCommandBuffer* command, std::size_t split);
    // Draws the previews (those of PreviewPlacement that are loaded) and the quads over them.
    void EncodePreviews(SDL_GPUCommandBuffer* command, const GPUTexture& color, const GPUTexture& depth,
                        const GPUBufferPtr& overlayBatch);
    void EncodePreview(const PreviewMeshes& preview, int key, Base::Vector4 rect, SDL_GPURenderPass* pass,
                       SDL_GPUCommandBuffer* command, Base::Vector2 canvas, SDL_GPUSampleCount sampleCount);
    std::vector<GPUBufferPtr> MakeMeshes(const LotScene::MeshList& meshes, float previewScale,
                                         float maxProjectedY, float centerV, float& maxTurntableSpan);
    void EncodeOverlayRuns(int phase, const GPUBufferPtr& batch, SDL_GPURenderPass* pass, SDL_GPUCommandBuffer* command,
                           Base::Vector2 canvas, SDL_GPUSampleCount sampleCount);

    LotZoom AssetZoomForScale(float scale) const;
    std::optional<SceneViewport> Viewport(Base::Vector2 canvas) const;
    Base::Vector4 EffectiveOutsideTint() const;
    Base::Vector4 EffectiveRoomTint(std::optional<int> room) const;
    float SpriteQualityBits() const { return SmoothSpriteEdges ? 0.25f : 0.0f; }
    float SpriteCoreModeFlag() const { return AntiAliasedSprites ? 1.0f + SpriteQualityBits() : 0.0f; }
    float SpriteFringeModeFlag() const { return AntiAliasedSprites ? 2.0f + SpriteQualityBits() : -1.0f; }

    // LotRenderer.GeometryAndGrid.cs
    std::vector<std::optional<MeshSlice>> MakeCombinedMeshes(const LotScene::MeshList& meshes,
                                                             std::optional<FloorDepthSlice>* floorDepth = nullptr);
    // Depths come with the vertices of the surroundings; without them they follow from the lot's tiles.
    GPUBufferPtr MakeLotTerrain(bool skipOuterSkirtRing = false, GPUBufferPtr reuse = {});
    GPUBufferPtr MakeTerrain(std::size_t count, const std::function<LotScene::TerrainVertex(std::size_t)>& vertexAt,
                             const std::optional<std::vector<float>>& depths, bool skipOuterSkirtRing = false,
                             const std::deque<std::uint32_t>* indices = nullptr, GPUBufferPtr reuse = nullptr);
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
    // The scene's sprites and meshes that belong to no object, which are at the front.
    std::size_t staticSpriteCount_ = 0, staticMeshCount_ = 0;
    std::optional<SceneAnimation> pendingAnimation_;
    long long sceneRevision_ = 0;
    std::optional<std::tuple<int, int, int, bool, long long>> foundationSideBrush_;
    GPUBufferPtr terrainBuffer_, surroundingsTerrain_;
    std::vector<std::pair<LotScene::Mesh, MeshSlice>> surroundingsRoads_;
    std::vector<LotScene::Sprite> surroundingsDecorations_;
    int surroundingsMargin_ = 0;
    // To tell whether a new scene would give the same surroundings: see LoadScene.
    std::uint64_t surroundingsInputs_ = 0;
    std::vector<std::pair<int, std::string>> surroundingsTextures_;  // the scene's textures that they draw with
    bool surroundingsKeepable_ = false;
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
    std::map<int, PreviewMeshes> previews_;
    bool previewTurntableActive_ = false;
    float previewTurntableSeconds_ = 0;

    GPUBufferPtr placementBuffer_, upperPlacementBuffer_;
    // The floor brush's picture.
    GPUBufferPtr floorBrushBuffer_;
    GPUTexturePtr floorBrushTexture_;
    std::string floorBrushTextureKey_;
    std::optional<bool> placementIsValid_;
    Ghost placementGhost_, buildCursor_, wallPaint_;
    std::map<WallKey, std::size_t> wallPaintByWall_;  // sprite of the wall paint preview's scene
    std::optional<BuildableArea> buildableLevel1_, buildableLevel2_;
    GPUBufferPtr buildGridLevel1_, buildGridLevel2_, buildGridFoundation_;
    bool buildGridDirty_ = false;
};

}  // namespace SimsSDL
