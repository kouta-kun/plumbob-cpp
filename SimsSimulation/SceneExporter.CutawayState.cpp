// SceneExporter.CutawayAndAnimation.cs: the state the animation passes keep, its equality helpers, and the
// scene records Build produces.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "Base/Path.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/LotCamera.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using Base::Json;
using namespace SimsEngine;

namespace {

template <typename T>
Json ListJson(const std::vector<T>& items) {
    auto array = Json::Array();
    for (const auto& item : items) array.Add(item.ToJson());
    return array;
}
template <typename T>
Json NumbersJson(const std::vector<T>& items) {
    auto array = Json::Array();
    for (const auto& item : items) array.Add(Json(item));
    return array;
}
template <typename T>
Json OptionalRecord(const std::optional<T>& value) {
    return value ? value->ToJson() : Json();
}
template <typename T>
Json OptionalList(const std::optional<std::vector<T>>& value) {
    return value ? ListJson(*value) : Json();
}
template <typename T>
Json OptionalNumbers(const std::optional<std::vector<T>>& value) {
    return value ? NumbersJson(*value) : Json();
}
Json OptionalInt(const std::optional<int>& value) { return value ? Json(*value) : Json(); }
Json OptionalFloat(const std::optional<float>& value) { return value ? Json(*value) : Json(); }

// float.Equals: equal values, or both NaN.
bool FloatEquals(float a, float b) { return a == b || (std::isnan(a) && std::isnan(b)); }

}  // namespace

Json SceneExporter::CutawaySceneDelta::ToJson() const {
    return Json::Object({{"baseRevision", static_cast<long long>(BaseRevision)},
                         {"textureStart", TextureStart},
                         {"staticStart", StaticStart},
                         {"removeCount", RemoveCount},
                         {"textures", ListJson(Textures)},
                         {"sprites", ListJson(Sprites)}});
}

Json SceneExporter::ExportedLotScene::ToJson() const {
    Json scenery;
    if (Scenery) {
        scenery = Json::Array();
        for (const auto& group : *Scenery) scenery.Add(ListJson(group));
    }
    Json strings = Json::Array();
    for (const auto& text : Limitations) strings.Add(Json(text));
    Json missing = Json::Array();
    for (const auto& text : MissingResources) missing.Add(Json(text));
    Json roofStories;
    if (RoofStories) roofStories = Json::RawString(Base::ToBase64(*RoofStories));
    return Json::Object({{"house", static_cast<int>(House)},
                         {"width", Width},
                         {"height", Height},
                         {"lotSize", LotSize},
                         {"floorDiagonals", NumbersJson(FloorDiagonals)},
                         {"terrainHeights", NumbersJson(TerrainHeights)},
                         {"cameraOrientation", CameraOrientation},
                         {"originX", OriginX},
                         {"originY", OriginY},
                         {"wallMode", WallMode},
                         {"roofsVisible", RoofsVisible},
                         {"viewLevel", ViewLevel},
                         {"stories", Stories},
                         {"lighting", Lighting ? SceneLighting::ToJson(*Lighting) : Json()},
                         {"textures", ListJson(Textures)},
                         {"sprites", ListJson(Sprites)},
                         {"soundSources", ListJson(SoundSources)},
                         {"terrain", ListJson(Terrain)},
                         {"placementLift", PlacementLift},
                         {"meshes", ListJson(Meshes)},
                         {"censorRects", ListJson(CensorRects)},
                         {"limitations", std::move(strings)},
                         {"missingResources", std::move(missing)},
                         {"overheadMap", OptionalRecord(OverheadMap)},
                         {"overheadFeedback", OptionalList(OverheadFeedback)},
                         {"skillMeters", OptionalList(SkillMeters)},
                         {"voxelMap", OptionalRecord(VoxelMap)},
                         {"scenery", std::move(scenery)},
                         {"nonInteractiveObjectIds", OptionalNumbers(NonInteractiveObjectIds)},
                         {"sceneryTypes", OptionalList(SceneryTypes)},
                         {"lotThumbnail", LotThumbnail},
                         {"thumbnailFootprintMinX", OptionalFloat(ThumbnailFootprintMinX)},
                         {"thumbnailFootprintMaxX", OptionalFloat(ThumbnailFootprintMaxX)},
                         {"thumbnailFootprintMaxY", OptionalFloat(ThumbnailFootprintMaxY)},
                         {"roofStories", std::move(roofStories)},
                         {"overhangLift", OptionalNumbers(OverhangLift)},
                         {"floorRooms", OptionalNumbers(FloorRooms)},
                         {"floorLifts", OptionalNumbers(FloorLifts)},
                         {"delta", OptionalRecord(Delta)}});
}

Json SceneExporter::DirectAnimationMesh::ToJson() const {
    return Json::Object({{"texture", Texture},
                         {"objectID", ObjectID},
                         {"depth", Depth},
                         {"level", Level},
                         {"room", OptionalInt(Room)},
                         {"floorShadow", OptionalRecord(FloorShadow)},
                         {"floorShadowNear", OptionalRecord(FloorShadowNear)},
                         {"floorShadowFar", OptionalRecord(FloorShadowFar)},
                         {"vertices", ListJson(Vertices)},
                         {"shiftX", ShiftX},
                         {"shiftY", ShiftY},
                         {"tint", OptionalNumbers(Tint)},
                         {"indicator", Indicator ? Json(*Indicator) : Json()}});
}

Json SceneExporter::DirectAnimationFrame::ToJson() const {
    return Json::Object({{"baseRevision", static_cast<long long>(BaseRevision)},
                         {"sequence", static_cast<long long>(Sequence)},
                         {"updates", static_cast<long long>(Updates)},
                         {"textureStart", TextureStart},
                         {"lighting", Lighting ? SceneLighting::ToJson(*Lighting) : Json()},
                         {"textures", ListJson(Textures)},
                         {"sprites", ListJson(Sprites)},
                         {"meshes", ListJson(Meshes)},
                         {"censorRects", ListJson(CensorRects)},
                         {"overheadFeedback", OptionalList(OverheadFeedback)},
                         {"skillMeters", OptionalList(SkillMeters)},
                         {"voxelMap", OptionalRecord(VoxelMap)},
                         {"voxelMapUpdated", VoxelMapUpdated},
                         {"nonInteractiveObjectIds", OptionalNumbers(NonInteractiveObjectIds)}});
}

void SceneExporter::VertexArena::BeginFrame() {
    if (cursor_ < buffers_.size()) buffers_.erase(buffers_.begin() + static_cast<std::ptrdiff_t>(cursor_), buffers_.end());
    cursor_ = 0;
}

std::shared_ptr<std::vector<SceneExporter::Vertex>> SceneExporter::VertexArena::Rent(std::size_t length) {
    if (length == 0) return std::make_shared<std::vector<Vertex>>();
    for (std::size_t i = cursor_; i < buffers_.size(); i++) {
        if (buffers_[i]->size() != length) continue;
        std::swap(buffers_[cursor_], buffers_[i]);
        return buffers_[cursor_++];
    }
    auto created = std::make_shared<std::vector<Vertex>>(length);
    buffers_.insert(buffers_.begin() + static_cast<std::ptrdiff_t>(cursor_++), created);
    return created;
}

bool operator==(const SceneExporter::ObjectSpriteCacheKey& a, const SceneExporter::ObjectSpriteCacheKey& b) {
    return a.Guid == b.Guid && FloatEquals(a.OriginX, b.OriginX) && FloatEquals(a.OriginY, b.OriginY) &&
           FloatEquals(a.OriginZ, b.OriginZ) && a.Level == b.Level && a.Direction == b.Direction && a.Graphic == b.Graphic &&
           a.Contained == b.Contained && a.ShadowHidden == b.ShadowHidden && a.Lit == b.Lit && a.SubtileRoom == b.SubtileRoom &&
           a.RoomLightByte == b.RoomLightByte && a.CameraOrientation == b.CameraOrientation &&
           a.SpriteVariant == b.SpriteVariant && a.DynamicShadow == b.DynamicShadow;
}

const SimsEngine::World::LotFoundation* SceneExporter::Kept::StoryFoundation(int level) const {
    if (Simulation::LotGeometry::IsBasement(level)) return nullptr;
    return level >= 2 ? UpperFoundation.get() : Foundation.get();
}

bool SceneExporter::DynamicFlagsSequenceEqual(const std::optional<std::vector<std::int16_t>>& left,
                                              const std::optional<std::vector<std::int16_t>>& right) {
    const bool leftEmpty = !left || left->empty();
    const bool rightEmpty = !right || right->empty();
    if (leftEmpty && rightEmpty) return true;
    if (leftEmpty || rightEmpty) return false;
    return *left == *right;
}

bool SceneExporter::VoxelStampsStructureEqual(const std::optional<std::vector<VoxelStamp>>& left,
                                              const std::vector<VoxelStamp>& right) {
    const std::size_t leftLen = left ? left->size() : 0;
    if (leftLen != right.size()) return false;
    for (std::size_t i = 0; i < leftLen; i++) {
        const VoxelStamp& a = (*left)[i];
        const VoxelStamp& b = right[i];
        if (a.File != b.File || a.Definition != b.Definition || a.Direction != b.Direction || a.OriginX != b.OriginX ||
            a.OriginY != b.OriginY || a.OriginZ != b.OriginZ || a.Level != b.Level || a.IsFoliage != b.IsFoliage)
            return false;
    }
    return true;
}

bool SceneExporter::VoxelStampsEqual(const std::optional<std::vector<VoxelStamp>>& left, const std::vector<VoxelStamp>& right) {
    if (!left || left->size() != right.size()) return false;
    for (std::size_t i = 0; i < left->size(); i++) {
        const VoxelStamp& a = (*left)[i];
        const VoxelStamp& b = right[i];
        if (a.File != b.File || a.GroupId != b.GroupId || a.Definition != b.Definition || a.Direction != b.Direction ||
            a.OriginX != b.OriginX || a.OriginY != b.OriginY || a.OriginZ != b.OriginZ || a.Level != b.Level ||
            a.GroundAoScale != b.GroundAoScale || a.IsFoliage != b.IsFoliage ||
            !DynamicFlagsSequenceEqual(a.DynamicSpriteFlags, b.DynamicSpriteFlags))
            return false;
    }
    return true;
}

bool SceneExporter::CutawayRoomsSequenceEqual(const std::vector<std::uint16_t>& left, const std::vector<std::uint16_t>* right) {
    const std::size_t rightCount = right ? right->size() : 0;
    if (left.size() != rightCount) return false;
    for (std::size_t i = 0; i < left.size(); i++)
        if (left[i] != (*right)[i]) return false;
    return true;
}

std::uint64_t SceneExporter::MixLightingTerm(std::uint64_t value) {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

SceneExporter::LightingStampResult SceneExporter::LightingStamp(Simulation::SimulationWorld& world) {
    std::uint64_t xorValue = 0;
    std::uint64_t sum = 0;
    for (const auto& [key, value] : world.PersonRoomMotiveEntries) {
        const std::uint64_t term = MixLightingTerm(
            (static_cast<std::uint64_t>(key) << 48) ^ (static_cast<std::uint64_t>(value.IsOutside ? 1 : 0) << 40) ^
            (static_cast<std::uint64_t>(value.LightsEnabledFlag73) << 41) ^ (static_cast<std::uint64_t>(value.LightOverrideFlag75) << 42) ^
            (static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(value.LightLevel6c)) << 8) ^
            (static_cast<std::uint64_t>(static_cast<std::uint16_t>(value.LightingObjectCount140)) << 24) ^
            static_cast<std::uint16_t>(value.PersonObjectCount142));
        xorValue ^= term;
        sum += term;
    }
    int mapRooms = 0;
    for (const auto& [level, map] : world.LotRoomMaps) {
        (void)level;
        mapRooms += static_cast<int>(map->RoomIds.size());
    }
    return {xorValue, sum, static_cast<int>(world.PersonRoomMotiveEntries.Count()), mapRooms,
            world.Clock.Hour * 60 + world.Clock.Minute, world.Clock.TimeOfDay()};
}

bool SceneExporter::IsPersonHiddenBehindClosedRoof(Simulation::SimulationWorld& world, Simulation::XPerson& person) {
    const int tx = person.Position.X >> 4;
    const int ty = person.Position.Y >> 4;
    std::shared_ptr<World::RoomMap> pRooms;
    if (!world.LotRoomMaps.TryGetValue(person.Position.Height, pRooms)) return false;
    if (tx < 0 || ty < 0 || tx >= pRooms->Width || ty >= pRooms->Height) return false;
    const std::uint16_t room = pRooms->RoomAt(tx, ty);
    return room != World::RoomMap::NoRoom && !pRooms->IsOutside(room);
}

bool SceneExporter::CutawayMaskMatches(Simulation::SimulationWorld& world, AnimationState& state, std::int64_t revision, int viewLevel,
                                       const std::string& wallMode, int cameraOrientation, std::optional<std::pair<int, int>> cutawayTile,
                                       const std::vector<std::uint16_t>* cutawayRooms, std::optional<std::pair<int, int>> cutawaySim,
                                       int cutawayZoom, bool raiseHoveredWalls) {
    if (state.Revision != revision || !state.KeptState || static_cast<int>(state.KeptState->Heights.size()) < Size * Size) return false;
    Kept& kept = *state.KeptState;
    if (kept.ViewLevel != viewLevel || kept.WallMode != wallMode || kept.CameraOrientation != cameraOrientation) return false;
    if (kept.CutawayTile == cutawayTile && kept.CutawaySim == cutawaySim && kept.CutawayZoom == cutawayZoom &&
        kept.CutawayRaiseHoveredWalls == raiseHoveredWalls && CutawayRoomsSequenceEqual(kept.CutawayRooms, cutawayRooms))
        return true;

    const int lotSize = world.Globals.size() > 23 && world.Globals[23] > 0 && world.Globals[23] <= Size ? world.Globals[23] : Size;
    std::shared_ptr<World::RoomMap> rooms;
    world.LotRoomMaps.TryGetValue(viewLevel, rooms);
    const LotCamera camera(cameraOrientation, lotSize, lotSize);
    const std::optional<SceneExporter::Mask> nextMask = ComputeCutawayMask(
        rooms.get(), camera, lotSize, wallMode, cutawayTile, cutawayRooms, cutawaySim, cutawayZoom, kept.Heights, kept.BaseHeight,
        raiseHoveredWalls, kept.ViewLevelWalls ? &*kept.ViewLevelWalls : nullptr, kept.Foundation.get());
    // ReferenceEquals(nextMask, kept.CutawayMask) is only true when both are null.
    const bool matches = (!nextMask && !kept.CutawayMask) ||
                         (nextMask && kept.CutawayMask &&
                          (*nextMask == *kept.CutawayMask ||
                           CutawayChangesIgnoreWallsAndPortals(world, viewLevel, lotSize, *kept.CutawayMask, *nextMask, kept)));
    if (matches) {
        kept.CutawayMask = nextMask;
        kept.CutawayTile = cutawayTile;
        kept.CutawaySim = cutawaySim;
        kept.CutawayZoom = cutawayZoom;
        kept.CutawayRaiseHoveredWalls = raiseHoveredWalls;
        kept.CutawayRooms = cutawayRooms == nullptr ? std::vector<std::uint16_t>{} : *cutawayRooms;
    }
    return matches;
}

bool SceneExporter::CutawayChangesIgnoreWallsAndPortals(Simulation::SimulationWorld& world, int viewLevel, int lotSize,
                                                        const SceneExporter::Mask& previousMask, const SceneExporter::Mask& nextMask,
                                                        const Kept& kept) {
    if (previousMask.size() != nextMask.size()) return false;
    const auto inLot = [&](int v) { return static_cast<unsigned>(v) < static_cast<unsigned>(lotSize); };

    const auto PairCutaway = [&](const SceneExporter::Mask& mask, int x1, int y1, int x2, int y2) {
        return inLot(x1) && inLot(y1) && inLot(x2) && inLot(y2) && mask[static_cast<std::size_t>(y1 * lotSize + x1)] &&
               mask[static_cast<std::size_t>(y2 * lotSize + x2)];
    };

    const auto IsObjectLoweredForMask = [&](const SceneExporter::Mask& mask, int tileX, int tileY, std::uint16_t flags1,
                                            std::uint16_t flags2, int wallPlacement, int direction, bool unresetPortalFallback) {
        if (!inLot(tileX) || !inLot(tileY)) return false;
        const bool hideForCutaway = (flags1 & 0x400) != 0 || (unresetPortalFallback && (flags2 & 0xc000) != 0);
        if (!hideForCutaway) return false;
        if (!mask[static_cast<std::size_t>(tileY * lotSize + tileX)]) return false;
        const int maskedPlacement = wallPlacement & 5;
        if (maskedPlacement != 1 && maskedPlacement != 4) return true;
        const int dir = (direction & 7) >> 1;
        const int side = (dir + (maskedPlacement == 1 ? 0 : 2)) & 3;
        int nx, ny;
        switch (side) {
            case 0: nx = tileX; ny = tileY - 1; break;
            case 1: nx = tileX + 1; ny = tileY; break;
            case 2: nx = tileX; ny = tileY + 1; break;
            default: nx = tileX - 1; ny = tileY; break;
        }
        return PairCutaway(mask, tileX, tileY, nx, ny);
    };

    if (kept.CutawayWallPairs && kept.CutawayDiagonalTiles) {
        for (const auto& [x1, y1, x2, y2] : *kept.CutawayWallPairs)
            if (PairCutaway(previousMask, x1, y1, x2, y2) != PairCutaway(nextMask, x1, y1, x2, y2)) return false;

        for (const auto& [x, y] : *kept.CutawayDiagonalTiles) {
            if (inLot(x) && inLot(y) &&
                previousMask[static_cast<std::size_t>(y * lotSize + x)] != nextMask[static_cast<std::size_t>(y * lotSize + x)])
                return false;
        }

        for (Simulation::XObject* obj : world.WalkOrder) {
            if (dynamic_cast<Simulation::XPerson*>(obj) != nullptr || obj->Position.Height != viewLevel) continue;
            const auto guid = static_cast<std::uint32_t>(obj->TypeRecord ? obj->TypeRecord->Key : 0);
            const bool unresetPortalFallback = world.ChangedCodeTypeGuids.Contains(guid);
            const auto flags1 = static_cast<std::uint16_t>((*obj)[Simulation::ObjectData::Flags]);
            const auto flags2 = static_cast<std::uint16_t>((*obj)[Simulation::ObjectData::FlagField2]);
            const int wallPlacement = (*obj)[Simulation::ObjectData::WallPlacementFlags];
            const int direction = (*obj)[Simulation::ObjectData::Direction];
            const int tileX = obj->Position.X >> 4;
            const int tileY = obj->Position.Y >> 4;
            if (IsObjectLoweredForMask(previousMask, tileX, tileY, flags1, flags2, wallPlacement, direction, unresetPortalFallback) !=
                IsObjectLoweredForMask(nextMask, tileX, tileY, flags1, flags2, wallPlacement, direction, unresetPortalFallback))
                return false;
        }

        if (!kept.HasLiveObjects) {
            for (const SavedDoor& door : kept.SavedDoors) {
                if (door.Level != viewLevel) continue;
                const bool unresetPortalFallback = world.ChangedCodeTypeGuids.Contains(door.Guid);
                if (IsObjectLoweredForMask(previousMask, door.TileX, door.TileY, door.Flags1, door.Flags2, door.WallPlacement,
                                           door.Direction, unresetPortalFallback) !=
                    IsObjectLoweredForMask(nextMask, door.TileX, door.TileY, door.Flags1, door.Flags2, door.WallPlacement,
                                           door.Direction, unresetPortalFallback))
                    return false;
            }
        }
        return true;
    }

    const auto& wallAdjacentTiles = kept.WallAdjacentTiles;
    if (!wallAdjacentTiles || wallAdjacentTiles->size() != nextMask.size()) return false;

    for (std::size_t i = 0; i < nextMask.size(); i++) {
        if (previousMask[i] == nextMask[i]) continue;
        if ((*wallAdjacentTiles)[i]) return false;
    }

    for (Simulation::XObject* obj : world.WalkOrder) {
        if (obj->Position.Height != viewLevel || ((*obj)[Simulation::ObjectData::Flags] & 0x400) == 0) continue;
        const int tx = obj->Position.X >> 4;
        const int ty = obj->Position.Y >> 4;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                const int nx = tx + dx;
                const int ny = ty + dy;
                if (!inLot(nx) || !inLot(ny)) continue;
                const auto idx = static_cast<std::size_t>(ny * lotSize + nx);
                if (previousMask[idx] != nextMask[idx]) return false;
            }
    }
    return true;
}

std::optional<std::string> SceneExporter::CommitCutawayDelta(
    Kept& kept, AnimationState& retain, std::int64_t revision, const std::string& directory, const std::vector<SceneSprite>& sprites,
    int wallSpriteStart, int wallSpriteEnd, const std::vector<Texture>& textures, const FileMap& files,
    const std::optional<SceneExporter::Mask>& cutawayMask, const std::optional<SceneExporter::Mask>& wallAdjacentTiles,
    const std::optional<Formats::LotArray>& viewLevelWalls, const std::optional<std::vector<std::tuple<int, int, int, int>>>& cutawayWallPairs,
    const std::optional<std::vector<std::pair<int, int>>>& cutawayDiagonalTiles,
    const Base::Dictionary<std::tuple<int, int, int, int>, WallStyleArt, TupleHash>& objectStyles,
    const Base::Dictionary<std::tuple<int, int, int, int>, int, TupleHash>& wallObjectKinds,
    const Base::HashSet<std::int16_t>& wallObjectIds, const std::vector<SavedDoor>& savedDoors,
    std::optional<std::pair<int, int>> cutawayTile, const std::vector<std::uint16_t>* cutawayRooms,
    std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom, bool raiseHoveredWalls, const WallTextures& wallTextures,
    const Base::Dictionary<std::tuple<int, int, bool>, int, TupleHash>& wallJunctionTextures,
    const Base::Dictionary<std::tuple<int, int, bool>, int, TupleHash>& wallJunctionDepthTextures,
    const Base::Dictionary<std::tuple<int, int, int>, int, TupleHash>& wallDepthTextures,
    const Base::Dictionary<std::tuple<int, int, bool>, int, TupleHash>& wallStripTextures,
    const Base::Dictionary<std::tuple<int, int>, int, TupleHash>& wallSplitTextures,
    const std::function<Base::Json(const ExportedLotScene&)>& jsonScene) {
    const std::shared_ptr<const ExportedLotScene> previous = kept.Exported;
    if (wallSpriteStart != kept.WallSpriteStart ||
        kept.WallSpriteStart + kept.WallSpriteCount > static_cast<int>(previous->Sprites.size()))
        return std::nullopt;
    auto [minX, minY, maxX, maxY] = kept.NonWallBounds;
    if (kept.WallsBound) {
        for (int i = wallSpriteStart; i < wallSpriteEnd; i++) {
            const SceneSprite& s = sprites[static_cast<std::size_t>(i)];
            if (s.X < minX) minX = s.X;
            if (s.X + static_cast<float>(s.Width) > maxX) maxX = s.X + static_cast<float>(s.Width);
            if (s.Y < minY) minY = s.Y;
            if (s.Y + static_cast<float>(s.Height) > maxY) maxY = s.Y + static_cast<float>(s.Height);
        }
    }
    if (2 - minX != kept.ShiftX || 2 - minY != kept.ShiftY || maxX - minX + 4 != previous->Width || maxY - minY + 4 != previous->Height)
        return std::nullopt;

    std::vector<SceneSprite> wallSprites(static_cast<std::size_t>(wallSpriteEnd - wallSpriteStart));
    for (std::size_t i = 0; i < wallSprites.size(); i++) {
        wallSprites[i] = sprites[static_cast<std::size_t>(wallSpriteStart) + i];
        wallSprites[i].X = wallSprites[i].X + kept.ShiftX;
        wallSprites[i].Y = wallSprites[i].Y + kept.ShiftY;
    }
    const auto& previousSprites = previous->Sprites;
    const std::size_t tailStart = static_cast<std::size_t>(wallSpriteStart + kept.WallSpriteCount);
    std::vector<SceneSprite> merged;
    merged.reserve(previousSprites.size() - static_cast<std::size_t>(kept.WallSpriteCount) + wallSprites.size());
    merged.insert(merged.end(), previousSprites.begin(), previousSprites.begin() + wallSpriteStart);
    merged.insert(merged.end(), wallSprites.begin(), wallSprites.end());
    merged.insert(merged.end(), previousSprites.begin() + static_cast<std::ptrdiff_t>(tailStart), previousSprites.end());
    int staticStart = 0;
    for (int i = 0; i < wallSpriteStart; i++)
        if (previousSprites[static_cast<std::size_t>(i)].ObjectID == 0) staticStart++;

    const int textureStart = kept.BaseTextureCount;
    CutawaySceneDelta delta;
    delta.BaseRevision = retain.Revision;
    delta.TextureStart = textureStart;
    delta.StaticStart = staticStart;
    delta.RemoveCount = kept.WallSpriteCount;
    delta.Textures.assign(textures.begin() + textureStart, textures.end());
    delta.Sprites = wallSprites;
    for (const auto& [name, bytes] : files) {
        const std::string target = Base::Path::Combine(directory, name);
        if (kept.Written.Add(name) || !InMemorySessionAssets::ContainsFile(target)) InMemorySessionAssets::StoreFile(target, *bytes);
    }
    auto payload = std::make_shared<ExportedLotScene>(*previous);
    payload->Textures = textures;
    payload->Sprites = std::move(merged);
    payload->Delta = std::move(delta);
    const std::string path = Base::Path::Combine(directory, "scene-" + std::to_string(revision) + ".json");
    const std::shared_ptr<const ExportedLotScene> stored = payload;
    InMemorySessionAssets::StoreScene<ExportedLotScene>(path, stored, [stored, jsonScene] {
        const std::string text = jsonScene(*stored).ToString();
        return std::vector<std::uint8_t>(text.begin(), text.end());
    });
    InMemorySessionAssets::PruneOldScenes(directory, revision - 3);

    kept.Textures = textures;
    kept.BaseTextureCount = static_cast<int>(textures.size());
    kept.WallTextureIds = wallTextures;
    kept.WallJunctionTextures = wallJunctionTextures;
    kept.WallJunctionDepthTextures = wallJunctionDepthTextures;
    kept.WallDepthTextureIds = wallDepthTextures;
    kept.WallStripTextures = wallStripTextures;
    kept.WallSplitTextureIds = wallSplitTextures;
    kept.CutawayMask = cutawayMask;
    kept.WallAdjacentTiles = wallAdjacentTiles;
    kept.CutawayTile = cutawayTile;
    kept.CutawayRooms = cutawayRooms == nullptr ? std::vector<std::uint16_t>{} : *cutawayRooms;
    kept.CutawaySim = cutawaySim;
    kept.CutawayZoom = cutawayZoom;
    kept.CutawayRaiseHoveredWalls = raiseHoveredWalls;
    kept.ViewLevelWalls = viewLevelWalls;
    kept.CutawayWallPairs = cutawayWallPairs;
    kept.CutawayDiagonalTiles = cutawayDiagonalTiles;
    kept.ObjectStyles = objectStyles;
    kept.WallObjectKinds = wallObjectKinds;
    kept.WallObjectIds = wallObjectIds;
    kept.SavedDoors = savedDoors;
    kept.WallSpriteCount = static_cast<int>(wallSprites.size());
    kept.Exported = stored;
    kept.CachedNonCarriedObjectSprites.reset();
    kept.LastAnimatedUpdates = -1;
    retain.Revision = revision;
    return path;
}

}  // namespace SimsSimulation
