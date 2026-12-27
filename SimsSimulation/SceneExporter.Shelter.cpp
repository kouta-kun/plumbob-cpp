// SceneExporter.cs: the architecture fingerprint, the per-lot shelter cache and the roof coverage queries,
// plus the lot material maps and shared artwork tables of SceneExporter.WallsAndGhosts.cs.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/PersistStream.hpp"
#include "SimsEngine/Formats/PersistWriter.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/World/LotRoof.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/WallpaperCatalog.hpp"
#include "SimsSimulation/BitmapCodec.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using namespace SimsEngine::World;

namespace {

const ResourceType ArryType = ResourceType::Parse("Arry");
const ResourceType RoofType = ResourceType::Parse("ROOF");

constexpr std::array<std::pair<float, float>, 8> EaveOffsets{{
    {0.45f, 0.f}, {-0.45f, 0.f}, {0.f, 0.45f}, {0.f, -0.45f},
    {0.32f, 0.32f}, {-0.32f, 0.32f}, {0.32f, -0.32f}, {-0.32f, -0.32f},
}};

// ConditionalWeakTable<IffFile, ...> keyed by address. A lot file is kept alive for as long as a scene is built from
// it, so address reuse only happens after a fingerprint-checked miss anyway.
std::mutex shelterMutex;
std::unordered_map<const IffFile*, std::shared_ptr<SceneExporter::ShelterCacheEntry>> cachedShelters;
std::unordered_map<const IffFile*, std::uint64_t> cachedLotFingerprints;

std::mutex speechMutex;
std::unordered_map<std::string, bool> speechBuffersCache;

std::mutex artworkMutex;
std::unordered_map<std::string, std::shared_ptr<const IffFile>> artworkFiles;
std::unordered_map<std::string, std::shared_ptr<const IffFile>> optionalArtworkFiles;
std::unordered_map<std::string, std::unique_ptr<Base::Dictionary<int, DynamicMaterialEntry>>> dynamicFloors;
std::unordered_map<std::string, std::unique_ptr<Base::Dictionary<int, DynamicMaterialEntry>>> dynamicWalls;

constexpr std::uint64_t FnvOffset = 14695981039346656037ULL;
constexpr std::uint64_t FnvPrime = 1099511628211ULL;

bool IsWhite(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }
std::string Trimmed(const std::string& text) {
    std::size_t a = 0, b = text.size();
    while (a < b && IsWhite(text[a])) a++;
    while (b > a && IsWhite(text[b - 1])) b--;
    return text.substr(a, b - a);
}

}  // namespace

bool SceneExporter::HasProductSpeechBuffers(const std::string& gameRoot) {
    {
        const std::lock_guard lock(speechMutex);
        const auto found = speechBuffersCache.find(gameRoot);
        if (found != speechBuffersCache.end()) return found->second;
    }
    bool result = false;
    const std::string path = Base::Path::Combine(Base::Path::Combine(gameRoot, "UIGraphics"), "UIGraphics.far");
    if (Base::FileExists(path)) {
        try {
            const auto archive = FarArchive::Open(path);
            const auto* medium = archive->Find("Other/SpeechMedium.bmp");
            const auto* large = archive->Find("Other/SpeechLarge.bmp");
            if (medium != nullptr && large != nullptr) {
                // Headers only: decoded, the large one is 450 KB, which a running PS2 may not have in one piece.
                for (const auto* entry : {medium, large})
                    BitmapCodec::Check(archive->ReadSliceBytes(entry->Offset, std::min(entry->Size, 54)),
                                       static_cast<std::size_t>(entry->Size));
                result = true;
            }
        } catch (const Base::IOException&) {
            result = false;
        } catch (const Base::InvalidDataException&) {
            result = false;
        }
    }
    const std::lock_guard lock(speechMutex);
    return speechBuffersCache.try_emplace(gameRoot, result).first->second;
}

std::uint64_t SceneExporter::HashLotArchitecture(const IffFile& lot) {
    std::uint64_t hash = FnvOffset;
    const auto mix = [&](std::uint64_t value) {
        hash ^= value;
        hash *= FnvPrime;
    };
    const auto mixSpan = [&](Base::ByteSpan span) {
        mix(static_cast<std::uint64_t>(span.size()));
        std::size_t i = 0;
        for (; i + 8 <= span.size(); i += 8) {
            std::uint64_t word;
            std::memcpy(&word, span.data() + i, 8);
            mix(word);
        }
        for (; i < span.size(); i++) mix(span[i]);
    };
    for (const auto& chunk : lot.Chunks()) {
        if (chunk.Type == ArryType) {
            const int rem = chunk.Id % 100;
            if (chunk.Id == 0 || rem == 1 || rem == 2 || rem == 8 || rem == 11 || rem == 12) {
                mix(chunk.Id);
                mixSpan(chunk.Data().Span());
            }
        } else if (chunk.Type == RoofType || chunk.Type == LotRoofPlan::ChunkType || chunk.Type == LotFoundation::ChunkType) {
            mix(chunk.Id);
            mixSpan(chunk.Data().Span());
        }
    }
    mix(std::bit_cast<std::uint32_t>(LotRoof::Read(lot).Pitch()));
    return hash;
}

void SceneExporter::ForgetFileCaches() {
    groupCache.TrimIfNeeded(0);
    depthSpriteCache.TrimIfNeeded(0);
    spriteCache.TrimIfNeeded(0);
    spriteShapeCache.TrimIfNeeded(0);
    objectPaletteCache.TrimIfNeeded(0);
    partRgbaBytesCache.TrimIfNeeded(0);
    partDepthBytesCache.TrimIfNeeded(0);
    wallRgbaBytesCache.TrimIfNeeded(0);
    floorShadowBytesCache.TrimIfNeeded(0);
    loweredJunctionDepthBytesCache.TrimIfNeeded(0);
    const std::lock_guard lock(shelterMutex);
    cachedShelters.clear();
    cachedLotFingerprints.clear();
}

std::uint64_t SceneExporter::LotArchitectureFingerprint(const IffFile& lot) {
    {
        const std::lock_guard lock(shelterMutex);
        const auto found = cachedLotFingerprints.find(&lot);
        if (found != cachedLotFingerprints.end()) return found->second;
    }
    const std::uint64_t value = HashLotArchitecture(lot);
    const std::lock_guard lock(shelterMutex);
    return cachedLotFingerprints.try_emplace(&lot, value).first->second;
}

std::uint64_t SceneExporter::ArchitectureFingerprint(const IffFile& lot, SimulationWorld& world) {
    std::uint64_t hash = FnvOffset;
    const auto mix = [&](std::uint64_t value) {
        hash ^= value;
        hash *= FnvPrime;
    };
    mix(LotArchitectureFingerprint(lot));
    std::optional<std::vector<std::tuple<int, int, int>>> stairTiles;
    for (const XObject* item : world.WalkOrder) {
        const int height = item->Position.Height;
        if (height < 1 || height > LotGeometry::MaxSupportedStories) continue;
        const int tx = item->Position.X >> 4;
        const int ty = item->Position.Y >> 4;
        if (tx < 0 || ty < 0) continue;
        if (item->Data[static_cast<int>(ObjectData::Hidden)] == 0 && item->RoomWord84() >= 0 &&
            item->Data[static_cast<int>(ObjectData::Category)] == 8) {
            mix(1);
            mix(static_cast<std::uint32_t>(height));
            mix(static_cast<std::uint32_t>(tx));
            mix(static_cast<std::uint32_t>(ty));
        }
        if (item->TypeRecord && item->TypeRecord->AutonomyAlternativeTypeFlag == 3) {
            if (!stairTiles) stairTiles.emplace();
            stairTiles->emplace_back(tx, ty, height);
            mix(2);
            mix(static_cast<std::uint32_t>(height));
            mix(static_cast<std::uint32_t>(tx));
            mix(static_cast<std::uint32_t>(ty));
        }
    }
    if (stairTiles) {
        for (const auto& [sx, sy, sLevel] : *stairTiles) {
            bool upperBlocked = false;
            for (const XObject* item : world.WalkOrder) {
                if (dynamic_cast<const XPerson*>(item) != nullptr || item->Position.Height != LotGeometry::OffsetLevel(sLevel, 1)) continue;
                if ((item->Position.X >> 4) == sx && (item->Position.Y >> 4) == sy) {
                    upperBlocked = true;
                    break;
                }
            }
            mix(upperBlocked ? 3ULL : 4ULL);
        }
    }
    return hash;
}

std::shared_ptr<SceneExporter::ShelterCacheEntry> SceneExporter::GetShelterCache(const IffFile& lot, SimulationWorld& world) {
    const std::uint64_t fingerprint = ArchitectureFingerprint(lot, world);
    {
        const std::lock_guard lock(shelterMutex);
        const auto found = cachedShelters.find(&lot);
        if (found != cachedShelters.end() && found->second->Fingerprint == fingerprint) return found->second;
    }
    const int stories = Stories(lot, &world);
    auto entry = std::make_shared<ShelterCacheEntry>();
    entry->Lot = &lot;
    entry->Fingerprint = fingerprint;
    entry->StoriesCount = stories;
    entry->Floors.resize(static_cast<std::size_t>(stories) + 1);
    entry->Walls.resize(static_cast<std::size_t>(stories) + 1);
    for (int level = 1; level <= stories; level++) {
        entry->Floors[static_cast<std::size_t>(level)] = ReadFloors(lot, level);
        entry->Walls[static_cast<std::size_t>(level)] = ReadWalls(lot, level);
    }
    const int maxRoofLevel = stories;
    entry->Roofs.resize(static_cast<std::size_t>(maxRoofLevel) + 1);
    entry->Rooms.resize(static_cast<std::size_t>(maxRoofLevel) + 1);
    entry->RoofableRooms.resize(static_cast<std::size_t>(maxRoofLevel) + 1);
    const auto terrainArray = ReadArray(lot, 0);
    if (terrainArray && terrainArray->Rows() == Size && terrainArray->Width() == Size && terrainArray->ElementSize() == 4) {
        const LotTerrain terrain = LotTerrain::Read(lot);
        const std::vector<XObject*> items = world.WalkOrder;
        auto coverage = LotRoofCoverage::Build(lot, maxRoofLevel, items);
        for (int buildLevel = maxRoofLevel; buildLevel >= 1; buildLevel--) {
            std::shared_ptr<LotRoofCoverage> level;
            coverage.TryGetValue(buildLevel, level);
            entry->Roofs[static_cast<std::size_t>(buildLevel)] = level;

            auto levelRooms = std::make_shared<RoomMap>(RoomMap::Build(lot, buildLevel, Size, Size));
            entry->Rooms[static_cast<std::size_t>(buildLevel)] = levelRooms;
            std::set<std::pair<int, int>> objectTiles;  // tiles holding a visible category-8 object at this level
            for (const XObject* item : items) {
                if (item->Position.Height != buildLevel) continue;
                if (item->Data[static_cast<int>(ObjectData::Hidden)] == 0 && item->RoomWord84() >= 0 &&
                    item->Data[static_cast<int>(ObjectData::Category)] == 8)
                    objectTiles.emplace(item->Position.X >> 4, item->Position.Y >> 4);
            }
            std::set<std::uint16_t> roofable;
            for (const std::uint16_t roomId : levelRooms->RoomIds) {
                const auto tiles = levelRooms->TilesInRoom(roomId);
                const bool flat = std::ranges::all_of(tiles, [&](const auto& tile) {
                    return terrain.IsFlatAt(tile.first, tile.second, terrain.ReferenceHeight(tile.first, tile.second));
                });
                const bool roomOverride = (roomId & 0x3ff) != 0 && std::ranges::any_of(tiles, [&](const auto& tile) {
                    return objectTiles.contains(tile);
                });
                if (flat && (roomOverride || !levelRooms->IsOutside(roomId))) roofable.insert(roomId);
            }
            entry->RoofableRooms[static_cast<std::size_t>(buildLevel)] = std::move(roofable);
        }
    }
    const std::lock_guard lock(shelterMutex);
    const auto found = cachedShelters.find(&lot);
    if (found != cachedShelters.end() && found->second->Fingerprint == fingerprint) return found->second;
    cachedShelters[&lot] = entry;
    return entry;
}

bool SceneExporter::ShelterQuery::IsSheltered(ObjectPosition position) const {
    if (!cache_ || position.Height < 1 || position.X < 0 || position.Y < 0) return false;
    const int tileX = position.X >> 4;
    const int tileY = position.Y >> 4;
    if (tileX < 0 || tileY < 0 || tileX >= lotSize_ || tileY >= lotSize_) return false;
    if (LotGeometry::IsBasement(position.Height)) return true;
    return IsCoveredSubtile(*cache_, position.Height, tileX, tileY, static_cast<float>(position.X & 15) / 16.f,
                            static_cast<float>(position.Y & 15) / 16.f);
}

SceneExporter::ShelterQuery SceneExporter::CaptureShelterQuery(const IffFile* lot, SimulationWorld& world, int lotSize) {
    return lot == nullptr ? ShelterQuery{} : ShelterQuery(GetShelterCache(*lot, world), lotSize);
}

bool SceneExporter::IsShelteredAt(const IffFile* lot, SimulationWorld& world, int lotSize, ObjectPosition position) {
    if (lot == nullptr || position.Height < 1 || position.X < 0 || position.Y < 0) return false;
    const int tileX = position.X >> 4;
    const int tileY = position.Y >> 4;
    if (tileX < 0 || tileY < 0 || tileX >= lotSize || tileY >= lotSize) return false;
    if (LotGeometry::IsBasement(position.Height)) return true;
    const auto cache = GetShelterCache(*lot, world);
    const float fx = static_cast<float>(position.X & 15) / 16.f;
    const float fy = static_cast<float>(position.Y & 15) / 16.f;
    return IsCoveredSubtile(*cache, position.Height, tileX, tileY, fx, fy);
}

bool SceneExporter::IsDirectRoofedAt(const ShelterCacheEntry& cache, int rLevel, float worldTileX, float worldTileY) {
    if (rLevel < 1 || rLevel >= static_cast<int>(cache.Roofs.size())) return false;
    if (worldTileX < 0.f || worldTileY < 0.f || worldTileX >= Size || worldTileY >= Size) return false;
    const auto& coveragePtr = cache.Roofs[static_cast<std::size_t>(rLevel)];
    if (!coveragePtr) return false;
    const LotRoofCoverage& coverage = *coveragePtr;
    const int row = std::clamp(static_cast<int>(std::floor(worldTileY * 2.f)), 0, coverage.Size() - 1);
    const int col = std::clamp(static_cast<int>(std::floor(worldTileX * 2.f)), 0, coverage.Size() - 1);
    const int wx = std::clamp(static_cast<int>(std::floor(worldTileX * 16.f)), 0, Size * 16 - 1);
    const int wy = std::clamp(static_cast<int>(std::floor(worldTileY * 16.f)), 0, Size * 16 - 1);
    if (coverage.HasShaped(row, col)) {
        const int tx = static_cast<int>(std::floor(worldTileX));
        const int ty = static_cast<int>(std::floor(worldTileY));
        for (const auto& roof : coverage.Roofs()) {
            if (roof.Shape != RoofShape::Dormer && roof.Covers(tx, ty)) return !OutsideDiagonalWall(cache, rLevel, tx, ty, wx, wy);
        }
    }
    const auto& rooms = cache.Rooms[static_cast<std::size_t>(rLevel)];
    const auto& roofable = cache.RoofableRooms[static_cast<std::size_t>(rLevel)];
    if (!coverage.Classic() || !rooms || !roofable) return false;
    const std::uint16_t room = rooms->RoomAtPosition(wx, wy);
    if (room == RoomMap::NoRoom || !roofable->contains(room)) return false;
    return coverage.Classic()->Has(row, col);
}

bool SceneExporter::IsRoofFootprintAt(const ShelterCacheEntry& cache, int rLevel, float worldTileX, float worldTileY) {
    if (rLevel < 1 || rLevel >= static_cast<int>(cache.Roofs.size())) return false;
    if (worldTileX < 0.f || worldTileY < 0.f || worldTileX >= Size || worldTileY >= Size) return false;
    const auto& coveragePtr = cache.Roofs[static_cast<std::size_t>(rLevel)];
    if (!coveragePtr) return false;
    const LotRoofCoverage& coverage = *coveragePtr;
    const int tx = static_cast<int>(std::floor(worldTileX));
    const int ty = static_cast<int>(std::floor(worldTileY));
    if (!coverage.UnderUpperFloor(tx, ty)) {
        for (const auto& roof : coverage.Roofs()) {
            if (roof.Shape != RoofShape::Dormer && roof.Covers(tx, ty)) return true;
        }
    }
    const auto& rooms = cache.Rooms[static_cast<std::size_t>(rLevel)];
    const auto& roofable = cache.RoofableRooms[static_cast<std::size_t>(rLevel)];
    if (!coverage.Classic() || !rooms || !roofable) return false;
    const auto& grid = *coverage.Classic();
    const int wx = std::clamp(static_cast<int>(std::floor(worldTileX * 16.f)), 0, Size * 16 - 1);
    const int wy = std::clamp(static_cast<int>(std::floor(worldTileY * 16.f)), 0, Size * 16 - 1);
    const std::uint16_t room = rooms->RoomAtPosition(wx, wy);
    if (room == RoomMap::NoRoom || !roofable->contains(room)) return false;
    const int row = std::clamp(static_cast<int>(std::floor(worldTileY * 2.f)), 0, grid.Size() - 1);
    const int col = std::clamp(static_cast<int>(std::floor(worldTileX * 2.f)), 0, grid.Size() - 1);
    return grid.Has(row, col);
}

bool SceneExporter::OutsideDiagonalWall(const ShelterCacheEntry& cache, int level, int tx, int ty, int wx16, int wy16) {
    const auto& walls = cache.Walls[static_cast<std::size_t>(level)];
    const auto& rooms = cache.Rooms[static_cast<std::size_t>(level)];
    if (!walls || tx >= walls->Rows() || ty >= walls->Width() || (walls->Element(tx, ty)[0] & 0x30) == 0 || !rooms) return false;
    const std::uint16_t room = rooms->RoomAtPosition(wx16, wy16);
    return room == RoomMap::NoRoom || rooms->IsOutside(room);
}

bool SceneExporter::IsCoveredSubtile(const ShelterCacheEntry& cache, int level, int tx, int ty, float fx, float fy) {
    for (int upper = level + 1; upper <= cache.StoriesCount; upper++) {
        if (HasUpperFloorAt(cache.Floors[static_cast<std::size_t>(upper)], cache.Walls[static_cast<std::size_t>(upper)], tx, ty, fx, fy))
            return true;
    }
    const int maxRoofLevel = cache.StoriesCount;
    const float worldX = static_cast<float>(tx) + fx;
    const float worldY = static_cast<float>(ty) + fy;
    for (int rLevel = std::max(level, 1); rLevel <= maxRoofLevel; rLevel++) {
        if (IsDirectRoofedAt(cache, rLevel, worldX, worldY)) return true;
    }
    if (level >= 1 && level <= cache.StoriesCount &&
        HasPavedNonRoadFloorAt(cache.Floors[static_cast<std::size_t>(level)], cache.Walls[static_cast<std::size_t>(level)], tx, ty, fx, fy)) {
        for (int rLevel = level; rLevel <= maxRoofLevel; rLevel++) {
            for (const auto& [dx, dy] : EaveOffsets) {
                if (IsDirectRoofedAt(cache, rLevel, worldX + dx, worldY + dy)) return true;
            }
        }
    }
    return false;
}

std::uint16_t SceneExporter::FloorPatternAt(const std::vector<std::uint16_t>& floors, const std::optional<LotArray>& walls, int tx,
                                            int ty, float fx, float fy) {
    if (floors.empty() || tx < 0 || ty < 0 || tx >= Size || ty >= Size) return 0;
    const int diag = walls && tx < walls->Rows() && ty < walls->Width() ? walls->Element(tx, ty)[0] & 0x30 : 0;
    if (diag == 0x20) {
        const auto tile = walls->Element(tx, ty);
        const std::uint16_t basePattern = floors[static_cast<std::size_t>(tx * Size + ty)] == 255 ? std::uint16_t{0} : floors[static_cast<std::size_t>(tx * Size + ty)];
        const std::uint16_t diagA = WallStyle0(tile);
        const std::uint16_t diagB = WallPattern(tile, 4);
        return diagA == 0 && diagB == 0 ? basePattern : (fx > fy ? diagB : diagA);
    }
    if (diag == 0x10) {
        const auto tile = walls->Element(tx, ty);
        const std::uint16_t basePattern = floors[static_cast<std::size_t>(tx * Size + ty)] == 255 ? std::uint16_t{0} : floors[static_cast<std::size_t>(tx * Size + ty)];
        const std::uint16_t diagA = WallStyle0(tile);
        const std::uint16_t diagB = WallPattern(tile, 4);
        return diagA == 0 && diagB == 0 ? basePattern : (fx + fy < 1.f ? diagA : diagB);
    }
    return floors[static_cast<std::size_t>(tx * Size + ty)];
}

bool SceneExporter::HasUpperFloorAt(const std::vector<std::uint16_t>& floors, const std::optional<LotArray>& walls, int tx, int ty,
                                    float fx, float fy) {
    const std::uint16_t pattern = FloorPatternAt(floors, walls, tx, ty, fx, fy);
    return pattern > 0 && pattern < 65534 && pattern != 255;
}

bool SceneExporter::HasPavedNonRoadFloorAt(const std::vector<std::uint16_t>& floors, const std::optional<LotArray>& walls, int tx,
                                           int ty, float fx, float fy) {
    const std::uint16_t pattern = FloorPatternAt(floors, walls, tx, ty, fx, fy);
    // C# pattern precedence: `is > 0 and < 65534 && != 255 && pattern is < 9 or > 11`
    return pattern > 0 && pattern < 65534 && pattern != 255 && (pattern < 9 || pattern > 11);
}

IffFile SceneExporter::WriteLotMaterialMap(const IffFile& lot, ResourceType chunkType, const std::string& reverseTag,
                                           const Base::Dictionary<std::uint16_t, std::string>& map) {
    if (map.Count() == 0) return lot;
    struct Group {
        std::string Key;
        std::vector<std::uint16_t> Ids;
    };
    std::vector<Group> grouped;  // GroupBy keeps first-appearance order and the first element's key
    for (const auto& [id, value] : map) {
        if (id < 256) continue;
        const std::string key = Trimmed(value);
        if (key.empty()) continue;
        auto found = std::ranges::find_if(grouped, [&](const Group& g) { return Base::EqualsOrdinalIgnoreCase(g.Key, key); });
        if (found == grouped.end()) {
            grouped.push_back({key, {}});
            found = grouped.end() - 1;
        }
        found->Ids.push_back(id);
    }
    if (grouped.empty()) return lot;
    std::ranges::stable_sort(grouped, [](const Group& a, const Group& b) {
        return *std::ranges::min_element(a.Ids) < *std::ranges::min_element(b.Ids);
    });
    auto writer = PersistWriter::Start(false, 0, reverseTag);
    writer.Int32(static_cast<std::int32_t>(grouped.size()));
    for (auto& group : grouped) {
        std::ranges::sort(group.Ids);
        writer.String(group.Key);
        writer.Int32(static_cast<std::int32_t>(group.Ids.size()));
        for (const std::uint16_t id : group.Ids) {
            writer.Int16(static_cast<std::int16_t>(id));
            writer.Int16(1);
            writer.Int32(0);
        }
    }
    const std::uint16_t chunkId = 1;  // a legacy id 0 chunk is upgraded to the versioned id 1 on write
    return lot.WithAddedOrReplacedChunk(chunkType, chunkId, writer.ToArray(), 0, "");
}

Base::Dictionary<std::uint16_t, std::string> SceneExporter::ReadLotMaterialMap(const IffFile& lot, ResourceType chunkType) {
    Base::Dictionary<std::uint16_t, std::string> result;
    const IffChunk* chunk = lot.Find(chunkType, 1);
    if (chunk == nullptr) chunk = lot.Find(chunkType, 0);
    if (chunk == nullptr) return result;
    try {
        PersistReader reader(lot, *chunk);
        const int fileCount = reader.Int32();
        if (fileCount <= 0 || fileCount > 65536) return result;
        for (int i = 0; i < fileCount && reader.Remaining() > 0; i++) {
            const std::string name = reader.String();
            const int entryCount = reader.Int32();
            if (entryCount < 0 || entryCount > 65536) break;
            for (int j = 0; j < entryCount; j++) {
                std::uint16_t patternId;
                if (chunk->Id == 1) {
                    patternId = static_cast<std::uint16_t>(reader.Int16());
                    (void)reader.Int16();
                    (void)reader.Int32();
                } else {
                    const int b0 = reader.Byte();
                    const int b1 = reader.Byte();
                    patternId = static_cast<std::uint16_t>(b0 | (b1 << 8));
                    (void)reader.Int32();
                }
                if (patternId >= 256 && !Trimmed(name).empty()) result.TryAdd(patternId, name);
            }
        }
    } catch (const ResourceFormatException&) {
    } catch (const Base::EndOfStreamException&) {
    } catch (const Base::InvalidDataException&) {
    }
    return result;
}

std::vector<std::uint8_t> SceneExporter::PackVertices(const std::vector<Vertex>& vertices, float shiftX, float shiftY) {
    std::vector<std::uint8_t> data(vertices.size() * 32);
    const std::span<std::uint8_t> span(data);
    std::size_t offset = 0;
    for (const Vertex& vertex : vertices) {
        Base::BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(offset, 4), std::bit_cast<std::uint32_t>(vertex.X + shiftX));
        Base::BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(offset + 4, 4), std::bit_cast<std::uint32_t>(vertex.Y + shiftY));
        Base::BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(offset + 8, 4), std::bit_cast<std::uint32_t>(vertex.Z));
        Base::BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(offset + 12, 4), std::bit_cast<std::uint32_t>(vertex.U));
        Base::BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(offset + 16, 4), std::bit_cast<std::uint32_t>(vertex.V));
        Base::BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(offset + 20, 4), std::bit_cast<std::uint32_t>(vertex.Nx));
        Base::BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(offset + 24, 4), std::bit_cast<std::uint32_t>(vertex.Ny));
        Base::BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(offset + 28, 4), std::bit_cast<std::uint32_t>(vertex.Nz));
        offset += 32;
    }
    return data;
}

std::shared_ptr<const IffFile> SceneExporter::OpenArtwork(const std::string& path) {
    {
        const std::lock_guard lock(artworkMutex);
        const auto found = artworkFiles.find(path);
        if (found != artworkFiles.end()) return found->second;
    }
    // Art files are mostly sprites, of which a lot draws a few: the chunks are read when asked for.
    auto file = std::make_shared<const IffFile>(IffFile::OpenLazyReadOnly(path));
    const std::lock_guard lock(artworkMutex);
    return artworkFiles.try_emplace(path, std::move(file)).first->second;
}

std::shared_ptr<const IffFile> SceneExporter::TryOpenOptionalArtwork(const std::string& path) {
    {
        const std::lock_guard lock(artworkMutex);
        const auto found = optionalArtworkFiles.find(path);
        if (found != optionalArtworkFiles.end()) return found->second;
    }
    std::shared_ptr<const IffFile> file = Base::FileExists(path) ? OpenArtwork(path) : nullptr;
    const std::lock_guard lock(artworkMutex);
    return optionalArtworkFiles.try_emplace(path, std::move(file)).first->second;
}

const Base::Dictionary<int, DynamicMaterialEntry>& SceneExporter::DynamicFloorEntries(const std::string& gameRoot) {
    {
        const std::lock_guard lock(artworkMutex);
        const auto found = dynamicFloors.find(gameRoot);
        if (found != dynamicFloors.end()) return *found->second;
    }
    auto table = std::make_unique<Base::Dictionary<int, DynamicMaterialEntry>>();
    for (const auto& entry : FloorCatalog::DynamicEntries(gameRoot)) table->Set(entry.PatternId, entry);
    const std::lock_guard lock(artworkMutex);
    return *dynamicFloors.try_emplace(gameRoot, std::move(table)).first->second;
}

const Base::Dictionary<int, DynamicMaterialEntry>& SceneExporter::DynamicWallEntries(const std::string& gameRoot) {
    {
        const std::lock_guard lock(artworkMutex);
        const auto found = dynamicWalls.find(gameRoot);
        if (found != dynamicWalls.end()) return *found->second;
    }
    auto table = std::make_unique<Base::Dictionary<int, DynamicMaterialEntry>>();
    for (const auto& entry : WallpaperCatalog::DynamicEntries(gameRoot)) table->Set(entry.PatternId, entry);
    const std::lock_guard lock(artworkMutex);
    return *dynamicWalls.try_emplace(gameRoot, std::move(table)).first->second;
}

}  // namespace SimsSimulation
