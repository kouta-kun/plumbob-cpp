#include <algorithm>
#include "SimsSDL/LotRenderer.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

namespace SimsSDL {

namespace {

float SrgbChannelToLinear(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

Base::Vector4 SrgbTintToLinear(Base::Vector4 srgb) {
    return {SrgbChannelToLinear(srgb.X), SrgbChannelToLinear(srgb.Y), SrgbChannelToLinear(srgb.Z), srgb.W};
}

}  // namespace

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

    if (!missing.empty()) {
        auto pixels = LotScene::ReadPixelsFromResolvedRoot(missing, sceneRoot_);
        std::vector<Base::Bytes> prepared;
        std::vector<GPUContext::Image> images;
        std::vector<bool> mipmapped;
        prepared.reserve(missing.size());
        for (std::size_t i = 0; i < missing.size(); i++) {
            const auto& texture = missing[i];
            prepared.push_back(texture.IsDepth() ? std::move(pixels[i])
                                                 : SpritePixels::PremultipliedSRGB(pixels[i], true, texture.Width,
                                                                                   texture.Height));
            images.push_back({texture.Width, texture.Height, texture.IsDepth(), &prepared.back()});
            mipmapped.push_back(!texture.IsDepth() && (texture.Width > 1 || texture.Height > 1));
        }
        GPU.BatchingUploads(
            [&] {
                const auto uploaded = GPU.UploadTextures(images, mipmapped);
                for (std::size_t i = 0; i < missing.size(); i++) textureCache_[missing[i].File] = uploaded[i];
            },
            command);
    }

    std::vector<GPUTexturePtr> result;
    result.reserve(textures.size());
    for (const auto& texture : textures) result.push_back(textureCache_.at(texture.File));
    return result;
}

void LotRenderer::LoadScene(const std::string& path) {
    auto [scene, pixelRoot] = LotScene::LoadMetadataWithRoot(path);
    if (pixelRoot != sceneRoot_) textureCache_.clear();
    sceneRoot_ = pixelRoot;

    GPU.BatchingUploads([&] {
        sceneTextures_ = LoadTextures(scene.Textures, nullptr);
        scene_ = std::move(scene);

        terrainBuffer_ = scene_->TerrainVertices ? MakeTerrain(*scene_->TerrainVertices, TerrainDepth(*scene_)) : nullptr;
        surroundingsTerrain_ = nullptr;
        surroundingsRoads_.clear();
        surroundingsDecorations_.clear();
        surroundingsMargin_ = 0;
        static const std::vector<LotScene::Mesh> none;
        const auto& meshes = scene_->Meshes ? *scene_->Meshes : none;
        meshSlices_ = MakeCombinedMeshes(meshes, &floorDepth_);
        meshBounds_ = ComputeMeshBounds(meshes);

        staticTextureCount_ = scene_->Textures.size();
        staticSprites_.clear();
        for (const auto& sprite : scene_->Sprites)
            if (sprite.ObjectID.value_or(0) == 0) staticSprites_.push_back(sprite);
        staticMeshes_.clear();
        staticMeshSlices_.clear();
        for (std::size_t i = 0; i < meshes.size(); i++) {
            if (meshes[i].ObjectID != 0) continue;
            staticMeshes_.push_back(meshes[i]);
            staticMeshSlices_.push_back(meshSlices_[i]);
        }

        UpdateDrawLists();
    });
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
    if (textureCache_.size() > staticTextureCount_ + 1024) textureCache_.clear();
    const auto appended = LoadTextures(frame.Textures, command);
    sceneTextures_.resize(staticTextureCount_);
    sceneTextures_.insert(sceneTextures_.end(), appended.begin(), appended.end());

    auto& scene = *scene_;
    scene.Textures.resize(staticTextureCount_);
    scene.Textures.insert(scene.Textures.end(), frame.Textures.begin(), frame.Textures.end());
    scene.Sprites = staticSprites_;
    scene.Sprites.insert(scene.Sprites.end(), frame.Sprites.begin(), frame.Sprites.end());
    auto meshes = staticMeshes_;
    meshes.insert(meshes.end(), frame.Meshes.begin(), frame.Meshes.end());
    scene.Meshes = std::move(meshes);
    scene.CensorRects = frame.CensorRects;
    scene.NonInteractiveObjectIds = frame.NonInteractiveObjectIds;
    if (frame.Lighting) scene.Lighting = frame.Lighting;

    meshSlices_ = staticMeshSlices_;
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
    SDL_FColor clear{0.0f, 0.0f, static_cast<float>(std::pow((82.0 / 255.0 + 0.055) / 1.055, 2.4)), 1.0f};
    if (scene_ && scene_->Lighting && scene_->Lighting->Backdrop) {
        const auto& backdrop = *scene_->Lighting->Backdrop;
        const auto linear = [](std::uint8_t value) {
            return static_cast<float>(std::pow((value / 255.0 + 0.055) / 1.055, 2.4));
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

void LotRenderer::Encode(SDL_GPUCommandBuffer* command, const GPUTexture& color, const GPUTexture& depth,
                         const GPUTexture* msaaColor, const GPUTexture* msaaDepth) {
    const Base::Vector2 canvas{static_cast<float>(color.Width), static_cast<float>(color.Height)};
    const bool useMsaa = msaaColor && msaaDepth && msaaColor->Width == color.Width &&
                         msaaColor->Height == color.Height && msaaDepth->Width == depth.Width &&
                         msaaDepth->Height == depth.Height && msaaColor->SampleCount > SDL_GPU_SAMPLECOUNT_1 &&
                         msaaColor->SampleCount == msaaDepth->SampleCount;
    ApplyPendingAnimation(command);
    UpdateSurroundings(canvas, command);
    auto* pass = BeginPass(command, useMsaa ? *msaaColor : color, useMsaa ? *msaaDepth : depth,
                           useMsaa ? &color : nullptr);
    try {
        EncodeLot(pass, command, canvas, useMsaa ? msaaColor->SampleCount : SDL_GPU_SAMPLECOUNT_1);
    } catch (...) {
        SDL_EndGPURenderPass(pass);
        throw;
    }
    SDL_EndGPURenderPass(pass);
}

}  // namespace SimsSDL
