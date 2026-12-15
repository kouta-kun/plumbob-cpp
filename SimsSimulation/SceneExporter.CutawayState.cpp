// SceneExporter.CutawayAndAnimation.cs: the state the animation passes keep, its equality helpers, and the
// scene records Build produces.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "SimsEngine/Simulation/LotGeometry.hpp"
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

}  // namespace SimsSimulation
