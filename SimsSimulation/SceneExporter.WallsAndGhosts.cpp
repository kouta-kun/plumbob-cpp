// SceneExporter.WallsAndGhosts.cs
#include <algorithm>
#include <cmath>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotRoadMarkings.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsSimulation/SceneDepth.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::World::LotFloors;
using SimsEngine::World::LotRoadMarkings;
using SimsEngine::World::LotWalls;

std::optional<LotArray> SceneExporter::ReadArray(const IffFile& lot, int id) {
    const IffChunk* chunk = lot.Find(ResourceType::Parse("Arry"), static_cast<std::uint16_t>(id));
    if (chunk == nullptr) return std::nullopt;
    return LotArray::Read(lot, *chunk);
}

std::optional<LotArray> SceneExporter::ReadWalls(const IffFile& lot, int level) {
    auto advanced = ReadArray(lot, LotWalls::AdvancedChunkId(level));
    if (advanced && advanced->ElementSize() >= 14) return advanced;
    return ReadArray(lot, LotWalls::LegacyChunkId(level));
}

std::vector<float> SceneExporter::ReadHeights(const IffFile& lot) {
    std::vector<float> heights(Size * Size);
    auto array = ReadArray(lot, 0);
    if (!array) return heights;
    for (int x = 0; x < Size; x++)
        for (int y = 0; y < Size; y++) heights[x * Size + y] = static_cast<float>(array->Element(x, y)[1] * 10);
    return heights;
}

std::vector<std::int16_t> SceneExporter::TerrainHeights(const IffFile& lot, int lotSize) {
    std::vector<std::int16_t> result(static_cast<std::size_t>(lotSize) * lotSize);
    auto array = ReadArray(lot, 0);
    if (!array) return result;
    for (int y = 0; y < lotSize; y++)
        for (int x = 0; x < lotSize; x++) result[y * lotSize + x] = array->Element(x, y)[1];
    return result;
}

std::vector<std::uint8_t> SceneExporter::ReadGrass(const IffFile& lot) {
    std::vector<std::uint8_t> grass(Size * Size, 127);
    auto array = ReadArray(lot, 6);
    if (!array) return grass;
    for (int x = 0; x < Size; x++)
        for (int y = 0; y < Size; y++)
            // Arry 6 stores grass state as a signed delta subtracted from 127.
            grass[x * Size + y] = static_cast<std::uint8_t>(127 - array->Element(x, y)[0]);
    return grass;
}

std::vector<std::uint16_t> SceneExporter::ReadFloors(const IffFile& lot, int level) {
    std::vector<std::uint16_t> floors(Size * Size);
    auto advanced = ReadArray(lot, LotFloors::AdvancedChunkId(level));
    auto standard = ReadArray(lot, LotFloors::LegacyChunkId(level));
    if (advanced && advanced->ElementSize() >= 2) {
        for (int x = 0; x < Size; x++)
            for (int y = 0; y < Size; y++)
                floors[x * Size + y] = Base::BinaryPrimitives::ReadUInt16LittleEndian(advanced->Element(x, y).first(2));
    } else if (standard) {
        for (int x = 0; x < Size; x++)
            for (int y = 0; y < Size; y++) floors[x * Size + y] = standard->Element(x, y)[0];
    }
    if (level == 1) {
        auto pool = ReadArray(lot, 9);
        auto water = ReadArray(lot, 10);
        const std::uint8_t waterSentinel = water && water->Element(0, 0)[0] == 0xff ? 0xff : 0;
        for (int x = 0; x < Size; x++)
            for (int y = 0; y < Size; y++) {
                auto& floor = floors[x * Size + y];
                if (pool && pool->Element(x, y)[0] < 0x10)
                    floor = 65535;
                else if (pool && pool->Element(x, y)[0] == 0x10 && floor == 0)
                    floor = 12;
                else if (water && water->Element(x, y)[0] != waterSentinel && floor == 0)
                    floor = 65534;
            }
        LotRoadMarkings::AlignWithRuns(floors, Size);
    }
    return floors;
}

std::uint16_t SceneExporter::WallStyle0(Base::ByteSpan tile) {
    return tile.size() >= 14 ? Base::BinaryPrimitives::ReadUInt16LittleEndian(tile.subspan(2, 2)) : tile[2];
}
std::uint16_t SceneExporter::WallStyle1(Base::ByteSpan tile) {
    return tile.size() >= 14 ? Base::BinaryPrimitives::ReadUInt16LittleEndian(tile.subspan(4, 2)) : tile[3];
}
std::uint16_t SceneExporter::WallPattern(Base::ByteSpan tile, int slot) {
    return tile.size() >= 14 ? Base::BinaryPrimitives::ReadUInt16LittleEndian(tile.subspan(6 + (slot - 4) * 2, 2))
                             : tile[slot];
}

XObject* SceneExporter::ContainmentParent(SimulationWorld& world, XObject& entity) {
    std::int16_t key = entity[ObjectData::ContainerId] > 0 ? entity[ObjectData::ContainerId]
                       : entity[ObjectData::SlotHierNumber] > 0 && entity[ObjectData::ParentId] > 0
                           ? entity[ObjectData::ParentId]
                           : std::int16_t{0};
    if (key <= 0) return nullptr;
    // ContainerId/ParentId store object-table slot keys, not raw ObjectIds.
    if (XObject* local = entity.ObjectTableEntry(key)) return local;
    return world.ObjectTableEntry(key);
}

// XPerson.Slots[2] holds logical slot 1 (head bone) because Slots[0] is a sentinel record.
bool SceneExporter::HeadSlotTargets(SimulationWorld& world, XPerson& owner, const XObject* attached) {
    if (owner.Slots.size() <= 2) return false;
    const std::int16_t key = owner.Slots[2];
    if (key == 0) return false;
    XObject* target = owner.ObjectTableEntry(key);
    if (target == nullptr) target = world.ObjectTableEntry(key);
    return target == attached;
}

Base::Vector3 SceneExporter::ResolveObjectPosition(
    XObject& entity, XObject* container, const std::function<Base::Vector3(const ObjectPosition&)>& rootPosition,
    const std::function<Base::Vector3(XPerson&)>& headPosition,
    const std::function<Base::Vector3(XObject&, int)>& authoredSlotPosition,
    const std::function<Base::Vector3(XPerson&)>& handPosition,
    const std::function<Base::Vector3(XPerson&)>& pelvisPosition,
    const std::function<Base::Vector3(XPerson&)>& headAttachmentPosition) {
    const int hierarchySlot = entity[ObjectData::SlotHierNumber];
    auto* containerPerson = dynamic_cast<XPerson*>(container);
    const bool entityIsPerson = dynamic_cast<XPerson*>(&entity) != nullptr;
    if (hierarchySlot == 2 && containerPerson && entityIsPerson) return headPosition(*containerPerson);
    if ((hierarchySlot == 1 || hierarchySlot == 5) && containerPerson && !entityIsPerson && handPosition)
        return handPosition(*containerPerson);
    if (hierarchySlot == 3 && containerPerson && !entityIsPerson && pelvisPosition)
        return pelvisPosition(*containerPerson);
    if (hierarchySlot == 4 && containerPerson && !entityIsPerson && headAttachmentPosition)
        return headAttachmentPosition(*containerPerson);
    if (hierarchySlot > 0 && container != nullptr) return authoredSlotPosition(*container, hierarchySlot - 1);
    return rootPosition(entity.Position);
}

bool SceneExporter::IsHierarchyContained(const XObject* entity) {
    return entity != nullptr && (*entity)[ObjectData::SlotHierNumber] > 0 &&
           ((*entity)[ObjectData::ContainerId] > 0 || (*entity)[ObjectData::ParentId] > 0);
}

std::pair<float, float> SceneExporter::RotateCardinalOffset(int direction, float dx, float dy) {
    switch (direction & 7) {
        case 0: return {dx, dy};
        case 2: return {-dy, dx};
        case 4: return {-dx, -dy};
        case 6: return {dy, -dx};
        default: return {0.0f, 0.0f};
    }
}

std::pair<float, float> SceneExporter::SpriteDepth(const LotCamera& camera, Base::Vector3 centre, Base::Vector3 offset) {
    constexpr float HalfStep = 1.0f / 97.97959f;  // 1 / (40 * sqrt(6))
    const auto anchor = camera.CameraPoint(centre.X + offset.X / 16.0f, centre.Y + offset.Y / 16.0f);
    const float altitude = centre.Z + offset.Z / 5.0f;
    return {SceneDepth::Project(anchor.X + 200.0f * HalfStep, anchor.Y + 200.0f * HalfStep, altitude),
            SceneDepth::Project(anchor.X - 54.0f * HalfStep, anchor.Y - 54.0f * HalfStep, altitude)};
}

void SceneExporter::SoftenBakedRim(std::vector<std::uint8_t>& rgba, int width, int height) {
    auto Opaque = [&](int x, int y) {
        return x < 0 || y < 0 || x >= width || y >= height || rgba[(static_cast<std::size_t>(y) * width + x) * 4 + 3] != 0;
    };
    std::vector<std::uint8_t> rim(static_cast<std::size_t>(width) * height, 0);
    std::vector<float> cover(static_cast<std::size_t>(width) * height, 0.0f);
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            if (rgba[(static_cast<std::size_t>(y) * width + x) * 4 + 3] == 0) continue;
            int opaque = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++)
                    if (Opaque(x + dx, y + dy)) opaque++;
            if (opaque == 9) continue;
            rim[y * width + x] = 1;
            cover[y * width + x] = std::clamp(1.5f * static_cast<float>(opaque) / 9.0f - 0.25f, 0.2f, 1.0f);
        }

    const std::vector<std::uint8_t> source = rgba;
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            const int index = y * width + x;
            if (!rim[index]) continue;
            const int at = index * 4;
            rgba[at + 3] = static_cast<std::uint8_t>(std::nearbyint(cover[index] * 255.0f));
            float r = 0, g = 0, b = 0, weight = 0;
            for (int dy = -2; dy <= 2; dy++)
                for (int dx = -2; dx <= 2; dx++) {
                    const int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
                    const int n = ny * width + nx;
                    if (rim[n] || source[n * 4 + 3] == 0) continue;
                    const float w = 1.0f / static_cast<float>(dx * dx + dy * dy);
                    r += static_cast<float>(source[n * 4]) * w;
                    g += static_cast<float>(source[n * 4 + 1]) * w;
                    b += static_cast<float>(source[n * 4 + 2]) * w;
                    weight += w;
                }
            if (weight == 0) continue;
            r /= weight;
            g /= weight;
            b /= weight;
            const float dr = static_cast<float>(source[at]) - r, dg = static_cast<float>(source[at + 1]) - g,
                        db = static_cast<float>(source[at + 2]) - b;
            if (dr * dr + dg * dg + db * db < 12.0f * 12.0f) continue;
            rgba[at] = static_cast<std::uint8_t>(std::nearbyint(r));
            rgba[at + 1] = static_cast<std::uint8_t>(std::nearbyint(g));
            rgba[at + 2] = static_cast<std::uint8_t>(std::nearbyint(b));
        }
}

std::shared_ptr<const std::vector<PaletteColor>> SceneExporter::PaletteFor(const IffFile& file, int paletteId) {
    objectPaletteCache.TrimIfNeeded(1024);
    return *objectPaletteCache.GetOrAdd({&file, paletteId}, [&]() -> std::shared_ptr<const std::vector<PaletteColor>> {
        // SPR2/SPR# PaletteId is a PALT chunk ID (often >= 1000), not an index.
        const IffChunk* chunk = paletteId >= 0 && paletteId <= 65535
                                    ? file.Find(ResourceType::Palt, static_cast<std::uint16_t>(paletteId))
                                    : nullptr;
        if (chunk == nullptr) {
            const auto all = file.OfType(ResourceType::Palt);
            if (!all.empty()) chunk = all.front();
        }
        if (chunk == nullptr) return nullptr;
        return std::make_shared<const std::vector<PaletteColor>>(Palette::Read(file, *chunk).Colors());
    });
}

SceneExporter::DgrpPart SceneExporter::ReadDgrpPart(const IffFile& file, const DrawGroupSprite& part, std::int16_t objectId,
                                                    Base::HashSet<std::string>* missingResources) {
    const std::string prefix = "object:" + std::to_string(objectId) + ":sprite:" + std::to_string(part.SpriteId);
    const IffChunk* sprChunk = file.Find(ResourceType::Spr2, static_cast<std::uint16_t>(part.SpriteId));
    if (sprChunk != nullptr) {
        auto art = CachedDepthSprite(file, *sprChunk);
        if (part.Frame < 0 || part.Frame >= static_cast<int>(art->Frames().size())) {
            if (missingResources)
                missingResources->Add(prefix + ":frame:" + std::to_string(part.Frame) + ":frames:" +
                                      std::to_string(art->Frames().size()));
            return {};
        }
        const DepthFrame& depthFrame = art->Frames()[static_cast<std::size_t>(part.Frame)];
        return {&depthFrame, nullptr, depthFrame.Width, depthFrame.Height, art->PaletteId(), art};
    }
    const IffChunk* legacyChunk = file.Find(ResourceType::Spr1, static_cast<std::uint16_t>(part.SpriteId));
    if (legacyChunk == nullptr) {
        if (missingResources) missingResources->Add(prefix + ":chunk-absent");
        return {};
    }
    auto legacyArt = CachedSprite(file, *legacyChunk);
    if (part.Frame < 0 || part.Frame >= static_cast<int>(legacyArt->Frames().size())) {
        if (missingResources)
            missingResources->Add(prefix + ":frame:" + std::to_string(part.Frame) + ":frames:" +
                                  std::to_string(legacyArt->Frames().size()));
        return {};
    }
    const IndexedFrame& legacyFrame = legacyArt->Frames()[static_cast<std::size_t>(part.Frame)];
    return {nullptr, &legacyFrame, legacyFrame.Width, legacyFrame.Height, legacyArt->PaletteId(), legacyArt};
}

SceneExporter::ByteArray SceneExporter::GetPartRgbaBytes(const IffFile& file, const DrawGroupSprite& part, const DepthFrame* frame,
                                                         const IndexedFrame* legacy, int width, int height, int paletteId) {
    const auto palette = PaletteFor(file, paletteId);
    if (!palette) return nullptr;
    const bool doubleAlpha = (part.Flags & 0x10) != 0;
    const int spriteKey = part.SpriteId | (doubleAlpha ? 0x1000000 : 0);
    partRgbaBytesCache.TrimIfNeeded(4096);
    return partRgbaBytesCache.GetOrAdd({&file, paletteId, spriteKey | (frame == nullptr ? 0x2000000 : 0), part.Frame}, [&] {
        std::vector<std::uint8_t> buffer(static_cast<std::size_t>(width) * height * 4);
        for (int pixel = 0; pixel < width * height; pixel++) {
            // Sims.exe culls 5-bit SPR2 alpha values below 8 as transparent.
            const bool visible = frame != nullptr ? frame->Alpha[pixel] >= 8 : legacy->Opaque[pixel] != 0;
            if (!visible) continue;
            const PaletteColor color = (*palette).at(frame != nullptr ? frame->Indices[pixel] : legacy->Indices[pixel]);
            const int at = pixel * 4;
            buffer[at] = color.Red;
            buffer[at + 1] = color.Green;
            buffer[at + 2] = color.Blue;
            std::uint8_t alpha = frame == nullptr ? std::uint8_t{255}
                                                  : static_cast<std::uint8_t>(std::clamp((frame->Alpha[pixel] * 255 + 15) / 31, 0, 255));
            if (doubleAlpha) alpha = alpha < 0x80 ? static_cast<std::uint8_t>(alpha << 1) : std::uint8_t{0xff};
            buffer[at + 3] = alpha;
        }
        return buffer;
    });
}

SceneExporter::ByteArray SceneExporter::GetPartDepthBytes(const IffFile& file, const DrawGroupSprite& part, const DepthFrame& frame) {
    partDepthBytesCache.TrimIfNeeded(4096);
    return partDepthBytesCache.GetOrAdd({&file, part.SpriteId, part.Frame}, [&] {
        std::vector<std::uint8_t> buffer(frame.Depth.size());
        for (std::size_t pixel = 0; pixel < buffer.size(); pixel++)
            buffer[pixel] = frame.Alpha[pixel] < 8 ? std::uint8_t{255} : frame.Depth[pixel];
        return buffer;
    });
}

SceneExporter::ByteArray SceneExporter::ReadGeneratedOrStoredTextureBytes(const FileMap& files, const std::string& directory,
                                                                          const std::string& fileName) {
    ByteArray bytes;
    if (files.TryGetValue(fileName, bytes)) return bytes;
    if (!directory.empty()) {
        const std::string fullPath = Base::Path::Combine(directory, fileName);
        if (auto stored = InMemorySessionAssets::TryReadBytes(fullPath)) return stored;
        if (Base::FileExists(fullPath)) return std::make_shared<const std::vector<std::uint8_t>>(Base::ReadAllBytes(fullPath));
    }
    throw Base::KeyNotFoundException("Missing wall texture bytes for '" + fileName + "'.");
}

int SceneExporter::SplitVerticalWallTexture(int leftTexture, int rightTexture, std::vector<Texture>& textures, FileMap& files,
                                            SplitTextures& splitTextures, const std::string& directory) {
    if (leftTexture < 0) return rightTexture;
    if (rightTexture < 0 || leftTexture == rightTexture) return leftTexture;
    const SplitKey key{leftTexture, rightTexture};
    int cached = 0;
    if (splitTextures.TryGetValue(key, cached)) return cached;
    const Texture left = textures[static_cast<std::size_t>(leftTexture)];
    const Texture right = textures[static_cast<std::size_t>(rightTexture)];
    if (left.Width != right.Width || left.Height != right.Height || left.Encoding != "rgba" || right.Encoding != "rgba")
        return rightTexture;
    const int width = left.Width;
    const int height = left.Height;
    const int half = width / 2;
    const auto leftBytes = ReadGeneratedOrStoredTextureBytes(files, directory, left.File);
    const auto rightBytes = ReadGeneratedOrStoredTextureBytes(files, directory, right.File);
    std::vector<std::uint8_t> combined(static_cast<std::size_t>(width) * height * 4);
    const std::size_t leftRowBytes = static_cast<std::size_t>(half) * 4;
    const std::size_t rightRowBytes = static_cast<std::size_t>(width - half) * 4;
    const std::size_t stride = static_cast<std::size_t>(width) * 4;
    for (int row = 0; row < height; row++) {
        const std::size_t rowOffset = static_cast<std::size_t>(row) * stride;
        std::copy_n(leftBytes->begin() + rowOffset, leftRowBytes, combined.begin() + rowOffset);
        std::copy_n(rightBytes->begin() + rowOffset + leftRowBytes, rightRowBytes, combined.begin() + rowOffset + leftRowBytes);
    }
    const std::string name = "wall-split-" + Base::Path::GetFileNameWithoutExtension(left.File) + "-" +
                             Base::Path::GetFileNameWithoutExtension(right.File) + ".rgba";
    files.Set(name, std::make_shared<const std::vector<std::uint8_t>>(std::move(combined)));
    const int result = static_cast<int>(textures.size());
    textures.push_back(Texture{name, width, height, "rgba"});
    splitTextures.Set(key, result);
    return result;
}

}  // namespace SimsSimulation
