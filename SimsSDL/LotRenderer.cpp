#include <algorithm>
#include "SimsSDL/LotRenderer.hpp"

#include <cmath>
#include <filesystem>
#include <unordered_map>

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

void LotRenderer::LoadScene(const std::string& path) {
    auto [scene, pixelRoot] = LotScene::LoadMetadataWithRoot(path);
    auto pixels = LotScene::ReadPixelsFromResolvedRoot(scene.Textures, pixelRoot);

    // Textures that name the same file share one upload.
    std::unordered_map<std::string, std::size_t> byFile;
    std::vector<std::size_t> slot;
    std::vector<Base::Bytes> prepared;
    std::vector<GPUContext::Image> images;
    std::vector<bool> mipmapped;
    prepared.reserve(scene.Textures.size());
    for (std::size_t i = 0; i < scene.Textures.size(); i++) {
        const auto& texture = scene.Textures[i];
        const auto [entry, added] = byFile.try_emplace(texture.File, images.size());
        slot.push_back(entry->second);
        if (!added) continue;
        prepared.push_back(texture.IsDepth() ? std::move(pixels[i])
                                             : SpritePixels::PremultipliedSRGB(pixels[i], true, texture.Width,
                                                                               texture.Height));
        images.push_back({texture.Width, texture.Height, texture.IsDepth(), &prepared.back()});
        mipmapped.push_back(!texture.IsDepth() && (texture.Width > 1 || texture.Height > 1));
    }

    GPU.BatchingUploads([&] {
        const auto uploaded = GPU.UploadTextures(images, mipmapped);
        sceneTextures_.clear();
        for (const auto index : slot) sceneTextures_.push_back(uploaded[index]);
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
            const auto level = item.IsSprite() ? scene_->Sprites[index].Level : meshes[index].Level;
            if (!scene_->Buried(level.value_or(1))) break;
        }
        const auto end = drawItems_.begin() + static_cast<std::ptrdiff_t>(buried);
        buriedItems_.assign(drawItems_.begin(), end);
        drawItems_.erase(drawItems_.begin(), end);
    });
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
