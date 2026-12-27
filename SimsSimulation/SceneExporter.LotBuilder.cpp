// SceneExporter.LotBuilder.cs
#include <algorithm>
#include <cmath>

#include "SimsSimulation/ArtPictures.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;

std::size_t SceneExporter::DecodedBytes(const DepthSprite& sprite) {
    std::size_t bytes = 0;
    for (const auto& frame : sprite.Frames()) bytes += frame.Indices.size() + frame.Depth.size() + frame.Alpha.size();
    return bytes;
}

std::shared_ptr<const DrawGroup> SceneExporter::CachedGroup(const IffFile& file, const IffChunk& chunk) {
    groupCache.TrimIfNeeded(4096);
    return groupCache.GetOrAdd({&file, chunk.Id}, [&] { return DrawGroup::Read(file, chunk); });
}
std::shared_ptr<const DepthSprite> SceneExporter::CachedDepthSprite(const IffFile& file, const IffChunk& chunk) {
    // Decoded sprites are three bytes a pixel, every frame of them; a lot's worth is about 17 MB.
    depthSpriteCache.TrimToBytes(DepthSpriteCacheBytes, DecodedBytes);
    return depthSpriteCache.GetOrAdd({&file, chunk.Id}, [&] { return DepthSprite::Read(file, chunk); });
}
std::shared_ptr<const SceneExporter::SpriteShape> SceneExporter::CachedSpriteShape(const IffFile& file, const IffChunk& chunk) {
    spriteShapeCache.TrimIfNeeded(2048);
    return spriteShapeCache.GetOrAdd({&file, chunk.Id}, [&] {
        const auto sprite = CachedDepthSprite(file, chunk);
        SpriteShape shape;
        shape.PaletteId = sprite->PaletteId();
        shape.Frames.reserve(sprite->Frames().size());
        for (const auto& frame : sprite->Frames()) {
            DepthFrame& kept = shape.Frames.emplace_back();
            kept.Width = frame.Width;
            kept.Height = frame.Height;
        }
        return shape;
    });
}
std::shared_ptr<const Sprite> SceneExporter::CachedSprite(const IffFile& file, const IffChunk& chunk) {
    spriteCache.TrimIfNeeded(4096);
    return spriteCache.GetOrAdd({&file, chunk.Id}, [&] { return Sprite::Read(file, chunk); });
}

void SceneExporter::ReleaseFullSizeArt() {
    // Every picture a scene needs is in its files by now, halved; these would only save making it again.
    partDepthBytesCache.TrimIfNeeded(0);
    wallRgbaBytesCache.TrimIfNeeded(0);
    floorShadowBytesCache.TrimIfNeeded(0);
    archDepthBytesCache.TrimIfNeeded(0);
    loweredJunctionDepthBytesCache.TrimIfNeeded(0);
    // Decoded sprites are kept a little for animations, which ask for frame after frame of the same ones.
    depthSpriteCache.TrimToBytes(HalfArtSpriteBytes, DecodedBytes);
    spriteCache.TrimToBytes(HalfArtSpriteBytes, [](const Sprite& sprite) {
        std::size_t bytes = 0;
        for (const auto& frame : sprite.Frames()) bytes += frame.Indices.size() + frame.Opaque.size();
        return bytes;
    });
}

void SceneExporter::ReleaseDecodedArt() {
    // Every user of these holds a shared pointer to what it got, so this is safe at any allocation.
    partRgbaBytesCache.TryClear();
    partDepthBytesCache.TryClear();
    wallRgbaBytesCache.TryClear();
    floorShadowBytesCache.TryClear();
    archDepthBytesCache.TryClear();
    loweredJunctionDepthBytesCache.TryClear();
    depthSpriteCache.TryClear();
    spriteCache.TryClear();
    groupCache.TryClear();
    objectPaletteCache.TryClear();
    ArtPictures::Release();
}

void SceneExporter::TrimTransientCaches() {
    partRgbaBytesCache.TrimIfNeeded(2048);
    partDepthBytesCache.TrimIfNeeded(2048);
    wallRgbaBytesCache.TrimIfNeeded(1024);
    floorShadowBytesCache.TrimIfNeeded(256);
    archDepthBytesCache.TrimIfNeeded(128);
    loweredJunctionDepthBytesCache.TrimIfNeeded(384);
    depthSpriteCache.TrimIfNeeded(2048);
    spriteCache.TrimIfNeeded(2048);
    groupCache.TrimIfNeeded(2048);
    objectPaletteCache.TrimIfNeeded(512);
}

SceneExporter::ByteArray SceneExporter::ResolveLoweredJunctionDepthBytes(const IffFile& wallArtwork, int zoom, int frame,
                                                                         bool loweredSheet, const IndexedFrame& artFrame,
                                                                         const IndexedFrame& maskFrame) {
    loweredJunctionDepthBytesCache.TrimIfNeeded(512);
    return loweredJunctionDepthBytesCache.GetOrAdd({&wallArtwork, zoom, frame, loweredSheet}, [&] {
        const int width = artFrame.Width;
        const int height = artFrame.Height;
        const int half = 16 << zoom;
        const float center = static_cast<float>(half) - 0.5f;
        const float dx = 4.0f / static_cast<float>(1 << zoom);
        const float dy = 2.0f / static_cast<float>(1 << zoom);
        const float bias = zoom == 0 ? 1.0f : zoom == 2 ? 0.5f : 0.0f;
        std::vector<std::uint8_t> buffer(static_cast<std::size_t>(width) * height, 255);
        for (int row = 0; row < height; row++)
            for (int column = 0; column < width; column++) {
                const int at = row * width + column;
                if (!artFrame.Opaque[at]) continue;
                std::uint8_t raw;
                if (maskFrame.Opaque[at]) {
                    raw = maskFrame.Indices[at];
                } else {
                    raw = 0;
                    for (int sr = std::max(0, row - 2); sr <= std::min(height - 1, row + 2) && raw == 0; sr++)
                        for (int sc = std::max(0, column - 2); sc <= std::min(width - 1, column + 2); sc++) {
                            const int sat = sr * width + sc;
                            if (maskFrame.Opaque[sat]) {
                                raw = maskFrame.Indices[sat];
                                break;
                            }
                        }
                    if (raw == 0) raw = row < height / 2 ? 128 : 77;
                }
                const float fc = static_cast<float>(column), fr = static_cast<float>(row);
                float depth;
                switch (raw) {
                    case 179: depth = 191.51f + dx * (fc - center) + dy * fr + bias; break;
                    case 153: depth = 191.51f - dx * (fc - center) + dy * fr + bias; break;
                    case 230: depth = 194.0f + dx * static_cast<float>(std::abs(column - half)) + dy * fr + bias; break;
                    case 204: depth = 193.0f + dx * static_cast<float>(std::abs(column - (half - 1))) + dy * fr + bias; break;
                    case 51: case 102: depth = 193.5f + dy * fr + bias; break;
                    case 128: depth = 195.99f + dy * fr + bias; break;
                    case 77: depth = 66.01f + dy * fr + bias; break;
                    default: depth = 191.51f + dy * fr + bias; break;
                }
                buffer[at] = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::nearbyint(depth)), 0, 254));
            }
        return buffer;
    });
}

int SceneExporter::ResolveArchitectureDepthTexture(int configuration, int width, int height, std::vector<Texture>& textures,
                                                   FileMap& files, WallDepthTextures& wallDepthTextures) {
    const WallDepthKey key{configuration, width, height};
    int cached = 0;
    if (wallDepthTextures.TryGetValue(key, cached)) return cached;
    archDepthBytesCache.TrimIfNeeded(256);
    auto depths = archDepthBytesCache.GetOrAdd(key, [&] {
        const auto& config = WallDepthConfig()[static_cast<std::size_t>(configuration)];
        std::vector<std::uint8_t> buffer(static_cast<std::size_t>(width) * height);
        for (int row = 0; row < height; row++)
            for (int column = 0; column < width; column++) {
                const int sourceX = std::min(static_cast<int>(config[0]) - 1, column * static_cast<int>(config[0]) / width);
                const int sourceY = std::min(static_cast<int>(config[1]) - 1, row * static_cast<int>(config[1]) / height);
                const double value = std::round(static_cast<double>(config[2] + config[3] * static_cast<float>(sourceX) +
                                                                    config[4] * static_cast<float>(sourceY)));
                buffer[static_cast<std::size_t>(row) * width + column] =
                    static_cast<std::uint8_t>(std::clamp(value, 0.0, 254.0));
            }
        return buffer;
    });
    const std::string name =
        "wall-depth-" + std::to_string(configuration) + "-" + std::to_string(width) + "x" + std::to_string(height) + ".depth8";
    const int result = static_cast<int>(textures.size());
    textures.push_back(StoreArt(files, name, width, height, "depth8", depths));
    wallDepthTextures.Set(key, result);
    return result;
}

}  // namespace SimsSimulation
