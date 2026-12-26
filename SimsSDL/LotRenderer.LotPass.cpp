// LotRenderer.LotPass.cs: the lot itself, in the order the sprites and meshes are drawn.
#include <bit>
#include <cmath>
#include <map>

#include "SimsSDL/Core/CachedPow.hpp"
#include "SimsSDL/LotRenderer.hpp"
#include "SimsSDL/GL1Macros.hpp"  // after every other include

namespace SimsSDL {

namespace {

float SrgbChannelToLinear(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.04045f ? c / 12.92f : CachedPow((c + 0.055f) / 1.055f, 2.4f);
}

bool IsTranslucentAvatarMesh(const LotScene::Mesh& mesh) {
    return mesh.ObjectID > 0 && mesh.Unlit != true && !mesh.Roof && mesh.Tint && mesh.Tint->size() == 4 &&
           (*mesh.Tint)[3] < 0.999f;
}

// The vertex shader reads the first vertex of the slice out of DepthInterval.x.
Base::Vector4 FirstVertex(std::uint32_t first) { return {std::bit_cast<float>(first), 0, 0, 0}; }

SDL_Rect FullScissor(Base::Vector2 canvas) {
    return {0, 0, static_cast<int>(canvas.X), static_cast<int>(canvas.Y)};
}

}  // namespace

void LotRenderer::EncodeLot(SDL_GPURenderPass* pass, SDL_GPUCommandBuffer* command, Base::Vector2 canvas,
                            SDL_GPUSampleCount sampleCount) {
    const auto viewport = Viewport(canvas);
    if (!viewport) return;
    const LotScene& scene = *scene_;
    const float scale = viewport->Scale;
    const auto origin = viewport->Origin;

    const LotZoom zoom = EffectiveVisualZoom();
    const LotZoom assetZoom = AssetZoomForScale(scale);
    const float artTexelScale = scale / Factor(assetZoom);
    const bool settledIntegerUi = std::abs(artTexelScale - std::round(artTexelScale)) <= 1e-4f;
    auto* artSampler = settledIntegerUi ? GPU.PixelSampler : GPU.Sampler;
    auto* spriteSampler = AntiAliasedSprites ? GPU.Sampler : artSampler;
    auto* colorSpriteSampler = AntiAliasedSprites && artTexelScale < 0.99f ? GPU.AnisoSampler : spriteSampler;

    const auto scissor = FullScissor(canvas);
    const float clipRight = canvas.X, clipBottom = canvas.Y;
    SDL_SetGPUScissor(pass, &scissor);

    const auto outside = [&](float x0, float y0, float x1, float y1) {
        return origin.X + x1 * scale < 0 || origin.Y + y1 * scale < 0 || origin.X + x0 * scale >= clipRight ||
               origin.Y + y0 * scale >= clipBottom;
    };
    const auto onScreen = [&](const Base::Vector4& rect) {
        return Base::Vector4{origin.X + rect.X * scale, origin.Y + rect.Y * scale, rect.Z * scale, rect.W * scale};
    };
    const Base::Vector4 lotTransform{origin.X, origin.Y, scale, scale};

    SDL_GPUGraphicsPipeline* currentPipeline = nullptr;
    std::pair<SDL_GPUTexture*, SDL_GPUSampler*> currentSingle{};
    std::pair<SDL_GPUTextureSamplerBinding, SDL_GPUTextureSamplerBinding> currentDual{};
    SDL_GPUBuffer* currentVertexBuffer = nullptr;

    const auto bind = [&](GPUContext::Program program, GPUContext::DepthMode depth) {
        auto* pipeline = GPU.Pipeline(program, depth, sampleCount);
        if (pipeline == currentPipeline) return;
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        currentPipeline = pipeline;
        currentSingle = {};
        currentDual = {};
    };
    const auto bindTexture = [&](const GPUTexture& texture, SDL_GPUSampler* sampler) {
        if (currentSingle.first == texture.Handle && currentSingle.second == sampler) return;
        const SDL_GPUTextureSamplerBinding binding{texture.Handle, sampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        currentSingle = {texture.Handle, sampler};
        currentDual = {};
    };
    const auto bindTextures = [&](const GPUTexture& first, SDL_GPUSampler* firstSampler, const GPUTexture& second,
                                  SDL_GPUSampler* secondSampler) {
        if (currentDual.first.texture == first.Handle && currentDual.first.sampler == firstSampler &&
            currentDual.second.texture == second.Handle && currentDual.second.sampler == secondSampler)
            return;
        const SDL_GPUTextureSamplerBinding bindings[2]{{first.Handle, firstSampler}, {second.Handle, secondSampler}};
        SDL_BindGPUFragmentSamplers(pass, 0, bindings, 2);
        currentDual = {bindings[0], bindings[1]};
        currentSingle = {};
    };
    const auto bindVertices = [&](const GPUBuffer& buffer) {
        if (currentVertexBuffer == buffer.Handle) return;
        currentVertexBuffer = buffer.Handle;
        SDL_BindGPUVertexStorageBuffers(pass, 0, &currentVertexBuffer, 1);
    };
    const auto draw = [&](const Quad& quad, std::uint32_t vertexCount) {
        SDL_PushGPUVertexUniformData(command, 0, &quad, sizeof(Quad));
        SDL_DrawGPUPrimitives(pass, vertexCount, 1, 0, 0);
    };
    const auto texture = [&](int index) -> const GPUTexture* {
        return index >= 0 && index < static_cast<int>(sceneTextures_.size())
                   ? sceneTextures_[static_cast<std::size_t>(index)].get()
                   : nullptr;
    };

    const auto drawGrid = [&](const GPUBufferPtr& grid) {
        if (!ShowsPlacement || !grid) return;
        bind(GPUContext::Program::Placement, GPUContext::DepthMode::Flat);
        bindVertices(*grid);
        draw(Quad(lotTransform, canvas), static_cast<std::uint32_t>(grid->Count));
    };

    const auto drawGround = [&] {
        const auto outsideTint = EffectiveOutsideTint();
        for (const auto* terrain : {&surroundingsTerrain_, &terrainBuffer_}) {
            if (!*terrain) continue;
            Quad transform(lotTransform, canvas);
            if (scene.ViewingBasement()) {
                transform.Rect.Y += 2.95f * 40.0f * scale;  // PlacementPreview.StoryLiftPerLevel
            }
            transform.Tint = outsideTint;
            if (scene.ViewingBasement() && terrain == &surroundingsTerrain_)
                transform.Tint = {outsideTint.X * 0.5f, outsideTint.Y * 0.3f, outsideTint.Z * 0.45f, outsideTint.W};
            transform.UvRect = {static_cast<float>(TerrainDetail), static_cast<float>(zoom), 0.0f, 0.0f};
            bind(GPUContext::Program::Terrain, GPUContext::DepthMode::Flat);
            bindVertices(**terrain);
            draw(transform, static_cast<std::uint32_t>((*terrain)->Count));
        }

        if (scene.ViewingBasement()) {
            return;
        }
        auto* roadSampler = settledIntegerUi ? artSampler : GPU.AnisoSampler;
        for (const auto& [road, slice] : surroundingsRoads_) {
            const auto* image = texture(road.TextureFor(assetZoom));
            if (!image || image->Format == SDL_GPU_TEXTUREFORMAT_R8_UNORM) continue;
            bind(GPUContext::Program::Surface, GPUContext::DepthMode::Flat);
            bindTexture(*image, roadSampler);
            bindVertices(*slice.Buffer);
            Quad transform(lotTransform, canvas);
            transform.Tint = outsideTint;
            transform.DepthInterval = FirstVertex(slice.FirstVertex);
            draw(transform, slice.VertexCount);
        }
        drawGrid(buildGridLevel1_);
    };

    // The second story's grid and the foundations' go in among the sprites, once, or else last.
    bool drewLevel2Grid = false, drewFoundationGrid = false;
    bool drewFloorBrush = false;
    const auto drawFloorBrush = [&] {
        if (!ShowsPlacement || drewFloorBrush || !floorBrushBuffer_ || !floorBrushTexture_) return;
        drewFloorBrush = true;
        bind(GPUContext::Program::Surface, GPUContext::DepthMode::Flat);
        bindTexture(*floorBrushTexture_, artSampler);
        bindVertices(*floorBrushBuffer_);
        Quad transform(lotTransform, canvas);
        transform.Tint = {1.0f, 1.0f, 1.0f, 1.0f};
        draw(transform, static_cast<std::uint32_t>(floorBrushBuffer_->Count));
    };
    const auto drawLevel2Grid = [&] {
        if (drewLevel2Grid || scene.SelectedLevel() < 2) return;
        drewLevel2Grid = true;
        drawGrid(buildGridLevel2_);
    };
    const auto drawFoundationGrid = [&] {
        if (drewFoundationGrid) return;
        drewFoundationGrid = true;
        drawGrid(buildGridFoundation_);
    };

    // Floor shadows are only drawn while the game is live.
    const bool floorShadows = ShadowsEnabled && LiveMode && scale >= 0.22f;
    const auto drawShadow = [&](const LotScene::ZoomImage& shadow, float x, float y, float opacity) {
        const Base::Vector4 rect{x + shadow.X, y + shadow.Y, shadow.Width, shadow.Height};
        const auto* image = texture(shadow.Texture);
        if (!image || outside(rect.X, rect.Y, rect.X + rect.Z, rect.Y + rect.W)) return;
        bind(GPUContext::Program::Sprite, GPUContext::DepthMode::Flat);
        bindTexture(*image, colorSpriteSampler);
        Quad quad(onScreen(rect), canvas, false, opacity);
        quad.DepthInterval = {0, 0, 0, 1};
        quad.Tint = {opacity, opacity, opacity, opacity};
        draw(quad, 6);
    };

    const auto drawSprite = [&](const LotScene::Sprite& source, SpritePassMode passMode) {
        if (scene.RoofsVisible == true && source.Junction && !source.Junction->Down && source.Junction->Roofed) return;
        if (zoom == LotZoom::Far && source.HideAtFarZoom == true) return;
        const bool painting = ShowsPlacement && source.Wall && wallPaint_.Data;
        if (passMode == SpritePassMode::EdgeFringe && !source.DepthTexture && !painting) return;

        // A wall under the wallpaper brush shows the preview's sprite instead.
        const LotScene::Sprite* shown = &source;
        const std::vector<GPUTexturePtr>* colors = &sceneTextures_;
        Base::Vector2 offset;
        if (painting) {
            if (const auto found = wallPaintByWall_.find(KeyOf(*source.Wall)); found != wallPaintByWall_.end()) {
                shown = &wallPaint_.Data->Scene.Sprites[found->second];
                colors = &wallPaint_.Textures;
                offset = {wallPaint_.Data->X, wallPaint_.Data->Y};
            }
        }
        const LotScene::Sprite& sprite = *shown;

        int colorIndex = sprite.Texture;
        std::optional<int> depthIndex = sprite.DepthTexture;
        Base::Vector4 rect{sprite.X + offset.X, sprite.Y + offset.Y, sprite.Width, sprite.Height};
        if (const auto* image = sprite.Image(assetZoom)) {
            colorIndex = image->Texture;
            depthIndex = image->DepthTexture;
            rect = {sprite.X + offset.X + image->X, sprite.Y + offset.Y + image->Y, image->Width, image->Height};
        }
        if (passMode == SpritePassMode::EdgeFringe && !depthIndex) return;
        if (outside(rect.X, rect.Y, rect.X + rect.Z, rect.Y + rect.W)) return;
        if (scale < 0.22f && !sprite.Wall && !sprite.ArchitectureDepth && !sprite.Junction &&
            std::max(rect.Z, rect.W) * scale < (scale < 0.14f ? 3.5f : 2.2f))
            return;

        const auto* colorTex = colorIndex >= 0 && colorIndex < static_cast<int>(colors->size())
                                   ? (*colors)[static_cast<std::size_t>(colorIndex)].get()
                                   : nullptr;
        if (!colorTex || colorTex->Format == SDL_GPU_TEXTUREFORMAT_R8_UNORM) return;
        const auto screenRect = onScreen(rect);
        const auto tint = EffectiveRoomTint(sprite.Room);

        if (!depthIndex) {
            bind(GPUContext::Program::Sprite, GPUContext::DepthMode::Flat);
            bindTexture(*colorTex, colorSpriteSampler);
            Quad quad(screenRect, canvas, sprite.Flip);
            quad.DepthInterval = {0, 0, 8.0f / 31.0f, SpriteCoreModeFlag()};
            quad.Tint = tint;
            draw(quad, 6);
            return;
        }

        const auto* depthTex = *depthIndex >= 0 && *depthIndex < static_cast<int>(colors->size())
                                   ? (*colors)[static_cast<std::size_t>(*depthIndex)].get()
                                   : nullptr;
        if (!depthTex) return;
        const float depthNear = sprite.DepthNear.value_or(0.0f);
        const float depthFar = sprite.DepthFar.value_or(0.0f);
        const auto drawDepthSprite = [&](GPUContext::DepthMode mode, Base::Vector4 interval) {
            bind(GPUContext::Program::SpriteDepth, mode);
            bindTextures(*colorTex, colorSpriteSampler, *depthTex, GPU.PixelSampler);
            Quad quad(screenRect, canvas, sprite.Flip);
            quad.DepthInterval = interval;
            quad.Tint = tint;
            draw(quad, 6);
        };
        const float coreAlphaCutoff = scale < 0.14f ? 0.45f : 0.985f;
        if (passMode == SpritePassMode::EdgeFringe) {
            const Base::Vector4 interval{depthNear, depthFar, -0.985f, SpriteFringeModeFlag()};
            drawDepthSprite(GPUContext::DepthMode::Mesh, interval);
            drawDepthSprite(GPUContext::DepthMode::MeshEdge, {depthNear, depthFar, 1.985f, interval.W});
        } else {
            drawDepthSprite(GPUContext::DepthMode::Mesh,
                            {depthNear, depthFar, coreAlphaCutoff,
                             passMode == SpritePassMode::OpaqueCore ? SpriteCoreModeFlag() : 0.0f});
        }
    };

    const auto itemGroup = [&](SceneDrawItem item) -> std::pair<int, int> {
        const auto index = static_cast<std::size_t>(item.Index);
        if (item.IsSprite())
            return {scene.Sprites[index].Level.value_or(1), scene.Sprites[index].Layer.value_or(0)};
        return {(*scene.Meshes)[index].Level.value_or(1), (*scene.Meshes)[index].Layer.value_or(1)};
    };

    // Consecutive meshes with the same state and adjoining vertices draw together.
    struct MeshBatch {
        GPUContext::Program Program;
        GPUContext::DepthMode Depth;
        const GPUTexture* Texture;
        SDL_GPUSampler* Sampler;
        const GPUBuffer* Buffer;
        Base::Vector4 Tint;
        float UVRectX;
        Base::Vector3 SunDir;
        std::uint32_t FirstVertex, VertexCount;
    };
    std::optional<MeshBatch> pending;
    const auto flushMesh = [&] {
        if (!pending) return;
        Quad transform(lotTransform, canvas);
        transform.Tint = pending->Tint;
        transform.DepthInterval = FirstVertex(pending->FirstVertex);
        transform.UvRect = {pending->UVRectX, pending->SunDir.X, pending->SunDir.Y, pending->SunDir.Z};
        bind(pending->Program, pending->Depth);
        bindTexture(*pending->Texture, pending->Sampler);
        bindVertices(*pending->Buffer);
        draw(transform, pending->VertexCount);
        pending.reset();
    };
    const auto roofSunDir = Base::Normalize(Base::Vector3{0.75f, 0.55f, -0.35f});

    const auto queueMesh = [&](std::size_t index) {
        if (index < meshBounds_.size()) {
            const auto b = meshBounds_[index];
            if (outside(b.X, b.Y, b.Z, b.W)) return;
        }
        if (index >= meshSlices_.size() || !meshSlices_[index]) return;
        const auto& slice = *meshSlices_[index];
        const auto& mesh = (*scene.Meshes)[index];
        if (IsTranslucentAvatarMesh(mesh)) return;

        const bool unlit = mesh.Unlit == true;
        const bool flat = unlit && mesh.Raised != true &&
                          (!mesh.Floor || (mesh.Floor->Pattern != 65535 && mesh.Level.value_or(1) == 1));
        const bool roofEdge = mesh.Roof && mesh.Roof->Part == "edge";
        const auto depthMode = flat       ? GPUContext::DepthMode::Flat
                               : roofEdge ? GPUContext::DepthMode::MeshEdge
                                          : GPUContext::DepthMode::Mesh;
        const auto* tex = texture(mesh.TextureFor(assetZoom));
        if (!tex || tex->Format == SDL_GPU_TEXTUREFORMAT_R8_UNORM) return;
        auto* sampler = mesh.Roof && mesh.Roof->Part == "gable"
                            ? (settledIntegerUi && assetZoom == LotZoom::Near ? GPU.PixelRepeatSampler : GPU.RoofSampler)
                        : mesh.Roof && !roofEdge ? GPU.RoofSampler
                        : mesh.Floor             ? (settledIntegerUi ? artSampler : GPU.AnisoSampler)
                                                 : GPU.AnisoSampler;
        auto tint = EffectiveRoomTint(mesh.Room);
        if (mesh.Tint && mesh.Tint->size() == 4) {
            const auto& m = *mesh.Tint;
            tint = {tint.X * m[0], tint.Y * m[1], tint.Z * m[2], tint.W * m[3]};
        }
        const float uvX = !unlit && mesh.Roof                     ? (mesh.Roof->Part == "gable" ? 1.0f : 2.0f)
                          : !unlit && CharacterDetail == 0        ? 1.0f
                                                                  : 0.0f;
        const auto sunDir = !unlit && mesh.Roof ? roofSunDir : Base::Vector3{};
        const auto program = unlit ? GPUContext::Program::Surface : GPUContext::Program::Avatar;

        if (pending && pending->Program == program && pending->Depth == depthMode && pending->Texture == tex &&
            pending->Sampler == sampler && pending->Buffer == slice.Buffer.get() && pending->Tint == tint &&
            pending->UVRectX == uvX && pending->SunDir == sunDir &&
            pending->FirstVertex + pending->VertexCount == slice.FirstVertex) {
            pending->VertexCount += slice.VertexCount;
            return;
        }
        flushMesh();
        pending = MeshBatch{program, depthMode, tex,    sampler,           slice.Buffer.get(),
                            tint,    uvX,       sunDir, slice.FirstVertex, slice.VertexCount};
    };

    // The trees around the lot sort in among the ground story's furniture.
    const bool decorate = !surroundingsDecorations_.empty() && !scene.ViewingBasement();
    bool drewSurroundingsShadows = !decorate, drewSurroundingsSprites = !decorate;
    const auto outsideLight = LightingEnabled && scene.Lighting ? scene.Lighting->Outside.Multiplier().X : 1.0f;
    const float surroundingsShadowOpacity = std::clamp((outsideLight - 0.35f) / 0.65f, 0.20f, 1.0f);
    const auto drawSurroundingsShadows = [&] {
        drewSurroundingsShadows = true;
        if (!floorShadows) return;
        for (const auto& sprite : surroundingsDecorations_)
            if (const auto* shadow = sprite.FloorShadowImage(zoom))
                drawShadow(*shadow, sprite.X, sprite.Y, surroundingsShadowOpacity);
    };
    const auto drawAllDecorations = [&] {
        drewSurroundingsSprites = true;
        bool anyDepth = false;
        for (const auto& sprite : surroundingsDecorations_) {
            anyDepth = anyDepth || sprite.DepthTexture.has_value();
            drawSprite(sprite, SpritePassMode::OpaqueCore);
        }
        if (anyDepth && scale >= 0.14f)
            for (const auto& sprite : surroundingsDecorations_) drawSprite(sprite, SpritePassMode::EdgeFringe);
    };
    const auto itemSortDepth = [&](SceneDrawItem item) {
        const auto index = static_cast<std::size_t>(item.Index);
        return item.IsSprite() ? scene.Sprites[index].Depth.value_or(static_cast<float>(item.Index))
                               : (*scene.Meshes)[index].Depth;
    };

    int lastShadowLevel = 0;
    // A basement that is not being viewed goes first, under the ground.
    for (int phase = 0; phase < 2; phase++) {
        const bool buriedPhase = phase == 0;
        const auto& items = buriedPhase ? buriedItems_ : drawItems_;
        if (!buriedPhase) {
            if (!buriedItems_.empty()) {
                const auto [resetBuffer, resetTexture] = DepthResetQuad();
                bind(GPUContext::Program::Surface, GPUContext::DepthMode::DepthReset);
                bindTexture(*resetTexture, GPU.PixelSampler);
                bindVertices(*resetBuffer);
                draw(Quad({0, 0, canvas.X, canvas.Y}, canvas), static_cast<std::uint32_t>(resetBuffer->Count));
            }
            drawGround();
        }

        std::size_t sliceStart = 0;
        while (sliceStart < items.size()) {
            const auto [level, layer] = itemGroup(items[sliceStart]);
            std::size_t sliceEnd = sliceStart + 1;
            while (sliceEnd < items.size() && itemGroup(items[sliceEnd]) == std::pair{level, layer}) sliceEnd++;

            const int elevation = LotScene::Elevation(level), viewed = LotScene::Elevation(scene.SelectedLevel());
            if (!buriedPhase && (elevation >= viewed || (elevation == viewed - 1 && layer >= 2))) drawLevel2Grid();
            if (!buriedPhase && (level > 1 || layer >= 1)) drawFoundationGrid();
            if (!buriedPhase && (elevation > viewed || (elevation == viewed && layer >= 1))) drawFloorBrush();

            if (!buriedPhase && layer >= 1 && lastShadowLevel < level) {
                lastShadowLevel = level;
                if (!drewSurroundingsShadows) drawSurroundingsShadows();
                if (floorShadows) {
                    for (const int index : activeShadowSpriteIndices_) {
                        const auto& sprite = scene.Sprites[static_cast<std::size_t>(index)];
                        if (sprite.Level.value_or(1) != level) continue;
                        if (const auto* shadow = sprite.FloorShadowImage(zoom))
                            drawShadow(*shadow, sprite.X, sprite.Y, 1.0f);
                    }
                    if (scene.Meshes)
                        for (const auto& mesh : *scene.Meshes)
                            if (const auto* shadow = mesh.FloorShadowImage(zoom); shadow && mesh.Level.value_or(1) == level)
                                drawShadow(*shadow, 0, 0, 1.0f);
                }
            }

            const bool interleave = !drewSurroundingsSprites && level == 1 && layer == 1;
            if (!drewSurroundingsSprites && !buriedPhase && (level > 1 || (level == 1 && layer > 1)))
                drawAllDecorations();

            bool hasDepthSprites = false;
            std::size_t next = 0;
            const auto drawDecorationsUpTo = [&](std::optional<float> depth, SpritePassMode mode) {
                while (next < surroundingsDecorations_.size() &&
                       (!depth || surroundingsDecorations_[next].Depth.value_or(0.0f) <= *depth)) {
                    const auto& sprite = surroundingsDecorations_[next++];
                    if (mode != SpritePassMode::EdgeFringe) {
                        flushMesh();
                        hasDepthSprites = hasDepthSprites || sprite.DepthTexture.has_value();
                    }
                    drawSprite(sprite, mode);
                }
            };
            for (std::size_t i = sliceStart; i < sliceEnd; i++) {
                const auto item = items[i];
                if (interleave) drawDecorationsUpTo(itemSortDepth(item), SpritePassMode::OpaqueCore);
                if (item.IsSprite()) {
                    flushMesh();
                    const auto& sprite = scene.Sprites[static_cast<std::size_t>(item.Index)];
                    hasDepthSprites = hasDepthSprites || sprite.DepthTexture.has_value();
                    drawSprite(sprite, SpritePassMode::OpaqueCore);
                } else {
                    queueMesh(static_cast<std::size_t>(item.Index));
                }
            }
            flushMesh();
            if (interleave) {
                drawDecorationsUpTo(std::nullopt, SpritePassMode::OpaqueCore);
                drewSurroundingsSprites = true;
            }

            // The soft edges of depth sprites go over the whole group's opaque cores.
            if (hasDepthSprites && scale >= 0.14f) {
                next = 0;
                for (std::size_t i = sliceStart; i < sliceEnd; i++) {
                    if (interleave) drawDecorationsUpTo(itemSortDepth(items[i]), SpritePassMode::EdgeFringe);
                    if (items[i].IsSprite())
                        drawSprite(scene.Sprites[static_cast<std::size_t>(items[i].Index)], SpritePassMode::EdgeFringe);
                }
                if (interleave) drawDecorationsUpTo(std::nullopt, SpritePassMode::EdgeFringe);
            }
            sliceStart = sliceEnd;
        }
    }

    if (!drewSurroundingsShadows) drawSurroundingsShadows();
    if (!drewSurroundingsSprites) drawAllDecorations();
    drawLevel2Grid();
    drawFoundationGrid();
    drawFloorBrush();

    EncodeTranslucentAvatars(pass, command, canvas, *viewport, sampleCount);
    EncodePlacementTail(pass, command, canvas, *viewport, sampleCount);
}

// The footprint and the ghosts go over everything on the lot.
void LotRenderer::EncodePlacementTail(SDL_GPURenderPass* pass, SDL_GPUCommandBuffer* command, Base::Vector2 canvas,
                                      const SceneViewport& viewport, SDL_GPUSampleCount sampleCount) {
    const float scale = viewport.Scale;
    const auto origin = viewport.Origin;
    const LotZoom zoom = EffectiveVisualZoom();
    const float artTexelScale = scale / Factor(AssetZoomForScale(scale));
    auto* artSampler = std::abs(artTexelScale - std::round(artTexelScale)) <= 1e-4f ? GPU.PixelSampler : GPU.Sampler;

    const auto bind = [&](GPUContext::Program program) {
        SDL_BindGPUGraphicsPipeline(pass, GPU.Pipeline(program, GPUContext::DepthMode::Flat, sampleCount));
    };
    const auto draw = [&](const Quad& quad, std::uint32_t vertexCount) {
        SDL_PushGPUVertexUniformData(command, 0, &quad, sizeof(Quad));
        SDL_DrawGPUPrimitives(pass, vertexCount, 1, 0, 0);
    };
    const auto drawFootprint = [&](const GPUBufferPtr& buffer) {
        if (!ShowsPlacement || !buffer) return;
        bind(GPUContext::Program::Placement);
        SDL_BindGPUVertexStorageBuffers(pass, 0, &buffer->Handle, 1);
        draw(Quad({origin.X, origin.Y, scale, scale}, canvas), static_cast<std::uint32_t>(buffer->Count));
    };
    const auto drawGhost = [&](const Ghost& held, float opacity, std::optional<Base::Vector2> tip) {
        const auto& ghost = *held.Data;
        bind(GPUContext::Program::Ghost);
        Base::Vector2 shift;
        if (tip && !ghost.Scene.Sprites.empty()) {
            const auto& brush = ghost.Scene.Sprites.front();
            Base::Vector4 rect{brush.X, brush.Y, brush.Width, brush.Height};
            if (const auto* image = brush.Image(zoom))
                rect = {brush.X + image->X, brush.Y + image->Y, image->Width, image->Height};
            const float tipX = ghost.X + rect.X + (brush.Flip ? 0.12f : 0.88f) * rect.Z;
            const float tipY = ghost.Y + rect.Y + 0.1f * rect.W;
            shift = *tip - Base::Vector2{origin.X + tipX * scale, origin.Y + tipY * scale};
        }
        for (const auto& sprite : ghost.Scene.Sprites) {
            int texture = sprite.Texture;
            Base::Vector4 rect{sprite.X, sprite.Y, sprite.Width, sprite.Height};
            if (const auto* image = sprite.Image(zoom)) {
                texture = image->Texture;
                rect = {sprite.X + image->X, sprite.Y + image->Y, image->Width, image->Height};
            }
            if (texture < 0 || texture >= static_cast<int>(held.Textures.size()) ||
                !held.Textures[static_cast<std::size_t>(texture)])
                continue;
            const SDL_GPUTextureSamplerBinding binding{held.Textures[static_cast<std::size_t>(texture)]->Handle,
                                                       artSampler};
            SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
            Quad quad({origin.X + (ghost.X + rect.X) * scale + shift.X, origin.Y + (ghost.Y + rect.Y) * scale + shift.Y,
                       rect.Z * scale, rect.W * scale},
                      canvas, sprite.Flip, opacity);
            quad.DepthInterval = {0.0f, 0.0f, 0.0f, SpriteCoreModeFlag()};
            draw(quad, 6);
        }
    };

    drawFootprint(placementBuffer_);
    if (ShowsGhost && placementGhost_.Data) drawGhost(placementGhost_, 0.6f, std::nullopt);
    drawFootprint(upperPlacementBuffer_);
    if (ShowsBuildCursor && buildCursor_.Data) drawGhost(buildCursor_, 1.0f, BuildCursorTip);
}

// Ghosts: a depth pass for the frontmost surface, then colour where the depth is equal, so inner limbs never
// blend twice.
void LotRenderer::EncodeTranslucentAvatars(SDL_GPURenderPass* pass, SDL_GPUCommandBuffer* command,
                                           Base::Vector2 canvas, const SceneViewport& viewport,
                                           SDL_GPUSampleCount sampleCount) {
    const LotScene& scene = *scene_;
    if (!scene.Meshes) return;
    const float scale = viewport.Scale;
    const auto origin = viewport.Origin;

    std::vector<std::vector<std::size_t>> groups;
    std::map<int, std::size_t> groupByObject;
    for (const auto item : drawItems_) {
        if (item.IsSprite()) continue;
        const auto index = static_cast<std::size_t>(item.Index);
        if (index >= meshSlices_.size() || !meshSlices_[index]) continue;
        const auto& mesh = (*scene.Meshes)[index];
        if (!IsTranslucentAvatarMesh(mesh)) continue;
        const auto b = meshBounds_[index];
        if (origin.X + b.Z * scale < 0 || origin.Y + b.W * scale < 0 || origin.X + b.X * scale >= canvas.X ||
            origin.Y + b.Y * scale >= canvas.Y)
            continue;
        const auto [entry, added] = groupByObject.try_emplace(mesh.ObjectID, groups.size());
        if (added) groups.emplace_back();
        groups[entry->second].push_back(index);
    }
    if (groups.empty()) return;

    auto* prepass = GPU.Pipeline(GPUContext::Program::Avatar, GPUContext::DepthMode::MeshDepthPrepass, sampleCount);
    auto* colour = GPU.Pipeline(GPUContext::Program::Avatar, GPUContext::DepthMode::MeshEqual, sampleCount);
    const LotZoom zoom = EffectiveVisualZoom();

    const auto drawGroup = [&](const std::vector<std::size_t>& indices, bool colourSubpass) {
        for (const auto index : indices) {
            const auto& mesh = (*scene.Meshes)[index];
            const auto& slice = *meshSlices_[index];
            const int textureIndex = mesh.TextureFor(zoom);
            if (textureIndex < 0 || textureIndex >= static_cast<int>(sceneTextures_.size())) continue;
            const SDL_GPUTextureSamplerBinding binding{sceneTextures_[static_cast<std::size_t>(textureIndex)]->Handle,
                                                       GPU.AnisoSampler};
            SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
            auto* buffer = slice.Buffer->Handle;
            SDL_BindGPUVertexStorageBuffers(pass, 0, &buffer, 1);

            Quad quad({origin.X, origin.Y, scale, scale}, canvas);
            if (colourSubpass) {
                const auto& m = *mesh.Tint;
                quad.Tint = {SrgbChannelToLinear(std::min(1.0f, m[0] * 1.5f)), SrgbChannelToLinear(m[1]),
                             SrgbChannelToLinear(std::min(1.0f, m[2] * 1.06f)),
                             std::pow(std::clamp(m[3], 0.0f, 1.0f), 1.6f)};
            }
            quad.UvRect = {1, 0, 1, 1};
            quad.DepthInterval = FirstVertex(slice.FirstVertex);
            SDL_PushGPUVertexUniformData(command, 0, &quad, sizeof(Quad));
            SDL_DrawGPUPrimitives(pass, slice.VertexCount, 1, 0, 0);
        }
    };
    for (const auto& group : groups) {
        SDL_BindGPUGraphicsPipeline(pass, prepass);
        drawGroup(group, false);
        SDL_BindGPUGraphicsPipeline(pass, colour);
        drawGroup(group, true);
    }
}

// The quads in order, in runs that share a texture.
GPUBufferPtr LotRenderer::PrepareOverlayBatch(SDL_GPUCommandBuffer* command, std::size_t split) {
    overlayBatchScratch_.clear();
    overlayRuns_.clear();
    for (std::size_t at = 0; at < Overlay.size(); at++) {
        const auto& item = Overlay[at];
        const int phase = at < split ? 0 : 1;
        const auto entry = uiTextures_.find(item.Texture.get());
        if (entry == uiTextures_.end() || !entry->second.Texture) continue;
        auto* texture = entry->second.Texture->Handle;
        const auto instance = static_cast<std::uint32_t>(overlayBatchScratch_.size());
        overlayBatchScratch_.push_back(
            {item.Rect, item.UV, {item.Opacity, item.Opacity, item.Opacity, item.Opacity}, {0.0f, item.Opacity, 1.0f, 1.0f}});
        if (!overlayRuns_.empty() && overlayRuns_.back().Phase == phase && overlayRuns_.back().Texture == texture)
            overlayRuns_.back().InstanceCount++;
        else
            overlayRuns_.push_back({phase, texture, instance, 1});
    }
    if (overlayBatchScratch_.empty()) return nullptr;

    auto& buffer = overlayBatchRing_[overlayBatchRingSlot_];
    overlayBatchRingSlot_ = (overlayBatchRingSlot_ + 1) & 3;
    const auto needed = static_cast<int>(overlayBatchScratch_.size());
    if (!buffer || buffer->Count < needed)
        buffer = GPU.MakeStorageBufferCapacity<SpriteBatchVertex>(
            std::max(256, static_cast<int>(std::bit_ceil(static_cast<unsigned>(needed)))));
    GPU.BatchingUploads(
        [&] { GPU.UploadIntoBuffer(*buffer, std::span<const SpriteBatchVertex>(overlayBatchScratch_)); }, command);
    return buffer;
}

void LotRenderer::EncodeOverlayRuns(int phase, const GPUBufferPtr& batch, SDL_GPURenderPass* pass, SDL_GPUCommandBuffer* command,
                                    Base::Vector2 canvas, SDL_GPUSampleCount sampleCount) {
    if (!batch || overlayRuns_.empty()) return;
    const SDL_Rect scissor{0, 0, static_cast<int>(canvas.X), static_cast<int>(canvas.Y)};
    SDL_SetGPUScissor(pass, &scissor);
    SDL_BindGPUGraphicsPipeline(
        pass, GPU.Pipeline(GPUContext::Program::SpriteBatch, GPUContext::DepthMode::Flat, sampleCount));
    SDL_GPUBuffer* storage = batch->Handle;
    SDL_BindGPUVertexStorageBuffers(pass, 0, &storage, 1);
    for (const auto& run : overlayRuns_) {
        if (run.Phase != phase) continue;
        const SDL_GPUTextureSamplerBinding binding{run.Texture, GPU.AnisoSampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        Quad quad({}, canvas);
        quad.DepthInterval = {std::bit_cast<float>(run.FirstInstance), 0.0f, 0.0f, 0.0f};
        SDL_PushGPUVertexUniformData(command, 0, &quad, sizeof(quad));
        SDL_DrawGPUPrimitives(pass, 6 * run.InstanceCount, 1, 0, 0);
    }
}

void LotRenderer::EncodePreview(const PreviewMeshes& preview, int key, Base::Vector4 rect, SDL_GPURenderPass* pass,
                                SDL_GPUCommandBuffer* command, Base::Vector2 canvas, SDL_GPUSampleCount sampleCount) {
    if (rect.Z <= 0.0f || rect.W <= 0.0f) return;
    const SDL_Rect scissor{static_cast<int>(std::max(0.0f, rect.X)), static_cast<int>(std::max(0.0f, rect.Y)),
                           static_cast<int>(rect.Z), static_cast<int>(rect.W)};
    SDL_SetGPUScissor(pass, &scissor);
    SDL_BindGPUGraphicsPipeline(pass, GPU.Pipeline(GPUContext::Program::Avatar, GPUContext::DepthMode::Mesh, sampleCount));

    Base::Vector4 drawRect;
    float turntableYaw = 0.0f;
    if (preview.Buffers.size() > 1) {
        const float widthSpan = key == 0 && previewTurntableActive_ && preview.MaxTurntableSpan > 0.0f
                                    ? preview.MaxTurntableSpan
                                    : static_cast<float>(preview.Bounds.Width);
        const float scale = std::min(rect.Z / std::max(widthSpan, 0.001f), rect.W);
        drawRect = {rect.X + rect.Z * 0.5f - scale * 0.5f, rect.Y + rect.W - scale, scale, scale};
        if (key == 0 && previewTurntableActive_) turntableYaw = PreviewTurntableYaw();
    } else {
        drawRect = rect;
    }

    for (std::size_t index = 0; index < preview.Buffers.size(); index++) {
        if (!preview.Buffers[index] || !preview.Buffers[index]->Handle || !preview.Textures[index]->Handle) continue;
        const SDL_GPUTextureSamplerBinding binding{preview.Textures[index]->Handle, GPU.AnisoSampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        auto* handle = preview.Buffers[index]->Handle;
        SDL_BindGPUVertexStorageBuffers(pass, 0, &handle, 1);
        Quad transform(drawRect, canvas);
        transform.DepthInterval = {0.0f, turntableYaw, 0.0f, 0.0f};
        SDL_PushGPUVertexUniformData(command, 0, &transform, sizeof(Quad));
        SDL_DrawGPUPrimitives(pass, static_cast<Uint32>(preview.VertexCounts[index]), 1, 0, 0);
    }
}

void LotRenderer::EncodePreviews(SDL_GPUCommandBuffer* command, const GPUTexture& color, const GPUTexture& depth,
                                 const GPUBufferPtr& overlayBatch) {
    const Base::Vector2 canvas{static_cast<float>(color.Width), static_cast<float>(color.Height)};
    SDL_GPUColorTargetInfo colorTarget{};
    colorTarget.texture = color.Handle;
    colorTarget.load_op = SDL_GPU_LOADOP_LOAD;
    colorTarget.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPUDepthStencilTargetInfo depthTarget{};
    depthTarget.texture = depth.Handle;
    depthTarget.clear_depth = 1.0f;
    depthTarget.load_op = SDL_GPU_LOADOP_CLEAR;
    depthTarget.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depthTarget.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depthTarget.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    auto* pass = SDL_BeginGPURenderPass(command, &colorTarget, 1, &depthTarget);
    if (!pass) throw SDLError("SDL_BeginGPURenderPass");
    for (const auto& [key, rect] : PreviewPlacement->second) {  // std::map: in key order
        if (const auto found = previews_.find(key); found != previews_.end())
            EncodePreview(found->second, key, rect, pass, command, canvas, SDL_GPU_SAMPLECOUNT_1);
    }
    EncodeOverlayRuns(1, overlayBatch, pass, command, canvas, SDL_GPU_SAMPLECOUNT_1);
    SDL_EndGPURenderPass(pass);
}

}  // namespace SimsSDL
