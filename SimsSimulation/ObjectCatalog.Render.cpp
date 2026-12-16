// ObjectCatalog.cs, the object rendering half: RenderObjectZoom, RenderObjectFitting, the speech icon and the bitmaps.
#include <algorithm>
#include <cmath>
#include <limits>

#include "Base/Exceptions.hpp"
#include "Base/Sort.hpp"
#include "SimsEngine/Formats/DrawGroup.hpp"
#include "SimsEngine/Formats/Palette.hpp"
#include "SimsEngine/Formats/Sprite.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsSimulation/BitmapCodec.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using SimsEngine::Content::ObjectEntry;

namespace {

struct Part {
    Objd Def;
    int Rx, Ry;
};
struct Parts {
    std::vector<Part> List;
    int DirectionIndex;
    std::int16_t MasterGraphicIndex;
};
struct IconLayer {
    int X, Y, Width, Height;
    bool Flip;
    float Order;
    int Index;
    Base::Bytes Rgba;
    std::optional<Base::Bytes> Depth;
    float DepthOffset;
};
struct Pixel {
    std::uint8_t Red, Green, Blue, Alpha;
};
using Canvas = std::tuple<int, int, Base::Bytes>;

std::uint8_t ClampByte(int value) { return static_cast<std::uint8_t>(std::clamp(value, 0, 255)); }
// Math.Round on a float: banker's rounding.
int RoundI(float value) { return static_cast<int>(std::nearbyint(value)); }
float MinF(float a, float b) { return a != a ? a : b != b ? b : (a < b ? a : b); }
float MaxF(float a, float b) { return a != a ? a : b != b ? b : (a > b ? a : b); }

Objd ResolveMasterDefinition(const IffFile& file, const Objd& definition) {
    const auto master = definition[ObjdField::MasterId];
    if (master != 0 && definition[ObjdField::SubIndex] != 0xFFFF) {
        for (const IffChunk* chunk : file.OfType(ResourceType::Objd)) {
            try {
                Objd candidate = Objd::Read(file, *chunk);
                if (candidate[ObjdField::MasterId] == master && candidate[ObjdField::SubIndex] == 0xFFFF) return candidate;
            } catch (const ResourceFormatException&) {
            }
        }
    }
    return definition;
}

Parts ObjectParts(const ObjectEntry& item) {
    const Objd masterDef = ResolveMasterDefinition(*item.File, item.Definition);
    const int directionIndex = masterDef.ThumbnailDirectionIndex();
    const std::int16_t masterGraphicIndex = masterDef.ThumbnailGraphicIndex();
    std::vector<Part> parts;
    const auto master = masterDef[ObjdField::MasterId];
    if (master != 0) {
        // OBJD.SubIndex packs signed tile X in the high byte and unsigned tile Y in the low byte.
        for (const IffChunk* chunk : item.File->OfType(ResourceType::Objd)) {
            std::optional<Objd> subDef;
            try {
                subDef = Objd::Read(*item.File, *chunk);
            } catch (const ResourceFormatException&) {
                continue;
            }
            const auto sub = (*subDef)[ObjdField::SubIndex];
            if ((*subDef)[ObjdField::MasterId] != master || sub == 0xFFFF) continue;
            const int subX = static_cast<std::int16_t>(sub) >> 8;
            const int subY = sub & 0xff;
            int rx, ry;
            switch (directionIndex & 7) {
                case 2: rx = -subY; ry = subX; break;
                case 4: rx = -subX; ry = -subY; break;
                case 6: rx = subY; ry = -subX; break;
                default: rx = subX; ry = subY; break;
            }
            parts.push_back(Part{std::move(*subDef), rx, ry});
        }
        Base::DotNetSort(std::span<Part>(parts), [](const Part& a, const Part& b) {
            const int l = a.Rx + a.Ry, r = b.Rx + b.Ry;
            return l < r ? -1 : l > r ? 1 : 0;
        });
    }
    if (parts.empty()) parts.push_back(Part{masterDef, 0, 0});
    return Parts{std::move(parts), directionIndex, masterGraphicIndex};
}

Base::Bytes Colorize(const IffFile& file, int paletteId, int width, int height, const std::function<std::uint8_t(int)>& alpha,
                     const std::function<std::uint8_t(int)>& colorIndex) {
    const std::uint16_t id = paletteId > 0 && paletteId < 1000 ? static_cast<std::uint16_t>(paletteId) : 0;
    const IffChunk* paletteChunk = file.Find(ResourceType::Palt, id);
    if (paletteChunk == nullptr) {
        const auto all = file.OfType(ResourceType::Palt);
        if (!all.empty()) paletteChunk = all.front();
    }
    if (paletteChunk == nullptr) return {};
    const auto palette = Palette::Read(file, *paletteChunk);
    const auto& colors = palette.Colors();
    Base::Bytes output(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
    for (int pixel = 0; pixel < width * height; pixel++) {
        const std::uint8_t a = alpha(pixel);
        const std::uint8_t index = colorIndex(pixel);
        if (a == 0 || index >= colors.size()) continue;
        const auto color = colors[index];
        const std::size_t at = static_cast<std::size_t>(pixel) * 4;
        output[at] = color.Red;
        output[at + 1] = color.Green;
        output[at + 2] = color.Blue;
        output[at + 3] = a;
    }
    return output;
}

std::optional<Canvas> RenderObjectZoom(const IffFile& file, const std::vector<Part>& parts, int directionIndex, std::int16_t masterGraphicIndex,
                                       int zoom) {
    const int thumbnailDirectionMask = 1 << directionIndex;
    std::vector<IconLayer> layers;
    const int tileHalfW = 8 << zoom;
    const int tileHalfH = 4 << zoom;
    int layerSequence = 0;

    for (const Part& part : parts) {
        const Objd& def = part.Def;
        const int rx = part.Rx, ry = part.Ry;
        int graphicIndex = masterGraphicIndex != 0 ? masterGraphicIndex : def.ThumbnailGraphicIndex();
        const int graphicCount = def[ObjdField::NumGraphics];
        if (graphicIndex < 0 || graphicIndex >= graphicCount) graphicIndex = 0;
        const IffChunk* groupChunk = nullptr;
        if (graphicCount > 0) {
            const int groupId = def[ObjdField::BaseGraphic] + graphicIndex;
            if (groupId >= 0 && groupId <= 0xFFFF) groupChunk = file.Find(ResourceType::Dgrp, static_cast<std::uint16_t>(groupId));
            if (groupChunk == nullptr && graphicIndex != 0) groupChunk = file.Find(ResourceType::Dgrp, def[ObjdField::BaseGraphic]);
        } else if (parts.size() == 1) {
            const std::uint16_t baseId = def[ObjdField::BaseGraphic] > 0 ? def[ObjdField::BaseGraphic] : std::uint16_t{100};
            groupChunk = file.Find(ResourceType::Dgrp, baseId);
            if (groupChunk == nullptr) groupChunk = file.Find(ResourceType::Dgrp, 100);
            if (groupChunk == nullptr) groupChunk = file.Find(ResourceType::Dgrp, 200);
        }
        if (groupChunk == nullptr) continue;
        std::optional<DrawGroup> group;
        try {
            group = DrawGroup::Read(file, *groupChunk);
        } catch (const ResourceFormatException&) {
            continue;
        }
        const DrawGroupImage* image = nullptr;
        for (const auto& candidate : group->Images())
            if ((candidate.Direction & thumbnailDirectionMask) != 0 && candidate.Zoom == zoom) {
                image = &candidate;
                break;
            }
        if (image == nullptr)
            for (const auto& candidate : group->Images())
                if (candidate.Zoom == zoom) {
                    image = &candidate;
                    break;
                }
        if (image == nullptr) continue;

        const int tilePixelX = (rx - ry) * tileHalfW;
        const int tilePixelY = (rx + ry) * tileHalfH;
        for (const DrawGroupSprite& sprite : image->Sprites) {
            int width, height;
            Base::Bytes rgba;
            std::optional<Base::Bytes> depth;
            int boundsX = 0;
            const bool flip = (sprite.Flags & 1) != 0;
            try {
                if (const IffChunk* depthChunk = file.Find(ResourceType::Spr2, static_cast<std::uint16_t>(sprite.SpriteId))) {
                    const auto art = DepthSprite::Read(file, *depthChunk);
                    if (static_cast<std::uint32_t>(sprite.Frame) >= art.Frames().size()) continue;
                    const DepthFrame& frame = art.Frames()[static_cast<std::size_t>(sprite.Frame)];
                    width = frame.Width;
                    height = frame.Height;
                    depth = frame.Depth;
                    rgba = Colorize(
                        file, art.PaletteId(), frame.Width, frame.Height,
                        [&](int pixel) {
                            const int alpha = frame.Alpha.at(static_cast<std::size_t>(pixel));
                            return alpha == 0 ? std::uint8_t{0} : ClampByte((alpha * 255 + 15) / 31);
                        },
                        [&](int pixel) { return frame.Indices.at(static_cast<std::size_t>(pixel)); });
                } else if (const IffChunk* legacyChunk = file.Find(ResourceType::Spr1, static_cast<std::uint16_t>(sprite.SpriteId))) {
                    const auto art = Sprite::Read(file, *legacyChunk);
                    if (static_cast<std::uint32_t>(sprite.Frame) >= art.Frames().size()) continue;
                    const IndexedFrame& frame = art.Frames()[static_cast<std::size_t>(sprite.Frame)];
                    width = frame.Width;
                    height = frame.Height;
                    boundsX = frame.BoundsTop;
                    rgba = Colorize(
                        file, art.PaletteId(), width, height,
                        [&](int pixel) { return frame.Opaque.at(static_cast<std::size_t>(pixel)) != 0 ? std::uint8_t{255} : std::uint8_t{0}; },
                        [&](int pixel) { return frame.Indices.at(static_cast<std::size_t>(pixel)); });
                } else {
                    continue;
                }
            } catch (const ResourceFormatException&) {
                continue;
            }
            if (width < 1 || width > 2048 || height < 1 || height > 2048 || rgba.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4)
                continue;
            const float x = -sprite.Offset2 / 16.f;
            const float y = -sprite.Offset3 / 16.f;
            // DGRP sprite.X/Y already anchor parts relative to tile bottom-center; omit SPR2 frame origins to avoid double-offsetting.
            const int left = tilePixelX + sprite.X + boundsX;
            const int top = tilePixelY + sprite.Y - height -
                            (sprite.Offset1 != 0.f ? static_cast<int>(sprite.Offset1 * static_cast<float>(1 << (zoom + 1))) : 0);
            // SPR2 depth buffers use 20*sqrt(6) units per tile along (rx+ry) and sqrt(2/3) per vertical unit.
            constexpr float DepthPerTile = 48.989795f;
            const float depthOffset = (static_cast<float>(rx + ry) + x + y + (sprite.Offset1 / 5.f) * 0.81649658f) * DepthPerTile;
            const float order = static_cast<float>(rx + ry) * 16.f + x + y;
            layers.push_back(IconLayer{left, top, width, height, flip, order, layerSequence++, std::move(rgba), std::move(depth), depthOffset});
        }
    }
    if (layers.empty()) return std::nullopt;
    int minX = layers[0].X, minY = layers[0].Y, maxRight = layers[0].X + layers[0].Width, maxBottom = layers[0].Y + layers[0].Height;
    for (const auto& layer : layers) {
        minX = std::min(minX, layer.X);
        minY = std::min(minY, layer.Y);
        maxRight = std::max(maxRight, layer.X + layer.Width);
        maxBottom = std::max(maxBottom, layer.Y + layer.Height);
    }
    const int widthOut = maxRight - minX;
    const int heightOut = maxBottom - minY;
    if (widthOut < 1 || widthOut > 4096 || heightOut < 1 || heightOut > 4096 || static_cast<long long>(widthOut) * heightOut > 8000000) return std::nullopt;
    Base::Bytes canvas(static_cast<std::size_t>(widthOut) * static_cast<std::size_t>(heightOut) * 4);
    std::vector<float> zBuffer(static_cast<std::size_t>(widthOut) * static_cast<std::size_t>(heightOut), std::numeric_limits<float>::infinity());
    std::vector<const IconLayer*> order;
    for (const auto& layer : layers) order.push_back(&layer);
    std::stable_sort(order.begin(), order.end(), [](const IconLayer* a, const IconLayer* b) {
        if (a->Order != b->Order) return a->Order < b->Order;
        return a->Index < b->Index;
    });
    for (const IconLayer* layerPtr : order) {
        const IconLayer& layer = *layerPtr;
        for (int sy = 0; sy < layer.Height; sy++)
            for (int sx = 0; sx < layer.Width; sx++) {
                const int srcPixel = sy * layer.Width + (layer.Flip ? layer.Width - 1 - sx : sx);
                const std::size_t source = static_cast<std::size_t>(srcPixel) * 4;
                const std::uint8_t alpha = layer.Rgba[source + 3];
                if (alpha == 0) continue;
                const std::size_t dstPixel = static_cast<std::size_t>((layer.Y - minY + sy) * widthOut + layer.X - minX + sx);
                const float z = (layer.Depth ? static_cast<float>((*layer.Depth)[static_cast<std::size_t>(srcPixel)]) : 128.f) - layer.DepthOffset;
                if (z > zBuffer[dstPixel] + 0.01f) continue;
                const std::size_t target = dstPixel * 4;
                if (alpha == 255) {
                    std::copy_n(layer.Rgba.begin() + static_cast<std::ptrdiff_t>(source), 4, canvas.begin() + static_cast<std::ptrdiff_t>(target));
                } else {
                    const float oldAlpha = static_cast<float>(canvas[target + 3]) / 255.f;
                    const float nextAlpha = static_cast<float>(alpha) / 255.f;
                    const float outputAlpha = nextAlpha + oldAlpha * (1 - nextAlpha);
                    for (std::size_t channel = 0; channel < 3; channel++) {
                        const float mixed = (static_cast<float>(layer.Rgba[source + channel]) * nextAlpha +
                                             static_cast<float>(canvas[target + channel]) * oldAlpha * (1 - nextAlpha)) / outputAlpha;
                        canvas[target + channel] = static_cast<std::uint8_t>(std::clamp(mixed, 0.f, 255.f));
                    }
                    canvas[target + 3] = static_cast<std::uint8_t>(std::clamp(outputAlpha * 255.f, 0.f, 255.f));
                }
                if (alpha >= 128) zBuffer[dstPixel] = z;
            }
    }
    return Canvas{widthOut, heightOut, std::move(canvas)};
}

Pixel DownsampleAlpha(const Base::Bytes& canvas, int width, int height, int dstX, int dstY, int outWidth, int outHeight) {
    if (outWidth == width && outHeight == height) {
        const std::size_t at = static_cast<std::size_t>(dstY * width + dstX) * 4;
        const std::uint8_t a = canvas[at + 3];
        return a == 0 ? Pixel{0, 0, 0, 0} : Pixel{canvas[at], canvas[at + 1], canvas[at + 2], a};
    }
    const float scaleX = static_cast<float>(width) / static_cast<float>(outWidth);
    const float scaleY = static_cast<float>(height) / static_cast<float>(outHeight);
    const float fx0 = static_cast<float>(dstX) * scaleX;
    const float fx1 = static_cast<float>(dstX + 1) * scaleX;
    const float fy0 = static_cast<float>(dstY) * scaleY;
    const float fy1 = static_cast<float>(dstY + 1) * scaleY;
    const int x0 = std::clamp(static_cast<int>(std::floor(fx0)), 0, width - 1);
    const int x1 = std::clamp(static_cast<int>(std::ceil(fx1)), x0 + 1, width);
    const int y0 = std::clamp(static_cast<int>(std::floor(fy0)), 0, height - 1);
    const int y1 = std::clamp(static_cast<int>(std::ceil(fy1)), y0 + 1, height);

    float sumR = 0.f, sumG = 0.f, sumB = 0.f, sumAlpha = 0.f, totalWeight = 0.f;
    for (int y = y0; y < y1; y++) {
        const float wy = MinF(fy1, static_cast<float>(y + 1)) - MaxF(fy0, static_cast<float>(y));
        if (wy <= 0.f) continue;
        for (int x = x0; x < x1; x++) {
            const float wx = MinF(fx1, static_cast<float>(x + 1)) - MaxF(fx0, static_cast<float>(x));
            if (wx <= 0.f) continue;
            const float coverage = wx * wy;
            totalWeight += coverage;
            const std::size_t at = static_cast<std::size_t>(y * width + x) * 4;
            const std::uint8_t a = canvas[at + 3];
            if (a == 0) continue;
            const float alphaWeight = coverage * (static_cast<float>(a) / 255.f);
            sumR += static_cast<float>(canvas[at]) * alphaWeight;
            sumG += static_cast<float>(canvas[at + 1]) * alphaWeight;
            sumB += static_cast<float>(canvas[at + 2]) * alphaWeight;
            sumAlpha += alphaWeight;
        }
    }
    if (sumAlpha <= 1e-6f || totalWeight <= 0.f) return Pixel{0, 0, 0, 0};
    const int outAlpha = std::clamp(RoundI((sumAlpha / totalWeight) * 255.f), 0, 255);
    if (outAlpha == 0) return Pixel{0, 0, 0, 0};
    return Pixel{ClampByte(RoundI(sumR / sumAlpha)), ClampByte(RoundI(sumG / sumAlpha)), ClampByte(RoundI(sumB / sumAlpha)),
                 static_cast<std::uint8_t>(outAlpha)};
}

Pixel DownsampleBlended(const Base::Bytes& canvas, int width, int height, float u, float v, float du, float dv, std::array<int, 3> bg) {
    const int x0 = static_cast<int>(u * static_cast<float>(width));
    const int y0 = static_cast<int>(v * static_cast<float>(height));
    const int x1 = std::max(x0 + 1, static_cast<int>((u + du) * static_cast<float>(width)));
    const int y1 = std::max(y0 + 1, static_cast<int>((v + dv) * static_cast<float>(height)));
    int r = 0, g = 0, b = 0, alphaSum = 0, total = 0;
    for (int y = y0; y < std::min(y1, height); y++)
        for (int x = x0; x < std::min(x1, width); x++) {
            total++;
            const std::size_t at = static_cast<std::size_t>(y * width + x) * 4;
            const int a = canvas[at + 3];
            if (a == 0) continue;
            r += canvas[at] * a;
            g += canvas[at + 1] * a;
            b += canvas[at + 2] * a;
            alphaSum += a;
        }
    if (alphaSum == 0 || total == 0) return Pixel{255, 0, 255, 255};
    const int maxAlpha = total * 255;
    const int bgAlpha = maxAlpha - alphaSum;
    return Pixel{ClampByte((r + bg[0] * bgAlpha + maxAlpha / 2) / maxAlpha), ClampByte((g + bg[1] * bgAlpha + maxAlpha / 2) / maxAlpha),
                 ClampByte((b + bg[2] * bgAlpha + maxAlpha / 2) / maxAlpha), 255};
}

Base::Bytes WriteIconBitmap(int width, int height, const std::function<Pixel(int, int)>& pixelAt) {
    Base::Bytes data;
    data.reserve(static_cast<std::size_t>(54 + width * height * 4));
    const auto u16 = [&](std::uint32_t v) {
        data.push_back(static_cast<std::uint8_t>(v));
        data.push_back(static_cast<std::uint8_t>(v >> 8));
    };
    const auto i32 = [&](std::int32_t v) {
        const auto u = static_cast<std::uint32_t>(v);
        u16(u & 0xFFFF);
        u16(u >> 16);
    };
    u16(0x4d42);
    i32(54 + width * height * 4);
    i32(0);
    i32(54);
    i32(40);
    i32(width);
    i32(-height);
    u16(1);
    u16(32);
    i32(0);
    i32(width * height * 4);
    i32(0);
    i32(0);
    i32(0);
    i32(0);
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            const Pixel pixel = pixelAt(x, y);
            if (pixel.Alpha == 0) {
                data.insert(data.end(), 4, 0);
            } else {
                data.push_back(pixel.Blue);
                data.push_back(pixel.Green);
                data.push_back(pixel.Red);
                data.push_back(pixel.Alpha);
            }
        }
    return data;
}

std::optional<Base::Bytes> RenderObjectFitting(const ObjectEntry& item, int maxWidth, int maxHeight, std::optional<int> fixedZoom,
                                               bool twoStateCatalogSheet = false) {
    const auto [parts, directionIndex, masterGraphicIndex] = ObjectParts(item);
    const IffFile& file = *item.File;

    std::optional<Canvas> chosen;
    if (fixedZoom) chosen = RenderObjectZoom(file, parts, directionIndex, masterGraphicIndex, *fixedZoom);
    if (!chosen) {
        for (int zoom = 3; zoom >= 1; zoom--) {
            auto candidate = RenderObjectZoom(file, parts, directionIndex, masterGraphicIndex, zoom);
            if (!candidate) continue;
            chosen = std::move(candidate);
            if ((maxWidth - std::get<0>(*chosen)) / 2 > 2 && (maxHeight - std::get<1>(*chosen)) / 2 > 2) break;
        }
    }
    if (!chosen) return std::nullopt;
    const auto& [widthOut, heightOut, canvas] = *chosen;
    const float scale = MinF(1.f, MinF(static_cast<float>(maxWidth) / static_cast<float>(widthOut), static_cast<float>(maxHeight) / static_cast<float>(heightOut)));
    const int outWidth = std::max(1, RoundI(static_cast<float>(widthOut) * scale));
    const int outHeight = std::max(1, RoundI(static_cast<float>(heightOut) * scale));
    if (twoStateCatalogSheet) {
        const int padX = (maxWidth - outWidth) / 2;
        const int padY = (maxHeight - outHeight) / 2;
        return WriteIconBitmap(maxWidth * 2, maxHeight, [&](int x, int y) {
            const bool highlighted = x >= maxWidth;
            const int localX = (highlighted ? x - maxWidth : x) - padX;
            const int localY = y - padY;
            if (localX < 0 || localX >= outWidth || localY < 0 || localY >= outHeight) return Pixel{255, 0, 255, 255};
            const std::array<int, 3> bg = highlighted ? std::array<int, 3>{152, 196, 208} : std::array<int, 3>{104, 164, 184};
            return DownsampleBlended(canvas, widthOut, heightOut, static_cast<float>(localX) / static_cast<float>(outWidth),
                                     static_cast<float>(localY) / static_cast<float>(outHeight), 1.f / static_cast<float>(outWidth),
                                     1.f / static_cast<float>(outHeight), bg);
        });
    }
    const int pad = maxWidth >= 3 && maxHeight >= 3 ? 1 : 0;
    const int innerMaxW = maxWidth - pad * 2;
    const int innerMaxH = maxHeight - pad * 2;
    const float innerScale = MinF(1.f, MinF(static_cast<float>(innerMaxW) / static_cast<float>(widthOut), static_cast<float>(innerMaxH) / static_cast<float>(heightOut)));
    const int innerWidth = std::max(1, RoundI(static_cast<float>(widthOut) * innerScale));
    const int innerHeight = std::max(1, RoundI(static_cast<float>(heightOut) * innerScale));
    return WriteIconBitmap(innerWidth + pad * 2, innerHeight + pad * 2, [&](int x, int y) {
        const int localX = x - pad;
        const int localY = y - pad;
        if (static_cast<std::uint32_t>(localX) >= static_cast<std::uint32_t>(innerWidth) ||
            static_cast<std::uint32_t>(localY) >= static_cast<std::uint32_t>(innerHeight))
            return Pixel{0, 0, 0, 0};
        return DownsampleAlpha(canvas, widthOut, heightOut, localX, localY, innerWidth, innerHeight);
    });
}

}  // namespace

std::optional<Base::Bytes> ObjectCatalog::RenderedIcon(const ObjectEntry& item) { return RenderObjectFitting(item, 37, 37, 3); }

std::optional<Base::Bytes> ObjectCatalog::RenderedCatalogIcon(const ObjectEntry& item) { return RenderObjectFitting(item, 37, 37, 3, true); }

std::optional<Base::Bytes> ObjectCatalog::RenderedPreview(const ObjectEntry& item) { return RenderObjectFitting(item, 160, 119, 3); }

std::optional<Base::Bytes> ObjectCatalog::RenderedDialogPreview(const ObjectEntry& item) { return RenderObjectFitting(item, 127, 97, std::nullopt); }

std::optional<ObjectCatalog::Image> ObjectCatalog::RenderWallObject(const ObjectEntry& item) {
    const auto [parts, directionIndex, masterGraphicIndex] = ObjectParts(item);
    std::optional<Canvas> best;
    for (int zoom = 1; zoom <= 3; zoom++) {
        auto art = RenderObjectZoom(*item.File, parts, directionIndex, masterGraphicIndex, zoom);
        if (!art) continue;
        if (!best || std::get<0>(*art) > std::get<0>(*best)) best = std::move(art);
    }
    return best;
}

std::optional<ObjectCatalog::Image> ObjectCatalog::GenerateProductSpeechIcon(const ObjectEntry& item, int size) {
    if (item.Definition[ObjdField::Type] != 1 || size < 1 || size > 128) return std::nullopt;
    const auto bitmap = RenderedIcon(item);
    if (!bitmap) return std::nullopt;
    try {
        const auto decoded = BitmapCodec::Read(*bitmap);
        return FitSpeechImage(decoded.Width, decoded.Height, decoded.Rgba, size);
    } catch (const Base::InvalidDataException&) {
        return std::nullopt;
    }
}

ObjectCatalog::Image ObjectCatalog::FitSpeechImage(int width, int height, const Base::Bytes& rgba, int size) {
    if (width <= 0 || height <= 0 || size < 1 || size > 128 || rgba.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4)
        throw Base::ArgumentException("Invalid speech image dimensions or pixels");

    const float scale = MinF(static_cast<float>(size) / static_cast<float>(width), static_cast<float>(size) / static_cast<float>(height));
    const int fittedWidth = std::clamp(RoundI(static_cast<float>(width) * scale), 1, size);
    const int fittedHeight = std::clamp(RoundI(static_cast<float>(height) * scale), 1, size);
    const int left = (size - fittedWidth) / 2;
    const int top = (size - fittedHeight) / 2;
    Base::Bytes output(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4);

    struct Premul {
        float Pr, Pg, Pb, A;
    };
    const auto read = [](const Base::Bytes& pixels, std::size_t at) {
        const std::uint8_t alphaByte = pixels[at + 3];
        if (alphaByte == 0 || (pixels[at] == 255 && pixels[at + 1] == 0 && pixels[at + 2] == 255)) return Premul{0.f, 0.f, 0.f, 0.f};
        const float alpha = static_cast<float>(alphaByte) / 255.f;
        return Premul{static_cast<float>(pixels[at]) * alpha, static_cast<float>(pixels[at + 1]) * alpha, static_cast<float>(pixels[at + 2]) * alpha,
                      static_cast<float>(alphaByte)};
    };
    const auto lerp2 = [](float p, float q, float r, float s, float fx, float fy) { return (p + (q - p) * fx) * (1 - fy) + (r + (s - r) * fx) * fy; };

    for (int y = 0; y < fittedHeight; y++)
        for (int x = 0; x < fittedWidth; x++) {
            const float sourceX = (static_cast<float>(x) + 0.5f) * static_cast<float>(width) / static_cast<float>(fittedWidth) - 0.5f;
            const float sourceY = (static_cast<float>(y) + 0.5f) * static_cast<float>(height) / static_cast<float>(fittedHeight) - 0.5f;
            const int x0 = std::clamp(static_cast<int>(std::floor(sourceX)), 0, width - 1);
            const int y0 = std::clamp(static_cast<int>(std::floor(sourceY)), 0, height - 1);
            const int x1 = std::min(x0 + 1, width - 1);
            const int y1 = std::min(y0 + 1, height - 1);
            const float fx = std::clamp(sourceX - std::floor(sourceX), 0.f, 1.f);
            const float fy = std::clamp(sourceY - std::floor(sourceY), 0.f, 1.f);
            const auto w = static_cast<std::size_t>(width);
            const Premul a = read(rgba, (static_cast<std::size_t>(y0) * w + static_cast<std::size_t>(x0)) * 4);
            const Premul b = read(rgba, (static_cast<std::size_t>(y0) * w + static_cast<std::size_t>(x1)) * 4);
            const Premul c = read(rgba, (static_cast<std::size_t>(y1) * w + static_cast<std::size_t>(x0)) * 4);
            const Premul d = read(rgba, (static_cast<std::size_t>(y1) * w + static_cast<std::size_t>(x1)) * 4);
            const float blendedA = lerp2(a.A, b.A, c.A, d.A, fx, fy);
            const int outA = std::clamp(RoundI(blendedA), 0, 255);
            if (outA <= 0) continue;
            const float alphaNorm = blendedA / 255.f;
            const std::size_t target = (static_cast<std::size_t>(top + y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(left + x)) * 4;
            output[target] = ClampByte(RoundI(lerp2(a.Pr, b.Pr, c.Pr, d.Pr, fx, fy) / alphaNorm));
            output[target + 1] = ClampByte(RoundI(lerp2(a.Pg, b.Pg, c.Pg, d.Pg, fx, fy) / alphaNorm));
            output[target + 2] = ClampByte(RoundI(lerp2(a.Pb, b.Pb, c.Pb, d.Pb, fx, fy) / alphaNorm));
            output[target + 3] = static_cast<std::uint8_t>(outA);
        }
    return Image{size, size, std::move(output)};
}

}  // namespace SimsSimulation
