// SceneExporter.cs: PlacementGhost and WallPaintGhost, which cut chosen sprites out of a scene file already
// written and renumber the textures they use.
#include <algorithm>
#include <map>
#include <set>

#include "Base/Exceptions.hpp"
#include "Base/Json.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using Base::Json;

namespace {

float GetSingle(const Json& value) {
    const auto single = value.TrySingle();
    if (!single) throw Base::InvalidOperationException("The requested operation requires an element of type 'Number'.");
    return *single;
}
float GetSingle(const Json& object, const char* name) { return GetSingle(object[name]); }
int GetInt32(const Json& value) {
    const auto number = value.TryInt32();
    if (!number) throw Base::FormatException("The value is not a valid Int32.");
    return *number;
}

struct GhostSource {
    Json Document;
    std::vector<const Json*> Sprites;
};

void AddTexture(const Json& sprite, const char* field, std::set<int>& required) {
    const Json* value = sprite.Find(field);
    if (value != nullptr && value->IsNumber()) required.insert(GetInt32(*value));
}
void AddZoom(const Json& sprite, const char* field, std::set<int>& required) {
    const Json* zoom = sprite.Find(field);
    if (zoom == nullptr || !zoom->IsObject()) return;
    AddTexture(*zoom, "texture", required);
    AddTexture(*zoom, "depthTexture", required);
}
void RemapTexture(Json& sprite, const char* field, const std::map<int, int>& textureMap) {
    const Json* value = sprite.Find(field);
    if (value == nullptr || !value->IsNumber()) return;
    const auto index = value->TryInt32();
    if (!index) return;
    const auto mapped = textureMap.find(*index);
    if (mapped == textureMap.end()) throw Base::KeyNotFoundException("The given key was not present in the dictionary.");
    sprite.Set(field, Json(mapped->second));
}
void RemapZoom(Json& sprite, const char* field, const std::map<int, int>& textureMap) {
    const Json* found = sprite.Find(field);
    if (found == nullptr || !found->IsObject()) return;
    // Set replaces in place, so the zoom object is edited through a copy and written back.
    Json zoom = *found;
    RemapTexture(zoom, "texture", textureMap);
    RemapTexture(zoom, "depthTexture", textureMap);
    sprite.Set(field, std::move(zoom));
}

// The part both ghosts share once the sprites are picked. `wallPaint` adds the lot fields the wall ghost carries.
Json BuildGhost(const Json& source, const std::vector<const Json*>& sourceSprites, const std::optional<std::string>& referenceScenePath,
                bool wallPaint) {
    std::set<int> requiredTextures;
    for (const Json* sprite : sourceSprites) {
        AddTexture(*sprite, "texture", requiredTextures);
        AddTexture(*sprite, "depthTexture", requiredTextures);
        AddZoom(*sprite, "near", requiredTextures);
        AddZoom(*sprite, "far", requiredTextures);
    }
    std::map<int, int> textureMap;
    {
        int index = 0;
        for (const int texture : requiredTextures) textureMap[texture] = index++;
    }
    const auto& sourceTextures = source["textures"].Items();
    Json textures = Json::Array();
    for (const int index : requiredTextures) {
        if (index < 0 || index >= static_cast<int>(sourceTextures.size())) throw Base::IndexOutOfRangeException("Index was outside the bounds of the array.");
        textures.Add(sourceTextures[static_cast<std::size_t>(index)]);
    }
    float minX = GetSingle(*sourceSprites.front(), "x"), minY = GetSingle(*sourceSprites.front(), "y");
    float maxX = GetSingle(*sourceSprites.front(), "x") + GetSingle(*sourceSprites.front(), "width");
    float maxY = GetSingle(*sourceSprites.front(), "y") + GetSingle(*sourceSprites.front(), "height");
    for (const Json* sprite : sourceSprites) {
        minX = std::min(minX, GetSingle(*sprite, "x"));
        minY = std::min(minY, GetSingle(*sprite, "y"));
        maxX = std::max(maxX, GetSingle(*sprite, "x") + GetSingle(*sprite, "width"));
        maxY = std::max(maxY, GetSingle(*sprite, "y") + GetSingle(*sprite, "height"));
    }
    float alignX = 0.f;
    float alignY = 0.f;
    if (referenceScenePath && SimsSimulation::InMemorySessionAssets::FileExists(*referenceScenePath)) {
        const auto bytes = SimsSimulation::InMemorySessionAssets::ReadAllBytes(*referenceScenePath);
        const Json reference = Json::Parse(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
        if (!source["terrainVertices"].Items().empty() && !reference["terrainVertices"].Items().empty()) {
            const Json& currentOrigin = source["terrainVertices"].Items()[0];
            const Json& referenceOrigin = reference["terrainVertices"].Items()[0];
            alignX = GetSingle(referenceOrigin, "x") - GetSingle(currentOrigin, "x");
            alignY = GetSingle(referenceOrigin, "y") - GetSingle(currentOrigin, "y");
        }
    }
    Json sprites = Json::Array();
    for (const Json* sourceSprite : sourceSprites) {
        Json sprite = *sourceSprite;
        RemapTexture(sprite, "texture", textureMap);
        RemapTexture(sprite, "depthTexture", textureMap);
        RemapZoom(sprite, "near", textureMap);
        RemapZoom(sprite, "far", textureMap);
        sprite.Set("x", Json(GetSingle(*sourceSprite, "x") - minX));
        sprite.Set("y", Json(GetSingle(*sourceSprite, "y") - minY));
        sprites.Add(std::move(sprite));
    }
    const auto intOr = [&](const char* name, int fallback) {
        const Json* value = source.Find(name);
        return value != nullptr ? GetInt32(*value) : fallback;
    };
    Json ghostScene = Json::Object({{"schemaVersion", 1}, {"house", 0}, {"width", maxX - minX}, {"height", maxY - minY}});
    if (wallPaint) {
        ghostScene.Set("lotWidth", intOr("lotWidth", SceneExporter::Size));
        ghostScene.Set("lotHeight", intOr("lotHeight", SceneExporter::Size));
        ghostScene.Set("viewLevel", intOr("viewLevel", 1));
        ghostScene.Set("stories", intOr("stories", 2));
    }
    ghostScene.Set("cameraOrientation", intOr("cameraOrientation", 0));
    ghostScene.Set("textures", std::move(textures));
    ghostScene.Set("sprites", std::move(sprites));
    ghostScene.Set("limitations", Json::Array());
    return Json::Object({{"x", minX + alignX}, {"y", minY + alignY}, {"scene", std::move(ghostScene)}});
}

Json LoadScene(const std::string& scenePath) {
    const auto bytes = SimsSimulation::InMemorySessionAssets::ReadAllBytes(scenePath);
    return Json::Parse(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
}

}  // namespace

std::optional<Json> SceneExporter::PlacementGhost(const std::string& scenePath, std::int16_t objectId,
                                                  const std::optional<std::string>& referenceScenePath) {
    return PlacementGhost(scenePath, std::set<std::int16_t>{objectId}, referenceScenePath);
}

std::optional<Json> SceneExporter::PlacementGhost(const std::string& scenePath, const std::set<std::int16_t>& objectIds,
                                                  const std::optional<std::string>& referenceScenePath) {
    const Json source = LoadScene(scenePath);
    std::vector<const Json*> sourceSprites;
    for (const Json& sprite : source["sprites"].Items()) {
        const Json* id = sprite.Find("objectID");
        if (id == nullptr) continue;
        const auto value = id->TryInt32();
        if (!value) throw Base::FormatException("The value is not a valid Int32.");
        if (*value < -32768 || *value > 32767) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
        if (objectIds.contains(static_cast<std::int16_t>(*value))) sourceSprites.push_back(&sprite);
    }
    const auto depthOf = [](const Json* sprite) {
        const Json* depth = sprite->Find("depth");
        return depth != nullptr ? GetSingle(*depth) : 0.f;
    };
    std::ranges::stable_sort(sourceSprites, [&](const Json* a, const Json* b) { return depthOf(a) < depthOf(b); });
    if (sourceSprites.empty()) return std::nullopt;
    return BuildGhost(source, sourceSprites, referenceScenePath, false);
}

std::optional<Json> SceneExporter::WallPaintGhost(const std::string& scenePath, const std::set<std::tuple<int, int, int, int>>& changedWalls,
                                                  const std::optional<std::string>& referenceScenePath) {
    if (changedWalls.empty()) return std::nullopt;
    const Json source = LoadScene(scenePath);
    std::vector<const Json*> sourceSprites;
    for (const Json& sprite : source["sprites"].Items()) {
        const Json* wall = sprite.Find("wall");
        if (wall == nullptr || !wall->IsObject()) continue;
        const std::tuple<int, int, int, int> key{GetInt32((*wall)["x"]), GetInt32((*wall)["y"]), GetInt32((*wall)["level"]),
                                                 GetInt32((*wall)["direction"])};
        if (changedWalls.contains(key)) sourceSprites.push_back(&sprite);
    }
    if (sourceSprites.empty()) return std::nullopt;
    return BuildGhost(source, sourceSprites, referenceScenePath, true);
}

}  // namespace SimsSimulation
