// SceneExporter.WallsAndGhosts.cs / SceneExporter.LotBuilder.cs: the wire payloads (FullJsonPayload, AnimatedJsonPayload)
// the exporter writes for the client, with the System.Text.Json rules the C# attributes ask for.
#include "Base/Base64.hpp"
#include "Base/Json.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using Base::Json;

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

}  // namespace

// BuildJsonScene: ExportedLotScene -> FullJsonPayload.
Json SceneExporter::BuildJsonScene(const ExportedLotScene& payload) {
    auto json = Json::Object({{"schemaVersion", 1},
                              {"house", static_cast<int>(payload.House)},
                              {"width", payload.Width},
                              {"height", payload.Height},
                              {"lotWidth", payload.LotSize},
                              {"lotHeight", payload.LotSize},
                              {"floorDiagonals", NumbersJson(payload.FloorDiagonals)},
                              {"terrainHeights", NumbersJson(payload.TerrainHeights)},
                              {"cameraOrientation", payload.CameraOrientation},
                              {"originX", payload.OriginX},
                              {"originY", payload.OriginY},
                              {"wallMode", payload.WallMode},
                              {"wallsUp", payload.WallMode == "up"},
                              {"roofsVisible", payload.RoofsVisible},
                              {"viewLevel", payload.ViewLevel},
                              {"stories", payload.Stories},
                              {"lighting", payload.Lighting ? SceneLighting::ToJson(*payload.Lighting) : Json()},
                              {"textures", ListJson(payload.Textures)},
                              {"sprites", ListJson(payload.Sprites)},
                              {"soundSources", ListJson(payload.SoundSources)}});
    if (!payload.LotThumbnail) {
        auto placement = Json::Array();
        for (std::size_t index = 0; index < payload.Terrain.size(); index++) {
            const auto& vertex = payload.Terrain[index];
            const float overhang = payload.OverhangLift && index / 6 < payload.OverhangLift->size() ? (*payload.OverhangLift)[index / 6] : 0.f;
            TerrainVertex adjusted = vertex;
            adjusted.Y = vertex.Y - payload.PlacementLift - overhang;
            placement.Add(adjusted.ToJson());
        }
        json.Set("placementVertices", std::move(placement));
    }
    const auto lotSize = static_cast<std::size_t>(payload.LotSize);
    if (!payload.LotThumbnail && payload.Terrain.size() == lotSize * lotSize * 6) {
        auto terrain = Json::Array();
        for (std::size_t index = 0; index < payload.Terrain.size(); index++) {
            const std::size_t tileIndex = index / 6;
            const std::size_t tx = tileIndex % lotSize;
            const std::size_t ty = tileIndex / lotSize;
            const bool edge = tx == 0 || tx == lotSize - 1 || ty == 0 || ty == lotSize - 1;
            terrain.Add((edge ? payload.Terrain[tileIndex * 6] : payload.Terrain[index]).ToJson());
        }
        json.Set("terrainVertices", std::move(terrain));
    } else {
        json.Set("terrainVertices", ListJson(payload.Terrain));
    }
    json.Set("meshes", ListJson(payload.Meshes));
    json.Set("censorRects", ListJson(payload.CensorRects));
    auto limitations = Json::Array();
    for (const auto& text : payload.Limitations) limitations.Add(Json(text));
    json.Set("limitations", std::move(limitations));
    auto missing = Json::Array();
    for (const auto& text : payload.MissingResources) missing.Add(Json(text));
    json.Set("missingResources", std::move(missing));
    json.Set("overheadMap", payload.OverheadMap ? payload.OverheadMap->ToJson() : Json());
    if (payload.OverheadFeedback) json.Set("overheadFeedback", ListJson(*payload.OverheadFeedback));
    if (payload.SkillMeters) json.Set("skillMeters", ListJson(*payload.SkillMeters));
    if (payload.VoxelMap) json.Set("voxelMap", payload.VoxelMap->ToJson());
    if (payload.Scenery) {
        auto scenery = Json::Array();
        for (const auto& group : *payload.Scenery) scenery.Add(ListJson(group));
        json.Set("scenery", std::move(scenery));
    }
    if (payload.NonInteractiveObjectIds) json.Set("nonInteractiveObjectIds", NumbersJson(*payload.NonInteractiveObjectIds));
    if (payload.SceneryTypes) json.Set("sceneryTypes", ListJson(*payload.SceneryTypes));
    if (payload.LotThumbnail) json.Set("lotThumbnail", true);
    if (payload.ThumbnailFootprintMinX) json.Set("thumbnailFootprintMinX", *payload.ThumbnailFootprintMinX);
    if (payload.ThumbnailFootprintMaxX) json.Set("thumbnailFootprintMaxX", *payload.ThumbnailFootprintMaxX);
    if (payload.ThumbnailFootprintMaxY) json.Set("thumbnailFootprintMaxY", *payload.ThumbnailFootprintMaxY);
    if (payload.RoofStories) {
        auto stories = Json::Array();
        for (const std::uint8_t story : *payload.RoofStories) stories.Add(Json(static_cast<int>(story)));
        json.Set("roofStories", std::move(stories));
    }
    if (payload.FloorRooms) json.Set("floorRooms", NumbersJson(*payload.FloorRooms));
    if (payload.FloorLifts) json.Set("floorLifts", NumbersJson(*payload.FloorLifts));
    return json;
}

Json SceneExporter::AnimatedMeshJson(const Mesh& mesh, float shiftX, float shiftY) {
    const auto Shadow = [](const std::optional<ZoomImage>& zoom) { return zoom ? zoom->ToJson() : Json(); };
    return Json::Object({{"texture", mesh.Texture},
                         {"objectID", mesh.ObjectID},
                         {"depth", mesh.Depth},
                         {"level", mesh.Level},
                         {"room", mesh.Room ? Json(*mesh.Room) : Json()},
                         {"floorShadow", Shadow(mesh.FloorShadow)},
                         {"floorShadowNear", Shadow(mesh.FloorShadowNear)},
                         {"floorShadowFar", Shadow(mesh.FloorShadowFar)},
                         {"tint", mesh.Tint ? NumbersJson(*mesh.Tint) : Json()},
                         {"indicator", mesh.Indicator ? Json(*mesh.Indicator) : Json()},
                         {"vertices", Json::RawString(Base::ToBase64(PackVertices(mesh.Vertices, shiftX, shiftY)))}});
}

// AnimatedJsonPayload: the properties in declaration order; the JsonIgnore(WhenWritingNull/Default) members are left out.
Json SceneExporter::AnimatedJsonPayload::ToJson() const {
    auto missing = Json::Array();
    for (const auto& text : MissingResources) missing.Add(Json(text));
    auto meshes = Json::Array();
    for (const auto& mesh : Meshes) meshes.Add(mesh);
    auto json = Json::Object({{"schemaVersion", 1},
                              {"baseRevision", static_cast<long long>(BaseRevision)},
                              {"sequence", static_cast<long long>(Sequence)},
                              {"updates", static_cast<long long>(Updates)},
                              {"textureStart", TextureStart},
                              {"lighting", Lighting ? SceneLighting::ToJson(*Lighting) : Json()},
                              {"missingResources", std::move(missing)},
                              {"textures", ListJson(Textures)},
                              {"sprites", ListJson(Sprites)},
                              {"meshes", std::move(meshes)},
                              {"censorRects", ListJson(CensorRects)}});
    if (OverheadFeedback) json.Set("overheadFeedback", ListJson(*OverheadFeedback));
    if (SkillMeters) json.Set("skillMeters", ListJson(*SkillMeters));
    if (VoxelMap) json.Set("voxelMap", VoxelMap->ToJson());
    if (VoxelMapCleared) json.Set("voxelMapCleared", true);
    if (NonInteractiveObjectIds) json.Set("nonInteractiveObjectIds", NumbersJson(*NonInteractiveObjectIds));
    return json;
}

}  // namespace SimsSimulation
