#include <algorithm>
#include "SimsSDL/Core/LotSurroundings.hpp"
#include "Base/FloatClass.hpp"
#include "Base/GsImage.hpp"
#include "SimsSDL/LotRenderer.hpp"
#include "Base/MemMark.hpp"

#include <cmath>
#include <cstdio>
#include <functional>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/CachedPow.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"
#include "SimsSDL/GL1Macros.hpp"  // after every other include

namespace SimsSDL {

namespace {

float SrgbChannelToLinear(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.04045f ? c / 12.92f : CachedPow((c + 0.055f) / 1.055f, 2.4f);
}

Base::Vector4 SrgbTintToLinear(Base::Vector4 srgb) {
    return {SrgbChannelToLinear(srgb.X), SrgbChannelToLinear(srgb.Y), SrgbChannelToLinear(srgb.Z), srgb.W};
}

}  // namespace

void LotRenderer::UploadOverlay() {
    const long long frame = ++uiOverlayFrame_;
    std::vector<std::shared_ptr<UITexture>> uploads;
    std::unordered_set<const UITexture*> seen;
    for (const auto& draw : Overlay) {
        const UITexture* texture = draw.Texture.get();
        if (const auto cached = uiTextures_.find(texture); cached != uiTextures_.end()) {
            if (cached->second.LastUsed == frame) continue;
            if (cached->second.Version == texture->Version()) {
                cached->second.LastUsed = frame;
                continue;
            }
            uiTextures_.erase(cached);
        }
        if (seen.insert(texture).second) uploads.push_back(draw.Texture);
    }

    if (!uploads.empty()) {
        std::vector<GPUContext::Image> images;
        std::vector<bool> mipmapped;
        for (const auto& texture : uploads) {
            GPUContext::Image image{texture->Width(), texture->Height()};
            if (auto native = texture->Native())
                image.Native = std::move(native);
            else
                image.Pixels = &texture->Pixels();
            images.push_back(std::move(image));
            mipmapped.push_back(texture->Width() > 1 && texture->Height() > 1);
        }
        const auto uploaded = GPU.UploadTextures(images, mipmapped);
        for (std::size_t i = 0; i < uploads.size(); i++) {
            uiTextures_[uploads[i].get()] = {uploads[i], uploads[i]->Version(), uploaded[i], frame};
            uploads[i]->ReleasePixels();  // the GPU holds it now
        }
    }

    if (!uploads.empty() || (frame & 15) == 0) EvictIdleUiTextures();
}

// Textures not drawn are kept a while, for what goes away and comes back.
void LotRenderer::EvictIdleUiTextures() {
    constexpr long long GraceFrames = 90;
    constexpr std::size_t MaxIdle = 96;
    const long long frame = uiOverlayFrame_;
    std::vector<std::pair<long long, const UITexture*>> idle;
    // A texture without CPU pixels cannot come back from the cache, so it goes only when nothing else holds it.
    std::vector<const UITexture*> orphans;
    for (const auto& [key, entry] : uiTextures_) {
        if (entry.Source->PixelsReleased()) {
            if (entry.LastUsed != frame && entry.Source.use_count() == 1) orphans.push_back(key);
        } else if (entry.LastUsed != frame) {
            idle.emplace_back(entry.LastUsed, key);
        }
    }
    for (const auto* key : orphans) uiTextures_.erase(key);
    if (idle.size() > MaxIdle)
        std::sort(idle.begin(), idle.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const std::size_t excess = idle.size() > MaxIdle ? idle.size() - MaxIdle : 0;
    for (std::size_t i = 0; i < idle.size(); i++)
        if (i < excess || frame - idle[i].first > GraceFrames) uiTextures_.erase(idle[i].second);
}

void LotRenderer::SetZoom(LotZoom level, bool instant) {
    const float factor = Factor(level);
    if (level == zoom_ && (!instant || std::abs(visualZoomFactor_ - factor) <= 1e-4f)) return;
    zoom_ = level;
    if (!instant) return;
    const auto rescaled = pan_ * (factor / visualZoomFactor_);
    visualZoomFactor_ = factor;
    SetPan(rescaled);
}

void LotRenderer::StepSmoothZoom(double dtSeconds, bool instant) {
    const float target = Factor(zoom_);
    if (std::abs(target - visualZoomFactor_) <= 1e-5f) return;

    const float previous = visualZoomFactor_;
    const auto step = static_cast<float>(std::clamp(dtSeconds, 0.0, 0.1));
    float next = instant ? target : previous + (target - previous) * (1.0f - std::exp(-18.0f * step));
    if (std::abs(target - next) < 0.001f) next = target;

    visualZoomFactor_ = next;
    SetPan(pan_ * (next / previous));
}

void LotRenderer::SetPan(Base::Vector2 pan) {
    pan_ = scene_ ? SceneViewport::ClampedPan(pan, *scene_, std::max(UIScale, 0.01f) * visualZoomFactor_) : pan;
}

LotZoom LotRenderer::EffectiveVisualZoom() const {
    if (visualZoomFactor_ < 0.70710678f) return LotZoom::Far;
    return visualZoomFactor_ < 1.41421356f ? LotZoom::Medium : LotZoom::Near;
}

LotZoom LotRenderer::AssetZoomForScale(float scale) const {
    if (AntiAliasedSprites) return scale >= 0.55f ? LotZoom::Near : LotZoom::Medium;
    if (scale >= 1.41421356f) return LotZoom::Near;
    return scale >= 0.70710678f ? LotZoom::Medium : LotZoom::Far;
}

std::optional<SceneViewport> LotRenderer::Viewport(Base::Vector2 canvas) const {
    if (!scene_) return std::nullopt;
    return SceneViewport(*scene_, canvas, LiveMode ? 100.0f * UIScale : 0.0f, visualZoomFactor_, UIScale, pan_);
}

Base::Vector4 LotRenderer::EffectiveOutsideTint() const {
    const bool lit = LightingEnabled && scene_ && scene_->Lighting;
    return SrgbTintToLinear(lit ? scene_->Lighting->Outside.Multiplier() : Base::Vector4{1, 1, 1, 1});
}

Base::Vector4 LotRenderer::EffectiveRoomTint(std::optional<int> room) const {
    const bool lit = LightingEnabled && scene_ && scene_->Lighting;
    return SrgbTintToLinear(lit ? scene_->Lighting->Multiplier(room) : Base::Vector4{1, 1, 1, 1});
}

std::vector<GPUTexturePtr> LotRenderer::LoadTextures(const std::vector<LotScene::Texture>& textures,
                                                     SDL_GPUCommandBuffer* command) {
    std::vector<LotScene::Texture> missing;
    std::unordered_set<std::string> seen;
    for (const auto& texture : textures)
        if (!textureCache_.count(texture.File) && seen.insert(texture.File).second) missing.push_back(texture);

    // The PS2 reads, converts and uploads one texture at a time: all of them decoded at once, twice over, is memory it
    // does not have.
#ifdef _EE
    constexpr std::size_t Together = 1;
#else
    const std::size_t Together = std::max<std::size_t>(missing.size(), 1);
#endif
    for (std::size_t first = 0; first < missing.size(); first += Together) {
        const std::vector<LotScene::Texture> part(
            missing.begin() + static_cast<std::ptrdiff_t>(first),
            missing.begin() + static_cast<std::ptrdiff_t>(std::min(first + Together, missing.size())));
        std::vector<Base::Bytes> palettes;
#ifdef _EE
        // A picture the disc has as the GS draws it is drawn from the bytes as they are.
        if (auto native = LotScene::NativeTexture(part.front(), sceneRoot_)) {
            GPUContext::Image image{part.front().Width, part.front().Height};
            image.Native = std::move(native);
            GPU.BatchingUploads([&] { textureCache_[part.front().File] = GPU.UploadTextures({image}).front(); }, command);
            continue;
        }
        // An 8-bit picture is what the GS draws from already: no 32-bit copy of it is made.
        auto pixels = LotScene::ReadPixelsFromResolvedRoot(part, sceneRoot_, &palettes);
#else
        auto pixels = LotScene::ReadPixelsFromResolvedRoot(part, sceneRoot_);
#endif
        std::vector<Base::Bytes> prepared;
        std::vector<GPUContext::Image> images;
        std::vector<bool> mipmapped;
        prepared.reserve(part.size());
        for (std::size_t i = 0; i < part.size(); i++) {
            const auto& texture = part[i];
            const bool indexed = i < palettes.size() && !palettes[i].empty();
            prepared.push_back(texture.IsDepth() || indexed ? std::move(pixels[i])
                                                 : SpritePixels::PremultipliedSRGB(std::move(pixels[i]), false, false,
                                                                                   true, texture.Width, texture.Height));
            images.push_back({texture.Width, texture.Height, texture.IsDepth(), &prepared.back(),
                              indexed ? &palettes[i] : nullptr});
            mipmapped.push_back(!texture.IsDepth() && (texture.Width > 1 || texture.Height > 1));
        }
        GPU.BatchingUploads(
            [&] {
                const auto uploaded = GPU.UploadTextures(images, mipmapped);
                for (std::size_t i = 0; i < part.size(); i++) textureCache_[part[i].File] = uploaded[i];
            },
            command);
    }

    std::vector<GPUTexturePtr> result;
    result.reserve(textures.size());
    for (const auto& texture : textures) result.push_back(textureCache_.at(texture.File));
    return result;
}

void LotRenderer::ReleaseUnusedTextures() {
    std::erase_if(textureCache_, [](const auto& entry) { return entry.second.use_count() == 1; });
    maskCache_.clear();
}

void LotRenderer::DropRebuildable() {
    const auto drop = [](auto& container) { std::remove_reference_t<decltype(container)>().swap(container); };
    pendingAnimation_.reset();
    drop(drawItems_);
    drop(buriedItems_);
    drop(activeShadowSpriteIndices_);
    drop(meshSlices_);
    drop(meshBounds_);
    floorDepth_.reset();
    terrainBuffer_ = nullptr;
    surroundingsTerrain_ = nullptr;
    drop(surroundingsRoads_);
    drop(surroundingsDecorations_);
    surroundingsMargin_ = 0;
    drop(sceneTextures_);
    drop(textureCache_);
    drop(maskCache_);
    buildGridLevel1_ = buildGridLevel2_ = buildGridFoundation_ = nullptr;
    buildGridDirty_ = true;
    censorColor_ = censorSource_ = censorDepth_ = nullptr;
    depthResetBuffer_ = nullptr;
    depthResetTexture_ = nullptr;
    overlayBatchRing_ = {};
    drop(overlayBatchScratch_);
    drop(overlayRuns_);
    // Interface pictures that still have their pixels are uploaded again when drawn; the others exist only here.
    std::erase_if(uiTextures_, [](const auto& entry) { return !entry.second.Source->PixelsReleased(); });
    scene_.reset();
}

void LotRenderer::LoadScene(const std::string& path, bool keepSurroundings) {
    Base::MemMark("LoadScene begin");
    auto [scene, pixelRoot] = LotScene::LoadMetadataWithRoot(path);
    Base::MemMark("LoadScene metadata loaded");
    if (pixelRoot != sceneRoot_) {
        textureCache_.clear();
        maskCache_.clear();
    }
    sceneRoot_ = pixelRoot;

    GPU.BatchingUploads([&] {
        sceneTextures_ = LoadTextures(scene.Textures, nullptr);
        Base::MemMark("LoadScene textures loaded");
        // A turned camera keeps the same part of the lot in view.
        if (scene_ && scene_->House == scene.House && scene_->Camera() != scene.Camera() && scene_->LotWidth &&
            scene_->LotHeight && scene_->OriginX && scene_->OriginY && scene.LotWidth && scene.LotHeight &&
            scene.OriginX && scene.OriginY) {
            const float scale = std::max(UIScale, 0.01f) * visualZoomFactor_;
            const Base::Vector2 previousSize{static_cast<float>(*scene_->LotWidth), static_cast<float>(*scene_->LotHeight)};
            const Base::Vector2 nextSize{static_cast<float>(*scene.LotWidth), static_cast<float>(*scene.LotHeight)};
            const auto projected = Base::Vector2{scene_->Width, scene_->Height} * 0.5f - pan_ / scale +
                                   Base::Vector2{*scene_->OriginX - 34.0f, *scene_->OriginY - 158.0f};
            const Base::Vector2 camera{projected.Y / 32.0f + projected.X / 64.0f,
                                       projected.Y / 32.0f - projected.X / 64.0f};
            const auto lot = LotPoint(scene_->Camera(), camera, previousSize);
            const auto pan = (Base::Vector2{scene.Width, scene.Height} * 0.5f -
                              (ProjectedPoint(scene.Camera(), lot, nextSize) -
                               Base::Vector2{*scene.OriginX, *scene.OriginY})) *
                             scale;
            pan_ = SceneViewport::ClampedPan(pan, scene, scale);
            keepSurroundings = false;
        }
        // A wall paint preview belongs to the view it was made for.
        if (!scene_ || scene.Camera() != scene_->Camera() || scene.SelectedLevel() != scene_->SelectedLevel())
            UpdateWallPaintPreview(std::nullopt);
        // Making the ground beyond the lot takes seconds on a slow machine, and most edits change none of it.
        keepSurroundings = keepSurroundings ||
                           (surroundingsKeepable_ && surroundingsMargin_ > 0 &&
                            std::all_of(surroundingsTextures_.begin(), surroundingsTextures_.end(),
                                        [&](const auto& used) {
                                            return used.first < static_cast<int>(scene.Textures.size()) &&
                                                   scene.Textures[static_cast<std::size_t>(used.first)].File == used.second;
                                        }) &&
                            LotSurroundings::Inputs(scene) == surroundingsInputs_);
        scene_ = std::move(scene);
        buildGridDirty_ = true;
        // What does not move comes first, so that an animation frame only replaces the tail: no second copy of it.
        const auto unmoving = [](const auto& item) { return item.ObjectID.value_or(0) == 0; };
        Base::StablePartitionInPlace(scene_->Sprites.begin(), scene_->Sprites.end(), unmoving);
        if (scene_->Meshes)
            Base::StablePartitionInPlace(scene_->Meshes->begin(), scene_->Meshes->end(),
                                         [](const LotScene::Mesh& mesh) { return mesh.ObjectID == 0; });

        // The last scene's buffers go first, so that the new ones can take their places in the heap.
        meshSlices_.clear();
        floorDepth_.reset();
        // Surroundings that stay already draw the lot's outermost ring.
        terrainBuffer_ = scene_->HasTerrain()
                             ? MakeLotTerrain(keepSurroundings && surroundingsTerrain_, std::move(terrainBuffer_))
                             : nullptr;
        if (!keepSurroundings) {
            surroundingsTerrain_ = nullptr;
            surroundingsRoads_.clear();
            surroundingsDecorations_.clear();
            surroundingsMargin_ = 0;
        }
        static const LotScene::MeshList none;
        const auto& meshes = scene_->Meshes ? *scene_->Meshes : none;
        meshSlices_ = MakeCombinedMeshes(meshes, &floorDepth_);
        meshBounds_ = ComputeMeshBounds(meshes);

        staticTextureCount_ = scene_->Textures.size();
        staticSpriteCount_ = static_cast<std::size_t>(std::count_if(scene_->Sprites.begin(), scene_->Sprites.end(), unmoving));
        staticMeshCount_ = static_cast<std::size_t>(std::count_if(meshes.begin(), meshes.end(), [](const LotScene::Mesh& mesh) {
            return mesh.ObjectID == 0;
        }));

        UpdateDrawLists();
    });
    Base::MemMark("LoadScene end");
    if (std::getenv("SIMS_MEM_TRACE")) {
        std::size_t verts = 0;
        if (scene_->Meshes) for (const auto& m : *scene_->Meshes) verts += m.Vertices.size();
        std::size_t scenerySprites = 0;
        if (scene_->Scenery) for (const auto& v : *scene_->Scenery) scenerySprites += v.size();
        std::fprintf(stderr, "MEMMARK scenery sprites %zu (%.1f MB), terrain %zu, placement %zu, overhead %.1f MB, voxel %.1f MB, roofStories %zu, diagonals %zu, editable %zu\n",
                     scenerySprites, static_cast<double>(scenerySprites * sizeof(LotScene::Sprite)) / 1048576.0,
                     scene_->TerrainCount(), scene_->PlacementVertices ? scene_->PlacementVertices->size() : 0,
                     scene_->OverheadMap ? static_cast<double>(scene_->OverheadMap->Pixels.size()) / 1048576.0 : 0.0,
                     scene_->VoxelMap ? static_cast<double>(scene_->VoxelMap->Pixels.size()) / 1048576.0 : 0.0,
                     scene_->RoofStories ? scene_->RoofStories->size() : 0, scene_->FloorDiagonals ? scene_->FloorDiagonals->size() : 0,
                     scene_->TerrainEditable ? scene_->TerrainEditable->size() : 0);
        std::fprintf(stderr, "MEMMARK counts: %zu textures, %zu sprites, %zu meshes (%zu vertices), scenery %zu\n", scene_->Textures.size(),
                     scene_->Sprites.size(), scene_->Meshes ? scene_->Meshes->size() : 0, verts, scene_->Scenery ? scene_->Scenery->size() : 0);
    }
}

void LotRenderer::UpdateDrawLists() {
    activeShadowSpriteIndices_.clear();
    for (std::size_t i = 0; i < scene_->Sprites.size(); i++) {
        const auto& sprite = scene_->Sprites[i];
        if (!sprite.Wall && (sprite.FloorShadow || sprite.FloorShadowNear || sprite.FloorShadowFar))
            activeShadowSpriteIndices_.push_back(static_cast<int>(i));
    }

    // Items of a basement that is not being viewed come first and are drawn under the ground.
    drawItems_ = SceneDrawItem::Ordered(*scene_);
    std::size_t buried = 0;
    for (; buried < drawItems_.size(); buried++) {
        const auto item = drawItems_[buried];
        const auto index = static_cast<std::size_t>(item.Index);
        const auto level = item.IsSprite() ? scene_->Sprites[index].Level : (*scene_->Meshes)[index].Level;
        if (!scene_->Buried(level.value_or(1))) break;
    }
    const auto end = drawItems_.begin() + static_cast<std::ptrdiff_t>(buried);
    buriedItems_.assign(drawItems_.begin(), end);
    drawItems_.erase(drawItems_.begin(), end);
}

void LotRenderer::ApplyPendingAnimation(SDL_GPUCommandBuffer* command) {
    if (!pendingAnimation_ || !scene_ || pendingAnimation_->BaseRevision != sceneRevision_) return;
    const auto frame = std::move(*pendingAnimation_);
    pendingAnimation_.reset();
    if (static_cast<std::size_t>(frame.TextureStart) != staticTextureCount_)
    {
        std::fprintf(stderr, "animation does not match the current scene\n");
        return;
    }

    // Textures that only animation frames use pile up; start the cache over now and then.
    if (textureCache_.size() > staticTextureCount_ + 1024) {
        textureCache_.clear();
        maskCache_.clear();
    }
    const auto appended = LoadTextures(frame.Textures, command);
    sceneTextures_.resize(staticTextureCount_);
    sceneTextures_.insert(sceneTextures_.end(), appended.begin(), appended.end());

    auto& scene = *scene_;
    scene.Textures.resize(staticTextureCount_);
    scene.Textures.insert(scene.Textures.end(), frame.Textures.begin(), frame.Textures.end());
    scene.Sprites.resize(staticSpriteCount_);
    scene.Sprites.insert(scene.Sprites.end(), frame.Sprites.begin(), frame.Sprites.end());
    if (!scene.Meshes) scene.Meshes.emplace();
    scene.Meshes->resize(staticMeshCount_);
    scene.Meshes->insert(scene.Meshes->end(), frame.Meshes.begin(), frame.Meshes.end());
    scene.CensorRects = frame.CensorRects;
    scene.NonInteractiveObjectIds = frame.NonInteractiveObjectIds;
    if (frame.Lighting) scene.Lighting = frame.Lighting;

    meshSlices_.resize(staticMeshCount_);
    GPU.BatchingUploads(
        [&] {
            const auto dynamic = MakeCombinedMeshes(frame.Meshes);
            meshSlices_.insert(meshSlices_.end(), dynamic.begin(), dynamic.end());
        },
        command);
    meshBounds_ = ComputeMeshBounds(*scene.Meshes);
    UpdateDrawLists();
}

SDL_GPURenderPass* LotRenderer::BeginPass(SDL_GPUCommandBuffer* command, const GPUTexture& color,
                                          const GPUTexture& depth, const GPUTexture* resolveColor) {
    SDL_FColor clear{0.0f, 0.0f, static_cast<float>(CachedPow((82.0 / 255.0 + 0.055) / 1.055, 2.4)), 1.0f};
    if (scene_ && scene_->Lighting && scene_->Lighting->Backdrop) {
        const auto& backdrop = *scene_->Lighting->Backdrop;
        const auto linear = [](std::uint8_t value) {
            return static_cast<float>(CachedPow((value / 255.0 + 0.055) / 1.055, 2.4));
        };
        clear = {linear(backdrop.R), linear(backdrop.G), linear(backdrop.B), 1.0f};
    }

    SDL_GPUColorTargetInfo colorTarget{};
    colorTarget.texture = color.Handle;
    colorTarget.clear_color = clear;
    colorTarget.load_op = SDL_GPU_LOADOP_CLEAR;
    colorTarget.store_op = resolveColor ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE;
    colorTarget.resolve_texture = resolveColor ? resolveColor->Handle : nullptr;

    SDL_GPUDepthStencilTargetInfo depthTarget{};
    depthTarget.texture = depth.Handle;
    depthTarget.clear_depth = 1.0f;
    depthTarget.load_op = SDL_GPU_LOADOP_CLEAR;
    depthTarget.store_op = resolveColor ? SDL_GPU_STOREOP_DONT_CARE : SDL_GPU_STOREOP_STORE;
    depthTarget.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depthTarget.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;

    auto* pass = SDL_BeginGPURenderPass(command, &colorTarget, 1, &depthTarget);
    if (!pass) throw SDLError("SDL_BeginGPURenderPass");
    return pass;
}

const PickMask& LotRenderer::Mask(int texture) {
    const auto& info = scene_->Textures.at(static_cast<std::size_t>(texture));
    if (const auto found = maskCache_.find(info.File); found != maskCache_.end()) return found->second;
    auto pixels = LotScene::ReadPixelsFromResolvedRoot({info}, sceneRoot_).at(0);
    PickMask mask;
    if (const auto view = Base::GsImage::Read(pixels))  // the PS2's: only its alpha is wanted
        pixels = Base::GsImage::ToRgba(*view, 0, view->Width);
    else if (const auto wall = Base::GsImage::ReadComposite(pixels))
        pixels = Base::GsImage::CompositeToRgba(*wall);
    if (info.IsDepth())
        mask = std::move(pixels);
    else
        for (std::size_t i = 3; i < pixels.size(); i += 4) mask.push_back(pixels[i]);
    return maskCache_.emplace(info.File, std::move(mask)).first->second;
}

std::optional<FloorTileHit> LotRenderer::FloorHitAt(Base::Vector2 point, Base::Vector2 canvas) const {
    const auto viewport = Viewport(canvas);
    if (!viewport || point.X < 0 || point.Y < 0 || point.X >= canvas.X || point.Y >= canvas.Y) return std::nullopt;
    // The picker keeps a pointer to the scene, so it is made for each use rather than kept.
    const auto picker = GroundTilePicker::Create(*scene_);
    if (!picker) return std::nullopt;
    return picker->Hit((point - viewport->Origin) / viewport->Scale);
}

std::optional<GroundTile> LotRenderer::GroundTileAt(Base::Vector2 point, Base::Vector2 canvas) const {
    const auto hit = FloorHitAt(point, canvas);
    return hit ? std::optional<GroundTile>(hit->Tile) : std::nullopt;
}

std::optional<LotVertex> LotRenderer::LotVertexAt(Base::Vector2 point, Base::Vector2 canvas) const {
    const auto viewport = Viewport(canvas);
    if (!viewport || point.X < 0 || point.Y < 0 || point.X >= canvas.X || point.Y >= canvas.Y) return std::nullopt;
    const auto picker = LotVertexPicker::Create(*scene_);
    if (!picker) return std::nullopt;
    return picker->Vertex((point - viewport->Origin) / viewport->Scale);
}

std::optional<LotVertex> LotRenderer::WallVertexAt(Base::Vector2 point, Base::Vector2 canvas) const {
    // On the first floor the end of a foundation's edge is preferred.
    const auto viewport = Viewport(canvas);
    if (!viewport || point.X < 0 || point.Y < 0 || point.X >= canvas.X || point.Y >= canvas.Y) return std::nullopt;
    const auto picker = LotVertexPicker::Create(*scene_);
    if (!picker) return std::nullopt;
    const Base::Vector2 location = (point - viewport->Origin) / viewport->Scale;
    const auto side = ViewLevel() == 1 ? const_cast<LotRenderer*>(this)->FoundationSideAt(point, canvas) : std::nullopt;
    if (!side) return picker->Vertex(location);
    LotVertex first, second;
    switch (side->Side & 3) {
        case 0: first = {side->X, side->Y}; second = {side->X, side->Y + 1}; break;
        case 1: first = {side->X, side->Y}; second = {side->X + 1, side->Y}; break;
        case 2: first = {side->X + 1, side->Y}; second = {side->X + 1, side->Y + 1}; break;
        default: first = {side->X, side->Y + 1}; second = {side->X + 1, side->Y + 1}; break;
    }
    const auto a = WallBrushLine::Point(first, *scene_), b = WallBrushLine::Point(second, *scene_);
    return a && b && std::abs(b->X - location.X) < std::abs(a->X - location.X) ? second : first;
}

std::optional<FoundationSide> LotRenderer::FoundationSideAt(Base::Vector2 point, Base::Vector2 canvas) {
    const auto viewport = Viewport(canvas);
    if (ViewLevel() != 1 || !viewport || point.X < 0 || point.Y < 0 || point.X >= canvas.X || point.Y >= canvas.Y)
        return std::nullopt;
    return PickFoundationSide(*scene_, drawItems_, meshBounds_, (point - viewport->Origin) / viewport->Scale,
                              EffectiveVisualZoom(), [this](int texture) -> const PickMask& { return Mask(texture); });
}

namespace {
constexpr float RoofBaseLiftPixels = LotRenderer::StoryUnits * 40.0f;
}

std::optional<GroundTile> LotRenderer::TileAtAltitude(Base::Vector2 point, Base::Vector2 canvas,
                                                      float unitsAboveViewFloor) const {
    const auto viewport = Viewport(canvas);
    if (!viewport) return std::nullopt;
    return GroundTileAt(point + Base::Vector2{0.0f, unitsAboveViewFloor * RoofBaseLiftPixels / StoryUnits * viewport->Scale},
                        canvas);
}

float LotRenderer::FoundationLiftAt(GroundTile tile) const {
    if (!scene_ || !scene_->LotWidth) return 0.0f;
    const auto lifts = FoundationBrush::Lifts(*scene_);
    const int width = *scene_->LotWidth;
    if (!lifts || tile.X < 0 || tile.Y < 0 || tile.X >= width ||
        static_cast<std::size_t>(tile.Y * width + tile.X) >= lifts->size())
        return 0.0f;
    return (*lifts)[static_cast<std::size_t>(tile.Y * width + tile.X)];
}

std::optional<GroundTile> LotRenderer::RoofBaseTileAt(Base::Vector2 point, Base::Vector2 canvas, int storiesBelowView,
                                                      std::optional<float> planeLift) const {
    const auto viewport = Viewport(canvas);
    if (!viewport) return std::nullopt;
    const float story = RoofBaseLiftPixels * static_cast<float>(1 - storiesBelowView);
    const auto lifts = scene_ ? FoundationBrush::Lifts(*scene_) : std::nullopt;
    if (!planeLift || !lifts)
        return GroundTileAt(point + Base::Vector2{0.0f, story * viewport->Scale}, canvas);
    const float plane = *planeLift;
    std::vector<float> distinct(lifts->begin(), lifts->end());
    distinct.push_back(0.0f);
    std::sort(distinct.begin(), distinct.end(), std::greater<float>());
    distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
    for (const float lift : distinct)
        if (const auto tile = GroundTileAt(point + Base::Vector2{0.0f, (story + plane - lift) * viewport->Scale}, canvas);
            tile && std::abs(FoundationLiftAt(*tile) - lift) < 0.5f)
            return tile;
    return GroundTileAt(point + Base::Vector2{0.0f, (story + plane) * viewport->Scale}, canvas);
}

std::optional<int> LotRenderer::ObjectAt(Base::Vector2 point, Base::Vector2 canvas) {
    const auto viewport = Viewport(canvas);
    if (!viewport || point.X < 0 || point.Y < 0 || point.X >= canvas.X || point.Y >= canvas.Y) return std::nullopt;
    auto hit = PickObject(*scene_, drawItems_, meshBounds_, (point - viewport->Origin) / viewport->Scale,
                          EffectiveVisualZoom(), [this](int texture) -> const PickMask& { return Mask(texture); });
    const auto& ignored = scene_->NonInteractiveObjectIds;
    if (hit && ignored && std::find(ignored->begin(), ignored->end(), *hit) != ignored->end()) return std::nullopt;
    return hit;
}

std::optional<LotScene::WallSide> LotRenderer::WallAt(Base::Vector2 point, Base::Vector2 canvas) {
    const auto viewport = Viewport(canvas);
    if (!viewport || point.X < 0 || point.Y < 0 || point.X >= canvas.X || point.Y >= canvas.Y) return std::nullopt;
    return PickWall(*scene_, drawItems_, (point - viewport->Origin) / viewport->Scale, EffectiveVisualZoom(),
                    [this](int texture) -> const PickMask& { return Mask(texture); });
}

std::optional<Base::Vector2> LotRenderer::ScreenPoint(float x, float y, Base::Vector2 canvas) const {
    const auto viewport = Viewport(canvas);
    if (!viewport || !scene_->LotWidth || !scene_->LotHeight || !scene_->OriginX || !scene_->OriginY)
        return std::nullopt;
    const Base::Vector2 size{static_cast<float>(*scene_->LotWidth), static_cast<float>(*scene_->LotHeight)};
    const auto projected = ProjectedPoint(scene_->Camera(), {x, y}, size);
    return viewport->Origin +
           (projected - Base::Vector2{*scene_->OriginX, *scene_->OriginY}) * viewport->Scale;
}

std::optional<Base::Vector2> LotRenderer::TileCentre(int x, int y, Base::Vector2 canvas) const {
    const auto viewport = Viewport(canvas);
    if (!viewport) return std::nullopt;
    const int width = scene_->LotWidth.value_or(0), height = scene_->LotHeight.value_or(0);
    const auto* vertices = scene_->ConstructionVertices();
    if (x >= 0 && x < width && y >= 0 && y < height && vertices &&
        vertices->size() == static_cast<std::size_t>(width * height * 6)) {
        const auto start = static_cast<std::size_t>(y * width + x) * 6;
        const auto &a = (*vertices)[start], &c = (*vertices)[start + 2];
        return viewport->Origin + Base::Vector2{(a.X + c.X) * 0.5f, (a.Y + c.Y) * 0.5f} * viewport->Scale;
    }
    return ScreenPoint(x + 0.5f, y + 0.5f, canvas);
}

std::optional<Base::Vector2> LotRenderer::CentreGroundTile(int x, int y, Base::Vector2 canvas) {
    const auto point = TileCentre(x, y, canvas);
    const auto viewport = Viewport(canvas);
    if (!point || !viewport) return std::nullopt;
    SetPan(pan_ + viewport->Size / 2.0f - *point);
    return TileCentre(x, y, canvas);
}

bool LotRenderer::CentreOn(float x, float y, float lift, Base::Vector2 canvas) {
    const auto point = ScreenPoint(x, y, canvas);
    const auto viewport = Viewport(canvas);
    if (!point || !viewport) return false;
    SetPan(pan_ + viewport->Size / 2.0f - (*point - Base::Vector2{0, lift}));
    return true;
}

void LotRenderer::EncodeCensorRects(SDL_GPUCommandBuffer* command, const GPUTexture& color, const GPUTexture& depth,
                                    bool depthIsMultisampled) {
    const Base::Vector2 canvas{static_cast<float>(color.Width), static_cast<float>(color.Height)};
    const auto viewport = Viewport(canvas);
    if (!viewport) return;
    const auto sized = [&](GPUTexturePtr& texture, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage) {
        if (!texture || texture->Width != color.Width || texture->Height != color.Height)
            texture = GPU.MakeTexture(color.Width, color.Height, format, usage);
    };

    // The blocks are tested against depth, which a multisampled pass does not leave behind.
    const GPUTexture* sampledDepth = &depth;
    if (depthIsMultisampled) {
        sized(censorColor_, GPUContext::ColorFormat, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
        sized(censorDepth_, GPUContext::DepthFormat, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
        auto* pass = BeginPass(command, *censorColor_, *censorDepth_, nullptr);
        EncodeLot(pass, command, canvas, SDL_GPU_SAMPLECOUNT_1);
        SDL_EndGPURenderPass(pass);
        sampledDepth = censorDepth_.get();
    }

    sized(censorSource_, GPUContext::ColorFormat, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    auto* copy = SDL_BeginGPUCopyPass(command);
    if (!copy) throw SDLError("SDL_BeginGPUCopyPass");
    const SDL_GPUTextureLocation from{color.Handle, 0, 0, 0, 0, 0}, to{censorSource_->Handle, 0, 0, 0, 0, 0};
    SDL_CopyGPUTextureToTexture(copy, &from, &to, static_cast<Uint32>(color.Width), static_cast<Uint32>(color.Height), 1,
                                false);
    SDL_EndGPUCopyPass(copy);

    SDL_GPUColorTargetInfo target{};
    target.texture = color.Handle;
    target.load_op = SDL_GPU_LOADOP_LOAD;
    target.store_op = SDL_GPU_STOREOP_STORE;
    auto* pass = SDL_BeginGPURenderPass(command, &target, 1, nullptr);
    if (!pass) throw SDLError("SDL_BeginGPURenderPass");
    SDL_BindGPUGraphicsPipeline(pass, GPU.Pipeline(GPUContext::Program::Censor, GPUContext::DepthMode::Flat));
    const SDL_GPUTextureSamplerBinding bindings[2] = {{censorSource_->Handle, GPU.PixelSampler},
                                                      {sampledDepth->Handle, GPU.PixelSampler}};
    SDL_BindGPUFragmentSamplers(pass, 0, bindings, 2);
    const float blockSize = std::max(2.0f, std::round(4.0f * viewport->Scale));
    for (const auto& censor : *scene_->CensorRects) {
        const Base::Vector4 rect{viewport->Origin.X + censor.X * viewport->Scale,
                                 viewport->Origin.Y + censor.Y * viewport->Scale, censor.Width * viewport->Scale,
                                 censor.Height * viewport->Scale};
        if (rect.X + rect.Z < 0 || rect.Y + rect.W < 0 || rect.X >= canvas.X || rect.Y >= canvas.Y) continue;
        Quad quad(rect, canvas);
        quad.DepthInterval = {censor.Depth, blockSize, 0.0f, 0.0f};
        SDL_PushGPUVertexUniformData(command, 0, &quad, sizeof(quad));
        SDL_DrawGPUPrimitives(pass, 6, 1, 0, 0);
    }
    SDL_EndGPURenderPass(pass);
}

float LotRenderer::PreviewTurntableYaw() const {
    constexpr float amplitude = 3.14159265358979f * 0.25f, period = 10.0f;
    return previewTurntableActive_ ? amplitude * std::sin(6.28318530717959f * previewTurntableSeconds_ / period) : 0.0f;
}

void LotRenderer::AdvancePreviewTurntable(float dtSeconds, bool active) {
    constexpr float period = 10.0f;
    if (!active) {
        previewTurntableActive_ = false;
        previewTurntableSeconds_ = 0.0f;
        return;
    }
    if (!previewTurntableActive_) {
        previewTurntableActive_ = true;
        previewTurntableSeconds_ = 0.0f;
        return;
    }
    if (Base::IsFinite(dtSeconds) && dtSeconds > 0.0f)
        previewTurntableSeconds_ = std::fmod(previewTurntableSeconds_ + dtSeconds, period);
}

void LotRenderer::Encode(SDL_GPUCommandBuffer* command, const GPUTexture& color, const GPUTexture& depth,
                         const GPUTexture* msaaColor, const GPUTexture* msaaDepth) {
    const Base::Vector2 canvas{static_cast<float>(color.Width), static_cast<float>(color.Height)};
    const bool useMsaa = msaaColor && msaaDepth && msaaColor->Width == color.Width &&
                         msaaColor->Height == color.Height && msaaDepth->Width == depth.Width &&
                         msaaDepth->Height == depth.Height && msaaColor->SampleCount > SDL_GPU_SAMPLECOUNT_1 &&
                         msaaColor->SampleCount == msaaDepth->SampleCount;
    Base::MemMark("Encode begin");
    ApplyPendingAnimation(command);
    Base::MemMark("Encode: animation applied");
    UpdateSurroundings(canvas, command);
    Base::MemMark("Encode: surroundings updated");
    if (buildGridDirty_ && ShowsPlacement) RebuildBuildGridBuffers(command);
    bool previewing = false;
    if (PreviewPlacement)
        for (const auto& entry : PreviewPlacement->second) previewing = previewing || previews_.contains(entry.first);
    const auto split = previewing ? std::min(Overlay.size(), static_cast<std::size_t>(std::max(0, PreviewPlacement->first + 1)))
                                  : Overlay.size();
    const auto overlayBatch = PrepareOverlayBatch(command, split);
    Base::MemMark("Encode: overlay batch prepared");
    const bool censors = !GL1::Active() && scene_ && scene_->CensorRects && !scene_->CensorRects->empty();
    const auto samples = useMsaa ? msaaColor->SampleCount : SDL_GPU_SAMPLECOUNT_1;
    auto* pass = BeginPass(command, useMsaa ? *msaaColor : color, useMsaa ? *msaaDepth : depth,
                           useMsaa ? &color : nullptr);
    try {
        EncodeLot(pass, command, canvas, samples);
        Base::MemMark("Encode: lot encoded");
        if (!censors) EncodeOverlayRuns(0, overlayBatch, pass, command, canvas, samples);
    } catch (...) {
        SDL_EndGPURenderPass(pass);
        throw;
    }
    SDL_EndGPURenderPass(pass);
    if (!censors) {
        if (previewing) EncodePreviews(command, color, depth, overlayBatch);
        return;
    }
    EncodeCensorRects(command, color, depth, useMsaa);
    if (!overlayBatch) {
        if (previewing) EncodePreviews(command, color, depth, overlayBatch);
        return;
    }

    // The interface goes over the censor blocks.
    SDL_GPUColorTargetInfo colorTarget{};
    colorTarget.texture = color.Handle;
    colorTarget.load_op = SDL_GPU_LOADOP_LOAD;
    colorTarget.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depthTarget{};
    depthTarget.texture = depth.Handle;
    depthTarget.load_op = SDL_GPU_LOADOP_DONT_CARE;
    depthTarget.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depthTarget.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depthTarget.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    auto* overlayPass = SDL_BeginGPURenderPass(command, &colorTarget, 1, &depthTarget);
    if (!overlayPass) throw SDLError("SDL_BeginGPURenderPass");
    EncodeOverlayRuns(0, overlayBatch, overlayPass, command, canvas, SDL_GPU_SAMPLECOUNT_1);
    SDL_EndGPURenderPass(overlayPass);
    if (previewing) EncodePreviews(command, color, depth, overlayBatch);
}

}  // namespace SimsSDL
