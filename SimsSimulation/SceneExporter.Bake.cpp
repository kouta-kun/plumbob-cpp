// What the walls and floors of the game's files are composed into, all of it (no C# counterpart): ArtPictures.bin.
#include <algorithm>
#include <set>
#include <tuple>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/WallpaperCatalog.hpp"
#include "SimsSimulation/ArtPictures.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;

std::vector<std::uint8_t> SceneExporter::ComposeFloor(const DepthFrame& frame, const std::vector<PaletteColor>& colors, bool road) {
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(frame.Width) * static_cast<std::size_t>(frame.Height) * 4);
    for (std::size_t pixel = 0; pixel < frame.Indices.size(); pixel++) {
        if (frame.Alpha[pixel] == 0) continue;
        if (frame.Indices[pixel] >= colors.size()) {
            return {};
        }
        const PaletteColor color = colors[frame.Indices[pixel]];
        const std::size_t at = pixel * 4;
        bytes[at] = color.Red;
        bytes[at + 1] = color.Green;
        bytes[at + 2] = color.Blue;
        bytes[at + 3] = static_cast<std::uint8_t>(std::clamp((frame.Alpha[pixel] * 255 + 15) / 31, 0, 255));
        // Sims.exe tints bright white line pixels yellow on road floor patterns 10 and 11.
        if (road && std::min(color.Red, std::min(color.Green, color.Blue)) > 64) {
            bytes[at + 1] = static_cast<std::uint8_t>(static_cast<float>(color.Green) * 0.8f);
            bytes[at + 2] = static_cast<std::uint8_t>(static_cast<float>(color.Blue) * 0.12f);
        }
    }
    // Bleed edge texels into transparent diamond border pixels to prevent bilinear seams.
    int firstOpaqueRow = -1;
    int lastOpaqueRow = -1;
    for (int py = 0; py < frame.Height; py++) {
        const int rowStart = py * frame.Width;
        int firstX = -1;
        int lastX = -1;
        for (int px = 0; px < frame.Width; px++) {
            if (bytes[static_cast<std::size_t>((rowStart + px) * 4 + 3)] == 0) continue;
            if (firstX < 0) firstX = px;
            lastX = px;
        }
        if (firstX < 0) continue;
        if (firstOpaqueRow < 0) firstOpaqueRow = py;
        lastOpaqueRow = py;
        const auto leftAt = static_cast<std::size_t>((rowStart + firstX) * 4);
        for (int px = 0; px < firstX; px++) {
            const auto dst = static_cast<std::size_t>((rowStart + px) * 4);
            bytes[dst] = bytes[leftAt];
            bytes[dst + 1] = bytes[leftAt + 1];
            bytes[dst + 2] = bytes[leftAt + 2];
            bytes[dst + 3] = 255;
        }
        const auto rightAt = static_cast<std::size_t>((rowStart + lastX) * 4);
        for (int px = lastX + 1; px < frame.Width; px++) {
            const auto dst = static_cast<std::size_t>((rowStart + px) * 4);
            bytes[dst] = bytes[rightAt];
            bytes[dst + 1] = bytes[rightAt + 1];
            bytes[dst + 2] = bytes[rightAt + 2];
            bytes[dst + 3] = 255;
        }
    }
    const auto rowBytes = static_cast<std::size_t>(frame.Width) * 4;
    if (firstOpaqueRow > 0)
        for (int py = 0; py < firstOpaqueRow; py++)
            std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(firstOpaqueRow) * rowBytes), rowBytes,
                        bytes.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(py) * rowBytes));
    if (lastOpaqueRow >= 0 && lastOpaqueRow < frame.Height - 1)
        for (int py = lastOpaqueRow + 1; py < frame.Height; py++)
            std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(lastOpaqueRow) * rowBytes), rowBytes,
                        bytes.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(py) * rowBytes));
    return bytes;
}

void SceneExporter::BakeArchitectureArt(const std::string& gameRoot, const ArtSink& sink) {
    using SimsEngine::World::FloorCatalog;
    using SimsEngine::World::WallpaperCatalog;
    constexpr int WallZoom = 1, FloorZoom = 2;  // the medium one, in each one's numbering
    const auto walls = FloorCatalog::TryOpenCoreIff(gameRoot, "walls.iff");
    const auto floors = FloorCatalog::TryOpenCoreIff(gameRoot, "floors.iff");

    // The masks of the styles walls.iff has, each once.
    struct Mask {
        const IffChunk* Chunk;
        bool Down, Soft;
    };
    std::vector<Mask> masks;
    if (walls) {
        for (int style = 1; style <= 0xff; style++) {
            if (style > 21 && style != ScaffoldWallStyle) continue;
            for (const bool down : {false, true}) {
                const auto base = static_cast<std::uint16_t>(style);
                const auto* chunk = walls->Find(ResourceType::Spr1, WallMaskId(base, down, WallZoom));
                const bool soft = IsFenceStyle(base);
                if (chunk && std::none_of(masks.begin(), masks.end(), [&](const Mask& mask) {
                        return mask.Chunk == chunk && mask.Down == down && mask.Soft == soft;
                    }))
                    masks.push_back({chunk, down, soft});
            }
        }
    }

    // The sizes of the art met, which the masks are then made for.
    std::set<std::tuple<int, int, int>> sizes;  // frame, width, height
    const auto wall = [&](const IffFile& file, int spriteId) {
        const auto* chunk = file.Find(ResourceType::Spr1, static_cast<std::uint16_t>(spriteId));
        if (!chunk) return;
        const auto sprite = CachedSprite(file, *chunk);
        const auto colors = PaletteFor(file, WallPaletteId(sprite->PaletteId()));
        if (!colors || colors->empty()) return;
        const int frames = static_cast<int>(std::min(sprite->Frames().size(), std::size_t{4}));
        for (int frame = 0; frame < frames; frame++) {
            const IndexedFrame& art = sprite->Frames()[static_cast<std::size_t>(frame)];
            // The art alone: composed with a mask that hides nothing.
            IndexedFrame whole = art;
            std::fill(whole.Opaque.begin(), whole.Opaque.end(), 1);
            const auto made = ComposeWall(art, *colors, whole, frame, WallZoom, false, false);
            sink(ArtPictures::Name('a', file.Source(), spriteId), static_cast<std::uint32_t>(frame), made.Width, made.Height,
                 made.Bytes);
            sizes.insert({frame, art.Width, art.Height});
        }
        // The fences.
        for (const auto& mask : masks) {
            if (!mask.Soft) continue;
            const auto maskSprite = CachedSprite(*walls, *mask.Chunk);
            for (int frame = 0; frame < std::min(frames, static_cast<int>(maskSprite->Frames().size())); frame++) {
                for (const bool sealTop : {false, true}) {
                    if (sealTop && mask.Down) continue;
                    const auto made = ComposeWall(sprite->Frames()[static_cast<std::size_t>(frame)], *colors,
                                                  maskSprite->Frames()[static_cast<std::size_t>(frame)], frame, WallZoom,
                                                  sealTop, true);
                    sink(ArtPictures::Name('w', file.Source(), spriteId),
                         ArtPictures::WallVariant(mask.Chunk->Id, frame, sealTop), made.Width, made.Height, made.Bytes);
                }
            }
        }
    };
    // A mask scaled to the art it cuts, as ComposeWall samples it: white where the wall shows.
    const auto maskFor = [&](const IffChunk& chunk, int frame, int width, int height) {
        const auto sprite = CachedSprite(*walls, chunk);
        if (frame >= static_cast<int>(sprite->Frames().size())) return;
        const IndexedFrame& mask = sprite->Frames()[static_cast<std::size_t>(frame)];
        std::vector<std::uint8_t> rgba(static_cast<std::size_t>(width) * height * 4);
        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++)
                if (mask.Opaque[static_cast<std::size_t>((y * mask.Height / height) * mask.Width + x * mask.Width / width)])
                    std::fill_n(&rgba[(static_cast<std::size_t>(y) * width + x) * 4], 4, 255);
        sink(ArtPictures::Name('m', walls->Source(), chunk.Id), ArtPictures::MaskVariant(frame, width, height), width, height,
             rgba);
    };
    const auto floor = [&](const IffFile& file, int spriteId, bool road) {
        const auto* chunk = file.Find(ResourceType::Spr2, static_cast<std::uint16_t>(spriteId));
        if (!chunk) return;
        const DepthSprite sprite = DepthSprite::Read(file, *chunk);
        if (sprite.Frames().empty()) return;
        const DepthFrame& frame = sprite.Frames()[0];
        if (frame.Width <= 0 || frame.Height <= 0 || static_cast<int>(frame.Indices.size()) != frame.Width * frame.Height ||
            frame.Alpha.size() != frame.Indices.size())
            return;
        const auto colors = PaletteFor(file, sprite.PaletteId());
        if (!colors) return;
        const auto made = ComposeFloor(frame, *colors, road);
        if (!made.empty()) sink(ArtPictures::Name('f', file.Source(), spriteId), road, frame.Width, frame.Height, made);
    };

    if (walls) {
        for (int pattern = 0; pattern < 256; pattern++) wall(*walls, WallPatternId(static_cast<std::uint16_t>(pattern), WallZoom));
        for (const int pattern : {65534, 65535}) wall(*walls, WallPatternId(static_cast<std::uint16_t>(pattern), WallZoom));
    }
    if (floors)
        for (int pattern = 1; pattern < 255; pattern++)
            floor(*floors, pattern + FloorZoom * 256, pattern == 10 || pattern == 11);
    // The wallpapers and floors in files of their own.
    if (walls) {
        for (const auto& entry : WallpaperCatalog::DynamicEntries(gameRoot)) {
            try {
                const auto file = entry.Open();
                for (const int id : {1793, 2049, 1})
                    if (file->Find(ResourceType::Spr1, static_cast<std::uint16_t>(id))) {
                        wall(*file, id);
                        break;
                    }
            } catch (const std::exception&) {
            }
        }
    }
    for (const auto& entry : FloorCatalog::DynamicEntries(gameRoot)) {
        try {
            floor(*entry.Open(), 1 + FloorZoom * 256, false);
        } catch (const std::exception&) {
        }
    }
    for (const auto& mask : masks)
        if (!mask.Soft)
            for (const auto& [frame, width, height] : sizes) maskFor(*mask.Chunk, frame, width, height);
}

}  // namespace SimsSimulation
