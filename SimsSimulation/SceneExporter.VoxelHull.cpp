// SceneExporter.VoxelHull.cs
#include <algorithm>
#include <cmath>

#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsSimulation/EntityTransform.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using SimsEngine::Simulation::LotGeometry;

namespace {

float SmoothStep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

void FillBackHoles(std::vector<std::uint16_t>& front, std::vector<std::uint16_t>& back, int w, int h) {
    for (int y = 1; y < h - 1; y++) {
        const int row = y * w;
        for (int x = 1; x < w - 1; x++) {
            const int i = row + x;
            const int f = front[i];
            if (f == 0) continue;
            const int b = back[i];
            if (b == 0 || b >= f) {
                int best = b == 0 ? f : b;
                for (int dy = -1; dy <= 1; dy++) {
                    const int nr = (y + dy) * w;
                    for (int dx = -1; dx <= 1; dx++) {
                        const int nb = back[nr + x + dx];
                        if (nb != 0 && nb < best && (f - nb) <= 768) best = nb;
                    }
                }
                back[i] = static_cast<std::uint16_t>(best);
            }
        }
    }
}

std::vector<float> MakeGaussianKernel(float sigma, int radius) {
    std::vector<float> k(static_cast<std::size_t>(radius) * 2 + 1);
    const float inv2s2 = 1.0f / (2.0f * sigma * sigma);
    float sum = 0.0f;
    for (int i = -radius; i <= radius; i++) {
        const float w = std::exp(static_cast<float>(-(i * i)) * inv2s2);
        k[static_cast<std::size_t>(i + radius)] = w;
        sum += w;
    }
    for (auto& value : k) value /= sum;
    return k;
}

void BlurRegion(const std::vector<float>& src, std::vector<float>& tmp, std::vector<float>& dst, int size, int x0, int x1, int y0,
                int y1, const std::vector<float>& kernel, int radius) {
    const int bx0 = std::max(0, x0 - radius);
    const int bx1 = std::min(size - 1, x1 + radius);
    const int by0 = std::max(0, y0 - radius);
    const int by1 = std::min(size - 1, y1 + radius);
    for (int y = y0; y <= y1; y++) {
        const int row = y * size;
        for (int x = bx0; x <= bx1; x++) {
            float acc = 0.0f;
            for (int k = -radius; k <= radius; k++) {
                const int sx = std::clamp(x + k, 0, size - 1);
                acc += src[row + sx] * kernel[static_cast<std::size_t>(k + radius)];
            }
            tmp[row + x] = acc;
        }
    }
    for (int y = by0; y <= by1; y++) {
        const int row = y * size;
        for (int x = bx0; x <= bx1; x++) {
            float acc = 0.0f;
            for (int k = -radius; k <= radius; k++) {
                const int sy = std::clamp(y + k, 0, size - 1);
                acc += tmp[sy * size + x] * kernel[static_cast<std::size_t>(k + radius)];
            }
            dst[row + x] = acc;
        }
    }
}

}  // namespace

SceneExporter::OverheadMapRecord SceneExporter::BuildOrthoDepthMap(int lotSize, int cameraOrientation,
                                                                   const std::vector<VoxelStamp>& stamps,
                                                                   const std::function<float(float, float)>& elevation,
                                                                   const std::function<float(float, float)>& foundationLift) {
    const int cam0Orientation = cameraOrientation & 3;
    const int cam1Orientation = (cameraOrientation + 1) & 3;
    const LotCamera cam0(cam0Orientation, lotSize, lotSize);
    const LotCamera cam1(cam1Orientation, lotSize, lotSize);
    int maxStampLevel = 2;
    for (const auto& stamp : stamps) {
        const int lvl = stamp.Level;
        if (lvl > maxStampLevel && lvl <= LotGeometry::MaxSupportedStories) maxStampLevel = lvl;
    }
    const int aoRows = std::max(1, (maxStampLevel + 3) / 4);
    const int topMarginHalf = 64 + 256 * aoRows;
    const int offsetPxY = topMarginHalf * 2;
    const int mapWidth = lotSize * 32;
    const int aoSize = lotSize * 8;
    const int halfHeight = lotSize * 16 + 128 + 256 * aoRows;
    const int totalHeight = halfHeight * 2 + aoRows * aoSize;
    const int sliceLen = mapWidth * halfHeight;

    std::vector<std::uint16_t> front0(sliceLen), back0(sliceLen), front1(sliceLen), back1(sliceLen);
    const float mediumUnitHeight = static_cast<float>(std::sqrt(64 * 64 / 2.0) * std::cos(3.14159265358979323846 / 6));
    const int offsetPxX = lotSize * 32;

    std::vector<LotCamera> viewCams;
    for (int c = 0; c < 4; c++) viewCams.emplace_back(c, lotSize, lotSize);

    const int aoLen = aoSize * aoSize;
    std::vector<std::vector<std::uint8_t>> aoScales(static_cast<std::size_t>(maxStampLevel) + 1);
    std::vector<std::uint8_t> rawMaxZ(aoLen), rawMinZ(aoLen), rawS1MaxZ(aoLen), rawUpMinZ(aoLen);
    struct Trunk {
        float Cx, Cy;
        int Level;
    };
    std::vector<Trunk> treeTrunks;

    for (const auto& stamp : stamps) {
        const IffChunk* groupChunk = stamp.File->Find(ResourceType::Dgrp, stamp.GroupId);
        if (groupChunk == nullptr) continue;
        std::shared_ptr<const DrawGroup> group;
        try {
            group = CachedGroup(*stamp.File, *groupChunk);
        } catch (const ResourceFormatException&) {
            continue;
        }
        const int dynamicBase = (*stamp.Definition)[ObjdField::DynamicSpritesBaseId];
        const int dynamicCount = (*stamp.Definition)[ObjdField::NumDynamicSprites];
        const std::uint8_t stampScaleByte =
            static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::nearbyint(stamp.GroundAoScale * 255.0f)), 1, 255));
        const int clampedStampLevel = std::clamp(stamp.Level, 1, maxStampLevel);
        auto& levelScaleMap = aoScales[static_cast<std::size_t>(clampedStampLevel)];
        if (levelScaleMap.empty()) levelScaleMap.assign(static_cast<std::size_t>(aoLen), 0);
        float maxRelZ = 0.0f;
        double trunkSumX = 0.0;
        double trunkSumY = 0.0;
        int trunkCount = 0;

        for (int cam = 0; cam < 4; cam++) {
            const DrawGroupImage* image = SelectedImage(*group, stamp.Direction, cam, 2);
            if (image == nullptr || image->Sprites.empty()) continue;
            const LotCamera& viewCam = viewCams[static_cast<std::size_t>(cam)];
            const bool isNative0 = cam == cam0Orientation;
            const bool isNative1 = cam == cam1Orientation;

            for (const auto& sprite : image->Sprites) {
                const std::vector<std::int16_t>* flags = stamp.DynamicSpriteFlags ? &*stamp.DynamicSpriteFlags : nullptr;
                if (!DynamicSpriteVisible(sprite.SpriteId, dynamicBase, dynamicCount, flags)) continue;
                const DgrpPart part = ReadDgrpPart(*stamp.File, sprite, 0, nullptr);
                const DepthFrame* frame = part.Frame;
                const int width = part.Width, height = part.Height;
                if ((frame == nullptr && part.Legacy == nullptr) || !FrameHasPixels(width, height)) continue;
                const ByteArray rgbaPtr = GetPartRgbaBytes(*stamp.File, sprite, frame, part.Legacy, width, height, part.PaletteId);
                if (!rgbaPtr || static_cast<int>(rgbaPtr->size()) < width * height * 4) continue;
                const auto& rgba = *rgbaPtr;

                const auto [offsetX, offsetY] = RotateCardinalOffset(stamp.Direction, sprite.Offset2, sprite.Offset3);
                const auto anchor = viewCam.CameraPoint(stamp.OriginX + offsetX / 16.0f, stamp.OriginY + offsetY / 16.0f);
                const float altitude = stamp.OriginZ + sprite.Offset1 / 5.0f;
                const float baseKey = anchor.X + anchor.Y + 0.8f * altitude;
                const float partLeft = (anchor.X - anchor.Y) * 32.0f + static_cast<float>(sprite.X);
                const float partTop = (anchor.X + anchor.Y) * 16.0f - stamp.OriginZ * 40.0f -
                                      (sprite.Offset1 / 5.0f) * mediumUnitHeight - static_cast<float>(height) +
                                      static_cast<float>(sprite.Y);
                const bool flip = (sprite.Flags & 1) != 0;
                const std::vector<std::uint8_t>* depthBytes = frame != nullptr ? &frame->Depth : nullptr;
                const bool hasDepth = depthBytes != nullptr && static_cast<int>(depthBytes->size()) >= width * height;

                for (int v = 0; v < height; v++) {
                    const float sy = partTop + static_cast<float>(v) + 0.5f;
                    const int srcRow = v * width;
                    for (int u = 0; u < width; u++) {
                        const int srcIdx = srcRow + u;
                        if (rgba[static_cast<std::size_t>(srcIdx) * 4 + 3] < 32) continue;
                        float key = baseKey;
                        if (hasDepth) {
                            const int d = (*depthBytes)[static_cast<std::size_t>(srcIdx)];
                            if (d >= 255) continue;
                            key = baseKey + static_cast<float>(200 - d) * (2.0f * OrthoDepthHalfStep);
                        }

                        const float sx = partLeft + static_cast<float>(flip ? width - 1 - u : u) + 0.5f;
                        const float z = (16.0f * key - sy) / 52.8f;
                        const float sum = key - 0.8f * z;
                        const float uTile = sx / 32.0f;
                        const float vcx = 0.5f * (sum + uTile);
                        const float vcy = 0.5f * (sum - uTile);
                        const auto srcLot = viewCam.SourcePoint(vcx, vcy);

                        // Project 3D point into View 0 (top half)
                        const auto p0 = cam0.CameraPoint(srcLot.X, srcLot.Y);
                        const float relZ = z - stamp.OriginZ;
                        if (stamp.IsFoliage) {
                            if (relZ > maxRelZ) maxRelZ = relZ;
                            if (relZ >= -0.25f && relZ < 0.65f) {
                                trunkSumX += p0.X;
                                trunkSumY += p0.Y;
                                trunkCount++;
                            }
                        }
                        if (relZ < 0.70f) {
                            const int sgx = static_cast<int>(std::floor(p0.X * 8.0f));
                            const int sgy = static_cast<int>(std::floor(p0.Y * 8.0f));
                            if (static_cast<std::uint32_t>(sgx) < static_cast<std::uint32_t>(aoSize) &&
                                static_cast<std::uint32_t>(sgy) < static_cast<std::uint32_t>(aoSize)) {
                                const int sIdx = sgy * aoSize + sgx;
                                if (stampScaleByte > levelScaleMap[static_cast<std::size_t>(sIdx)])
                                    levelScaleMap[static_cast<std::size_t>(sIdx)] = stampScaleByte;
                            }
                        }
                        if (p0.X >= -0.50f && p0.Y >= -0.50f && p0.X <= static_cast<float>(lotSize) + 0.50f &&
                            p0.Y <= static_cast<float>(lotSize) + 0.50f) {
                            const int cgx = std::clamp(static_cast<int>(std::floor(p0.X * 8.0f)), 0, aoSize - 1);
                            const int cgy = std::clamp(static_cast<int>(std::floor(p0.Y * 8.0f)), 0, aoSize - 1);
                            const int cIdx = cgy * aoSize + cgx;
                            const std::uint8_t zHi =
                                static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::ceil((z + 4.0f) * 8.0f)) + 1, 1, 255));
                            const std::uint8_t zLo = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::floor((z + 4.0f) * 8.0f)) + 1, 1, 255));
                            if (zHi > rawMaxZ[static_cast<std::size_t>(cIdx)]) rawMaxZ[static_cast<std::size_t>(cIdx)] = zHi;
                            if (rawMinZ[static_cast<std::size_t>(cIdx)] == 0 || zLo < rawMinZ[static_cast<std::size_t>(cIdx)])
                                rawMinZ[static_cast<std::size_t>(cIdx)] = zLo;
                            if (z < EntityTransform::StoryHeight) {
                                if (zHi > rawS1MaxZ[static_cast<std::size_t>(cIdx)]) rawS1MaxZ[static_cast<std::size_t>(cIdx)] = zHi;
                            } else {
                                if (rawUpMinZ[static_cast<std::size_t>(cIdx)] == 0 || zLo < rawUpMinZ[static_cast<std::size_t>(cIdx)])
                                    rawUpMinZ[static_cast<std::size_t>(cIdx)] = zLo;
                            }
                        }
                        const float key0 = p0.X + p0.Y + 0.8f * z;
                        const int tx0 = isNative0 ? (static_cast<int>(std::floor(sx)) + offsetPxX) >> 1
                                                  : static_cast<int>(std::floor((p0.X - p0.Y + static_cast<float>(lotSize)) * 16.0f));
                        const int ty0 = isNative0 ? (static_cast<int>(std::floor(sy)) + offsetPxY) >> 1
                                                  : static_cast<int>(std::floor((p0.X + p0.Y) * 8.0f - z * 20.0f + static_cast<float>(topMarginHalf)));
                        if (static_cast<std::uint32_t>(tx0) < static_cast<std::uint32_t>(mapWidth) &&
                            static_cast<std::uint32_t>(ty0) < static_cast<std::uint32_t>(halfHeight)) {
                            const auto code0 = static_cast<std::uint16_t>(
                                std::clamp(static_cast<int>(std::nearbyint((key0 + 16.0f) * 256.0f)), 1, 65535));
                            const int dst0 = ty0 * mapWidth + tx0;
                            if (isNative0 && code0 > front0[static_cast<std::size_t>(dst0)]) front0[static_cast<std::size_t>(dst0)] = code0;
                            if (back0[static_cast<std::size_t>(dst0)] == 0 || code0 < back0[static_cast<std::size_t>(dst0)])
                                back0[static_cast<std::size_t>(dst0)] = code0;
                        }

                        // Project 3D point into View 1 (bottom half)
                        const auto p1 = cam1.CameraPoint(srcLot.X, srcLot.Y);
                        const float key1 = p1.X + p1.Y + 0.8f * z;
                        const int tx1 = isNative1 ? (static_cast<int>(std::floor(sx)) + offsetPxX) >> 1
                                                  : static_cast<int>(std::floor((p1.X - p1.Y + static_cast<float>(lotSize)) * 16.0f));
                        const int ty1 = isNative1 ? (static_cast<int>(std::floor(sy)) + offsetPxY) >> 1
                                                  : static_cast<int>(std::floor((p1.X + p1.Y) * 8.0f - z * 20.0f + static_cast<float>(topMarginHalf)));
                        if (static_cast<std::uint32_t>(tx1) < static_cast<std::uint32_t>(mapWidth) &&
                            static_cast<std::uint32_t>(ty1) < static_cast<std::uint32_t>(halfHeight)) {
                            const auto code1 = static_cast<std::uint16_t>(
                                std::clamp(static_cast<int>(std::nearbyint((key1 + 16.0f) * 256.0f)), 1, 65535));
                            const int dst1 = ty1 * mapWidth + tx1;
                            if (isNative1 && code1 > front1[static_cast<std::size_t>(dst1)]) front1[static_cast<std::size_t>(dst1)] = code1;
                            if (back1[static_cast<std::size_t>(dst1)] == 0 || code1 < back1[static_cast<std::size_t>(dst1)])
                                back1[static_cast<std::size_t>(dst1)] = code1;
                        }
                    }
                }
            }
        }
        if (stamp.IsFoliage && maxRelZ > 1.4f && trunkCount > 0)
            treeTrunks.push_back({static_cast<float>(trunkSumX / trunkCount), static_cast<float>(trunkSumY / trunkCount), stamp.Level});
    }

    FillBackHoles(front0, back0, mapWidth, halfHeight);
    FillBackHoles(front1, back1, mapWidth, halfHeight);

    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(mapWidth) * totalHeight * 4);
    for (int i = 0; i < sliceLen; i++) {
        const int f = front0[static_cast<std::size_t>(i)];
        if (f != 0) {
            int b = back0[static_cast<std::size_t>(i)];
            if (b == 0 || b > f) b = f;
            const std::size_t p = static_cast<std::size_t>(i) * 4;
            pixels[p] = static_cast<std::uint8_t>(f >> 8);
            pixels[p + 1] = static_cast<std::uint8_t>(f & 0xff);
            pixels[p + 2] = static_cast<std::uint8_t>(b >> 8);
            pixels[p + 3] = static_cast<std::uint8_t>(b & 0xff);
        }
        const int f1 = front1[static_cast<std::size_t>(i)];
        if (f1 != 0) {
            int b1 = back1[static_cast<std::size_t>(i)];
            if (b1 == 0 || b1 > f1) b1 = f1;
            const std::size_t p1 = (static_cast<std::size_t>(sliceLen) + static_cast<std::size_t>(i)) * 4;
            pixels[p1] = static_cast<std::uint8_t>(f1 >> 8);
            pixels[p1 + 1] = static_cast<std::uint8_t>(f1 & 0xff);
            pixels[p1 + 2] = static_cast<std::uint8_t>(b1 >> 8);
            pixels[p1 + 3] = static_cast<std::uint8_t>(b1 & 0xff);
        }
    }

    auto SampleHullSlice = [&](const std::vector<std::uint16_t>& front, const std::vector<std::uint16_t>& back, float opX,
                               float opY, float key, float pad) -> float {
        const float px = opX - 0.5f;
        const float py = opY - 0.5f;
        const int ix = static_cast<int>(std::floor(px));
        const int iy = static_cast<int>(std::floor(py));
        const float fx = std::clamp(px - static_cast<float>(ix), 0.0f, 1.0f);
        const float fy = std::clamp(py - static_cast<float>(iy), 0.0f, 1.0f);
        const int x0 = std::clamp(ix, 0, mapWidth - 1);
        const int x1 = std::clamp(ix + 1, 0, mapWidth - 1);
        const int y0 = std::clamp(iy, 0, halfHeight - 1);
        const int y1 = std::clamp(iy + 1, 0, halfHeight - 1);

        const int i00 = y0 * mapWidth + x0;
        const int i10 = y0 * mapWidth + x1;
        const int i01 = y1 * mapWidth + x0;
        const int i11 = y1 * mapWidth + x1;
        const std::uint16_t f00 = front[static_cast<std::size_t>(i00)];
        const std::uint16_t f10 = front[static_cast<std::size_t>(i10)];
        const std::uint16_t f01 = front[static_cast<std::size_t>(i01)];
        const std::uint16_t f11 = front[static_cast<std::size_t>(i11)];
        if ((f00 | f10 | f01 | f11) == 0) return 0.0f;

        auto Eval = [&](std::uint16_t fVal, std::uint16_t bVal) -> float {
            if (fVal == 0) return 0.0f;
            const int bEff = bVal == 0 || bVal > fVal ? fVal : bVal;
            const float fk = static_cast<float>(fVal) * (1.0f / 256.0f) - 16.0f;
            const float bk = static_cast<float>(bEff) * (1.0f / 256.0f) - 16.0f;
            return SmoothStep(-pad, 0.04f, fk - key) * SmoothStep(-pad, 0.04f, key - bk);
        };
        const float v00 = Eval(f00, back[static_cast<std::size_t>(i00)]);
        const float v10 = Eval(f10, back[static_cast<std::size_t>(i10)]);
        const float v01 = Eval(f01, back[static_cast<std::size_t>(i01)]);
        const float v11 = Eval(f11, back[static_cast<std::size_t>(i11)]);
        const float top = v00 + (v10 - v00) * fx;
        const float bot = v01 + (v11 - v01) * fx;
        return top + (bot - top) * fy;
    };

    auto HullOcc = [&](float cx, float cy, float z, float pad) -> float {
        const float op0X = (cx - cy + static_cast<float>(lotSize)) * 16.0f;
        const float op0Y = (cx + cy) * 8.0f - z * 20.0f + static_cast<float>(topMarginHalf);
        if (op0X < 0.0f || op0Y < 0.0f || op0X >= static_cast<float>(mapWidth) || op0Y >= static_cast<float>(halfHeight)) return 0.0f;
        const float in0 = SampleHullSlice(front0, back0, op0X, op0Y, cx + cy + 0.8f * z, pad);
        if (in0 <= 0.01f) return 0.0f;

        const float cx1 = static_cast<float>(lotSize) - cy;
        const float cy1 = cx;
        const float op1X = (cx1 - cy1 + static_cast<float>(lotSize)) * 16.0f;
        const float op1Y = (cx1 + cy1) * 8.0f - z * 20.0f + static_cast<float>(topMarginHalf);
        if (op1X < 0.0f || op1Y < 0.0f || op1X >= static_cast<float>(mapWidth) || op1Y >= static_cast<float>(halfHeight)) return 0.0f;
        const float in1 = SampleHullSlice(front1, back1, op1X, op1Y, cx1 + cy1 + 0.8f * z, pad);
        return std::min(in0, in1);
    };

    const auto kContact = MakeGaussianKernel(0.60f, 2);
    const auto kNear = MakeGaussianKernel(1.15f, 3);
    const auto kBroad = MakeGaussianKernel(2.15f, 5);
    std::vector<float> rawContact, rawBody, blurTmp, outContact, outNear, outBroad;
    std::vector<std::uint8_t> activeTiles(static_cast<std::size_t>(lotSize) * lotSize);
    const std::size_t aoBaseOffset = static_cast<std::size_t>(sliceLen) * 2 * 4;

    for (int lvl = 1; lvl <= maxStampLevel; lvl++) {
        const auto& scaleMap = aoScales[static_cast<std::size_t>(lvl)];
        std::ranges::fill(activeTiles, 0);
        int minTx = lotSize, maxTx = -1, minTy = lotSize, maxTy = -1;
        for (const auto& st : stamps) {
            if (st.Level != lvl) continue;
            const auto cp = cam0.CameraPoint(st.OriginX + 0.5f, st.OriginY + 0.5f);
            const int cx = static_cast<int>(std::floor(cp.X));
            const int cy = static_cast<int>(std::floor(cp.Y));
            const int tx0 = std::max(0, cx - 3);
            const int tx1 = std::min(lotSize - 1, cx + 3);
            const int ty0 = std::max(0, cy - 3);
            const int ty1 = std::min(lotSize - 1, cy + 3);
            if (tx0 < minTx) minTx = tx0;
            if (tx1 > maxTx) maxTx = tx1;
            if (ty0 < minTy) minTy = ty0;
            if (ty1 > maxTy) maxTy = ty1;
            for (int ty = ty0; ty <= ty1; ty++)
                for (int tx = tx0; tx <= tx1; tx++) activeTiles[static_cast<std::size_t>(ty * lotSize + tx)] = 1;
        }
        if (minTx > maxTx) continue;

        if (rawContact.empty()) {
            rawContact.assign(static_cast<std::size_t>(aoLen), 0.0f);
            rawBody.assign(static_cast<std::size_t>(aoLen), 0.0f);
            blurTmp.assign(static_cast<std::size_t>(aoLen), 0.0f);
            outContact.assign(static_cast<std::size_t>(aoLen), 0.0f);
            outNear.assign(static_cast<std::size_t>(aoLen), 0.0f);
            outBroad.assign(static_cast<std::size_t>(aoLen), 0.0f);
        }
        if (lvl > 1) {
            std::ranges::fill(rawContact, 0.0f);
            std::ranges::fill(rawBody, 0.0f);
            std::ranges::fill(blurTmp, 0.0f);
            std::ranges::fill(outContact, 0.0f);
            std::ranges::fill(outNear, 0.0f);
            std::ranges::fill(outBroad, 0.0f);
        }

        const float storyLift = static_cast<float>(lvl - 1) * EntityTransform::StoryHeight;
        auto CornerZ = [&](int tx, int ty) -> float {
            if (!elevation) return storyLift;
            const auto sp = cam0.SourcePoint(static_cast<float>(tx), static_cast<float>(ty));
            return elevation(sp.X, sp.Y) * (1.0f / 40.0f) + storyLift;
        };

        for (int ty = minTy; ty <= maxTy; ty++) {
            for (int tx = minTx; tx <= maxTx; tx++) {
                if (!activeTiles[static_cast<std::size_t>(ty * lotSize + tx)]) continue;
                const float z00 = CornerZ(tx, ty);
                const float z10 = CornerZ(tx + 1, ty);
                const float z01 = CornerZ(tx, ty + 1);
                const float z11 = CornerZ(tx + 1, ty + 1);
                for (int sy = 0; sy < 8; sy++) {
                    const int gy = ty * 8 + sy;
                    const int rowIdx = gy * aoSize + tx * 8;
                    for (int sx = 0; sx < 8; sx++) {
                        const int gx = tx * 8 + sx;
                        float aoScale = 1.0f;
                        if (!scaleMap.empty()) {
                            std::uint8_t bestScale = 0;
                            const int ny0 = std::max(0, gy - 1);
                            const int ny1 = std::min(aoSize - 1, gy + 1);
                            const int nx0 = std::max(0, gx - 1);
                            const int nx1 = std::min(aoSize - 1, gx + 1);
                            for (int ny = ny0; ny <= ny1; ny++) {
                                const int nRow = ny * aoSize;
                                for (int nx = nx0; nx <= nx1; nx++) {
                                    const std::uint8_t sv = scaleMap[static_cast<std::size_t>(nRow + nx)];
                                    if (sv > bestScale) bestScale = sv;
                                }
                            }
                            if (bestScale > 0) aoScale = static_cast<float>(bestScale) * (1.0f / 255.0f);
                        }

                        float cSum = 0.0f, bSum = 0.0f;
                        for (int qy = 0; qy < 2; qy++) {
                            const float v = (static_cast<float>(sy * 2 + qy) + 0.5f) * (1.0f / 16.0f);
                            const float cy = static_cast<float>(ty) + v;
                            for (int qx = 0; qx < 2; qx++) {
                                const float u = (static_cast<float>(sx * 2 + qx) + 0.5f) * (1.0f / 16.0f);
                                const float cx = static_cast<float>(tx) + u;
                                float z0 = (z00 + (z10 - z00) * u) * (1.0f - v) + (z01 + (z11 - z01) * u) * v;
                                if (foundationLift) {
                                    const auto source = cam0.SourcePoint(cx, cy);
                                    z0 += foundationLift(source.X, source.Y) * (1.0f / 40.0f);
                                }
                                const float h0 = HullOcc(cx, cy, z0 + 0.04f, 0.05f);
                                const float h1 = HullOcc(cx, cy, z0 + 0.12f, 0.06f);
                                const float h2 = HullOcc(cx, cy, z0 + 0.26f, 0.07f);
                                const float h3 = HullOcc(cx, cy, z0 + 0.46f, 0.07f);
                                cSum += 0.72f * h0 + 0.28f * h1;
                                bSum += 0.45f * h0 + 0.27f * h1 + 0.18f * h2 + 0.10f * h3;
                            }
                        }
                        rawContact[static_cast<std::size_t>(rowIdx + sx)] = cSum * 0.25f * aoScale;
                        rawBody[static_cast<std::size_t>(rowIdx + sx)] = bSum * 0.25f * aoScale;
                    }
                }
            }
        }

        for (const auto& trunk : treeTrunks) {
            if (trunk.Level != lvl) continue;
            const int gx0 = std::max(0, static_cast<int>(std::floor((trunk.Cx - 0.55f) * 8.0f)));
            const int gx1 = std::min(aoSize - 1, static_cast<int>(std::ceil((trunk.Cx + 0.55f) * 8.0f)));
            const int gy0 = std::max(0, static_cast<int>(std::floor((trunk.Cy - 0.55f) * 8.0f)));
            const int gy1 = std::min(aoSize - 1, static_cast<int>(std::ceil((trunk.Cy + 0.55f) * 8.0f)));
            for (int gy = gy0; gy <= gy1; gy++) {
                const float dy = (static_cast<float>(gy) + 0.5f) * (1.0f / 8.0f) - trunk.Cy;
                const int rowIdx = gy * aoSize;
                for (int gx = gx0; gx <= gx1; gx++) {
                    const float dx = (static_cast<float>(gx) + 0.5f) * (1.0f / 8.0f) - trunk.Cx;
                    const float dist = std::sqrt(dx * dx + dy * dy);
                    const float cDisk = 0.95f * SmoothStep(0.32f, 0.04f, dist);
                    const float bDisk = 0.85f * SmoothStep(0.48f, 0.06f, dist);
                    const std::size_t idx = static_cast<std::size_t>(rowIdx + gx);
                    if (cDisk > rawContact[idx]) rawContact[idx] = cDisk;
                    if (bDisk > rawBody[idx]) rawBody[idx] = bDisk;
                }
            }
        }

        const int pxMinX = minTx * 8;
        const int pxMaxX = maxTx * 8 + 7;
        const int pxMinY = minTy * 8;
        const int pxMaxY = maxTy * 8 + 7;
        const int clearY0 = std::max(0, pxMinY - 5);
        const int clearRows = std::min(aoSize - 1, pxMaxY + 5) - clearY0 + 1;
        auto ClearTmp = [&] {
            std::fill_n(blurTmp.begin() + static_cast<std::ptrdiff_t>(clearY0) * aoSize, static_cast<std::ptrdiff_t>(clearRows) * aoSize, 0.0f);
        };
        BlurRegion(rawContact, blurTmp, outContact, aoSize, pxMinX, pxMaxX, pxMinY, pxMaxY, kContact, 2);
        ClearTmp();
        BlurRegion(rawBody, blurTmp, outNear, aoSize, pxMinX, pxMaxX, pxMinY, pxMaxY, kNear, 3);
        ClearTmp();
        BlurRegion(rawBody, blurTmp, outBroad, aoSize, pxMinX, pxMaxX, pxMinY, pxMaxY, kBroad, 5);

        const int wx0 = std::max(0, pxMinX - 5);
        const int wx1 = std::min(aoSize - 1, pxMaxX + 5);
        const int wy0 = std::max(0, pxMinY - 5);
        const int wy1 = std::min(aoSize - 1, pxMaxY + 5);
        const int sliceIdx = lvl - 1;
        const int xSliceOffset = (sliceIdx & 3) * aoSize;
        const int ySliceOffset = (sliceIdx >> 2) * aoSize;
        for (int gy = wy0; gy <= wy1; gy++) {
            const int srcRow = gy * aoSize;
            const std::size_t dstRow = aoBaseOffset + static_cast<std::size_t>(((ySliceOffset + gy) * mapWidth + xSliceOffset) * 4);
            for (int gx = wx0; gx <= wx1; gx++) {
                const float cVal = 1.0f - std::exp(-outContact[static_cast<std::size_t>(srcRow + gx)] * 1.95f);
                const float nVal = 1.0f - std::exp(-outNear[static_cast<std::size_t>(srcRow + gx)] * 1.35f);
                const float bVal = std::clamp(outBroad[static_cast<std::size_t>(srcRow + gx)] * 0.82f, 0.0f, 1.0f);
                if (cVal < 0.003f && nVal < 0.003f && bVal < 0.003f) continue;
                const std::size_t p = dstRow + static_cast<std::size_t>(gx) * 4;
                pixels[p] = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::nearbyint(cVal * 255.0f)), 0, 255));
                pixels[p + 1] = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::nearbyint(nVal * 255.0f)), 0, 255));
                pixels[p + 2] = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::nearbyint(bVal * 255.0f)), 0, 255));
                pixels[p + 3] = 255;
            }
        }
    }

    constexpr int colDilate = 3;
    std::vector<std::uint8_t> tmpMaxZ(aoLen), tmpMinZ(aoLen), tmpS1MaxZ(aoLen), tmpUpMinZ(aoLen);
    for (int gy = 0; gy < aoSize; gy++) {
        const int row = gy * aoSize;
        for (int gx = 0; gx < aoSize; gx++) {
            const int kx0 = std::max(0, gx - colDilate);
            const int kx1 = std::min(aoSize - 1, gx + colDilate);
            std::uint8_t mx = 0, mn = 0, s1Mx = 0, upMn = 0;
            for (int kx = kx0; kx <= kx1; kx++) {
                const std::size_t idx = static_cast<std::size_t>(row + kx);
                const std::uint8_t hi = rawMaxZ[idx];
                if (hi > mx) mx = hi;
                const std::uint8_t lo = rawMinZ[idx];
                if (lo != 0 && (mn == 0 || lo < mn)) mn = lo;
                const std::uint8_t s1 = rawS1MaxZ[idx];
                if (s1 > s1Mx) s1Mx = s1;
                const std::uint8_t up = rawUpMinZ[idx];
                if (up != 0 && (upMn == 0 || up < upMn)) upMn = up;
            }
            tmpMaxZ[static_cast<std::size_t>(row + gx)] = mx;
            tmpMinZ[static_cast<std::size_t>(row + gx)] = mn;
            tmpS1MaxZ[static_cast<std::size_t>(row + gx)] = s1Mx;
            tmpUpMinZ[static_cast<std::size_t>(row + gx)] = upMn;
        }
    }
    std::vector<std::uint8_t> dilMaxZ(aoLen);
    for (int gy = 0; gy < aoSize; gy++) {
        const int ky0 = std::max(0, gy - colDilate);
        const int ky1 = std::min(aoSize - 1, gy + colDilate);
        const std::size_t row0 = aoBaseOffset + static_cast<std::size_t>(gy) * mapWidth * 4;
        const std::size_t row1 = row0 + static_cast<std::size_t>(aoSize) * 4;
        const std::size_t row2 = row0 + static_cast<std::size_t>(aoSize) * 8;
        const std::size_t row3 = row0 + static_cast<std::size_t>(aoSize) * 12;
        const int dRow = gy * aoSize;
        for (int gx = 0; gx < aoSize; gx++) {
            std::uint8_t mx = 0, mn = 0, s1Mx = 0, upMn = 0;
            for (int ky = ky0; ky <= ky1; ky++) {
                const std::size_t idx = static_cast<std::size_t>(ky * aoSize + gx);
                const std::uint8_t hi = tmpMaxZ[idx];
                if (hi > mx) mx = hi;
                const std::uint8_t lo = tmpMinZ[idx];
                if (lo != 0 && (mn == 0 || lo < mn)) mn = lo;
                const std::uint8_t s1 = tmpS1MaxZ[idx];
                if (s1 > s1Mx) s1Mx = s1;
                const std::uint8_t up = tmpUpMinZ[idx];
                if (up != 0 && (upMn == 0 || up < upMn)) upMn = up;
            }
            dilMaxZ[static_cast<std::size_t>(dRow + gx)] = mx;
            pixels[row0 + static_cast<std::size_t>(gx) * 4 + 3] = mx;
            pixels[row1 + static_cast<std::size_t>(gx) * 4 + 3] = mn;
            pixels[row2 + static_cast<std::size_t>(gx) * 4 + 3] = s1Mx;
            pixels[row3 + static_cast<std::size_t>(gx) * 4 + 3] = upMn;
        }
    }

    std::vector<std::uint8_t> cheb(aoLen);
    for (int gy = 0; gy < aoSize; gy++) {
        const int r = gy * aoSize;
        for (int gx = 0; gx < aoSize; gx++) {
            if (dilMaxZ[static_cast<std::size_t>(r + gx)] != 0) {
                cheb[static_cast<std::size_t>(r + gx)] = 0;
                continue;
            }
            int best = 255;
            if (gx > 0 && cheb[static_cast<std::size_t>(r + gx - 1)] + 1 < best) best = cheb[static_cast<std::size_t>(r + gx - 1)] + 1;
            if (gy > 0) {
                const int pr = r - aoSize;
                if (cheb[static_cast<std::size_t>(pr + gx)] + 1 < best) best = cheb[static_cast<std::size_t>(pr + gx)] + 1;
                if (gx > 0 && cheb[static_cast<std::size_t>(pr + gx - 1)] + 1 < best) best = cheb[static_cast<std::size_t>(pr + gx - 1)] + 1;
                if (gx + 1 < aoSize && cheb[static_cast<std::size_t>(pr + gx + 1)] + 1 < best) best = cheb[static_cast<std::size_t>(pr + gx + 1)] + 1;
            }
            cheb[static_cast<std::size_t>(r + gx)] = static_cast<std::uint8_t>(best);
        }
    }
    for (int gy = aoSize - 1; gy >= 0; gy--) {
        const int r = gy * aoSize;
        const std::size_t row1 = aoBaseOffset + static_cast<std::size_t>(gy) * mapWidth * 4 + static_cast<std::size_t>(aoSize) * 4;
        for (int gx = aoSize - 1; gx >= 0; gx--) {
            int best = cheb[static_cast<std::size_t>(r + gx)];
            if (best != 0) {
                if (gx + 1 < aoSize && cheb[static_cast<std::size_t>(r + gx + 1)] + 1 < best) best = cheb[static_cast<std::size_t>(r + gx + 1)] + 1;
                if (gy + 1 < aoSize) {
                    const int nr = r + aoSize;
                    if (cheb[static_cast<std::size_t>(nr + gx)] + 1 < best) best = cheb[static_cast<std::size_t>(nr + gx)] + 1;
                    if (gx > 0 && cheb[static_cast<std::size_t>(nr + gx - 1)] + 1 < best) best = cheb[static_cast<std::size_t>(nr + gx - 1)] + 1;
                    if (gx + 1 < aoSize && cheb[static_cast<std::size_t>(nr + gx + 1)] + 1 < best) best = cheb[static_cast<std::size_t>(nr + gx + 1)] + 1;
                }
                cheb[static_cast<std::size_t>(r + gx)] = static_cast<std::uint8_t>(best);
                pixels[row1 + static_cast<std::size_t>(gx) * 4 + 3] = static_cast<std::uint8_t>(best);
            }
        }
    }

    return OverheadMapRecord{mapWidth, totalHeight, 32, std::move(pixels)};
}

}  // namespace SimsSimulation
