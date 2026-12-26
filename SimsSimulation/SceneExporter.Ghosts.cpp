// SceneExporter.WallsAndGhosts.cs: the translucent previews drawn while placing objects, dragging the cursor
// object and painting walls.
#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsSimulation/EntityTransform.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/LotCamera.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using Base::Json;
using namespace SimsEngine;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using namespace SimsEngine::World;

void SceneExporter::WriteGhostAssetFiles(const std::string& directory, Kept& kept, const FileMap& files) {
    if (files.Count() == 0) return;
    const bool inMemory = InMemorySessionAssets::IsInMemoryPath(directory);
    if (!inMemory) Base::CreateDirectory(directory);
    for (const auto& [name, bytes] : files) {
        const std::string target = Base::Path::Combine(directory, name);
        if (!kept.Written.Add(name) && (inMemory ? InMemorySessionAssets::ContainsFile(target) : Base::FileExists(target))) continue;
        if (inMemory) InMemorySessionAssets::StoreFile(target, bytes);
        else Base::WriteAllBytes(target, *bytes);
    }
}

std::optional<int> SceneExporter::ResolveGhostSubtileRoom(const RoomMap* roomMap, Base::Vector3 origin, const XObject* source) {
    if (roomMap == nullptr) return std::nullopt;
    const std::uint16_t r = roomMap->RoomAtPosition(std::clamp(static_cast<int>(origin.X * 16.f), 0, roomMap->Width * 16 - 1),
                                                    std::clamp(static_cast<int>(origin.Y * 16.f), 0, roomMap->Height * 16 - 1));
    if (r == RoomMap::NoRoom && source != nullptr && source->RoomWord84() >= 0 && source->RoomWord84() != RoomMap::NoRoom)
        return static_cast<int>(source->RoomWord84());
    return static_cast<int>(r);
}

bool SceneExporter::AppendDgrpGhostSprites(const Content::ObjectEntry& entry, std::uint32_t guid, std::int16_t objectId,
                                           std::int16_t graphic, Base::Vector3 origin, int direction, int level,
                                           const LotCamera& camera, std::int16_t house, std::optional<int> subtileRoom, bool contained,
                                           bool litLightSource, const std::vector<std::int16_t>* dynamicSpriteFlags,
                                           std::vector<Texture>& textures, FileMap& files,
                                           Base::Dictionary<SpriteKeyTuple, int, TupleHash>& spriteTextures,
                                           Base::Dictionary<SpriteKeyTuple, int, TupleHash>& spriteDepthTextures,
                                           std::vector<SceneSprite>& sprites) {
    const auto baseGraphic = static_cast<std::uint16_t>(entry.Definition[ObjdField::BaseGraphic]);
    const std::uint16_t selectedGraphic = SelectedGraphic(baseGraphic, graphic);
    const IffChunk* groupChunk = entry.File->Find(ResourceType::Dgrp, selectedGraphic);
    if (groupChunk == nullptr) return false;

    std::shared_ptr<const DrawGroup> group;
    try {
        group = CachedGroup(*entry.File, *groupChunk);
    } catch (const ResourceFormatException&) {
        return false;
    }

    const DrawGroupImage* image = SelectedImage(*group, direction, camera.Orientation());
    if (image == nullptr) return false;
    const DrawGroupImage* nearImage = SelectedImage(*group, direction, camera.Orientation(), 3);
    const DrawGroupImage* farImage = SelectedImage(*group, direction, camera.Orientation(), 1);
    const auto mediumUnitHeight = static_cast<float>(std::sqrt(64 * 64 / 2.0) * std::cos(std::numbers::pi / 6));

    char guidText[16];
    std::snprintf(guidText, sizeof guidText, "%08x", guid);
    const std::string guidHex = guidText;

    const auto PartTexture = [&](const DrawGroupSprite& part, const DepthFrame* frame, const IndexedFrame* legacy, int width, int height,
                                 int paletteId) -> int {
        const bool doubleAlpha = (part.Flags & 0x10) != 0;
        const int spriteKey = part.SpriteId | (doubleAlpha ? 0x1000000 : 0);
        const SpriteKeyTuple key{guid, spriteKey, part.Frame};
        int tex = 0;
        if (spriteTextures.TryGetValue(key, tex)) return tex;
        const ByteArray bytes = GetPartRgbaBytes(*entry.File, part, frame, legacy, width, height, paletteId);
        if (!bytes) return -1;
        const std::string baseName = "sprite-" + guidHex + "-" + std::to_string(part.SpriteId) + "-" + std::to_string(part.Frame) + ".rgba";
        const std::string name = doubleAlpha && files.ContainsKey(baseName)
                                     ? "sprite-" + guidHex + "-" + std::to_string(part.SpriteId) + "-" + std::to_string(part.Frame) + "-a2.rgba"
                                     : baseName;
        files.Set(name, bytes);
        tex = static_cast<int>(textures.size());
        textures.push_back(Texture{name, width, height, "rgba"});
        spriteTextures.Set(key, tex);
        return tex;
    };

    const auto PartDepth = [&](const DrawGroupSprite& part, const DepthFrame* frame, int width, int height) -> std::optional<int> {
        if (frame == nullptr) return std::nullopt;
        const SpriteKeyTuple key{guid, part.SpriteId, part.Frame};
        int depthIndex = 0;
        if (spriteDepthTextures.TryGetValue(key, depthIndex)) return depthIndex;
        const ByteArray depthBytes = GetPartDepthBytes(*entry.File, part, *frame);
        const std::string depthName =
            "sprite-depth-" + guidHex + "-" + std::to_string(part.SpriteId) + "-" + std::to_string(part.Frame) + ".depth8";
        files.Set(depthName, depthBytes);
        depthIndex = static_cast<int>(textures.size());
        textures.push_back(Texture{depthName, width, height, "depth8"});
        spriteDepthTextures.Set(key, depthIndex);
        return depthIndex;
    };

    for (int index = 0; index < static_cast<int>(image->Sprites.size()); index++) {
        const DrawGroupSprite& sprite = image->Sprites[static_cast<std::size_t>(index)];
        if (!DynamicSpriteVisible(sprite.SpriteId, entry.Definition[ObjdField::DynamicSpritesBaseId],
                                  entry.Definition[ObjdField::NumDynamicSprites], dynamicSpriteFlags))
            continue;
        const DgrpPart part = ReadDgrpPart(*entry.File, sprite, objectId, nullptr);
        const DepthFrame* frame = part.Frame;
        const int width = part.Width, height = part.Height;
        if (frame == nullptr && part.Legacy == nullptr) continue;
        if (!FrameHasPixels(width, height)) continue;
        const int texture = PartTexture(sprite, frame, part.Legacy, width, height, part.PaletteId);
        if (texture < 0) continue;
        const std::optional<int> depthTexture = PartDepth(sprite, frame, width, height);
        const auto [offsetX, offsetY] = RotateCardinalOffset(direction, sprite.Offset2, sprite.Offset3);
        const Base::Vector3 offset{offsetX, offsetY, sprite.Offset1};
        const auto point = camera.Project(origin.X + offset.X / 16, origin.Y + offset.Y / 16, origin.Z * 40);
        const int spriteX = static_cast<int>(point.X + static_cast<float>(sprite.X));
        const int spriteY = static_cast<int>(point.Y - offset.Z / 5 * mediumUnitHeight - static_cast<float>(height) + static_cast<float>(sprite.Y));

        const auto Zoom = [&](const DrawGroupImage* zoomed, float scale) -> std::optional<ZoomImage> {
            if (zoomed == nullptr || index >= static_cast<int>(zoomed->Sprites.size())) return std::nullopt;
            if (zoomed->Sprites.size() != image->Sprites.size() && index != 0) return std::nullopt;
            const DrawGroupSprite& other = zoomed->Sprites[static_cast<std::size_t>(index)];
            if ((other.Flags & 1) != (sprite.Flags & 1)) return std::nullopt;
            const DgrpPart o = ReadDgrpPart(*entry.File, other, objectId, nullptr);
            if (o.Frame == nullptr && o.Legacy == nullptr) return std::nullopt;
            if ((o.Frame != nullptr) != (frame != nullptr)) return std::nullopt;
            if (!FrameHasPixels(o.Width, o.Height)) return std::nullopt;
            const int otherTexture = PartTexture(other, o.Frame, o.Legacy, o.Width, o.Height, o.PaletteId);
            if (otherTexture < 0) return std::nullopt;
            const std::optional<int> otherDepth = PartDepth(other, o.Frame, o.Width, o.Height);
            if (otherDepth.has_value() != depthTexture.has_value()) return std::nullopt;
            const float zoomedX = static_cast<float>(static_cast<int>(scale * point.X + static_cast<float>(other.X))) / scale;
            const float zoomedY = static_cast<float>(static_cast<int>(scale * (point.Y - offset.Z / 5 * mediumUnitHeight) -
                                                                      static_cast<float>(o.Height) + static_cast<float>(other.Y))) /
                                  scale;
            ZoomImage zoom;
            zoom.Texture = otherTexture;
            zoom.X = zoomedX - static_cast<float>(spriteX);
            zoom.Y = zoomedY - static_cast<float>(spriteY);
            zoom.Width = static_cast<float>(o.Width) / scale;
            zoom.Height = static_cast<float>(o.Height) / scale;
            zoom.DepthTexture = otherDepth;
            return zoom;
        };

        const std::pair<float, float> depth = depthTexture ? SpriteDepth(camera, origin, offset) : std::pair{0.f, 0.f};
        const float sortDepth = camera.DepthOrder(origin.X + offset.X / 16, origin.Y + offset.Y / 16) + 0.001f * origin.Z +
                                (contained ? 0.01f : 0.f);
        const bool unlitSprite = (sprite.Flags & 4) != 0 || house == 99 || (litLightSource && entry.Definition[ObjdField::Type] != 8);
        std::optional<int> room;
        if (!unlitSprite) room = entry.Definition[ObjdField::BuildModeType] == 7 ? std::optional<int>(65534) : subtileRoom;
        SceneSprite out;
        out.Texture = texture;
        out.X = static_cast<float>(spriteX);
        out.Y = static_cast<float>(spriteY);
        out.Width = width;
        out.Height = height;
        out.Flip = (sprite.Flags & 1) != 0;
        out.ObjectID = objectId;
        out.Depth = sortDepth;
        out.Layer = 1;
        out.DepthTexture = depthTexture;
        if (depthTexture) {
            out.DepthNear = depth.first;
            out.DepthFar = depth.second;
        }
        out.Level = level;
        out.Room = room;
        if (NearArt) out.Near = Zoom(nearImage, 2.f);
        if (FarArt) out.Far = Zoom(farImage, 0.5f);
        sprites.push_back(std::move(out));
    }
    return true;
}

Json SceneExporter::FinalizeGhostObject(const std::string& directory, Kept& kept, int cameraOrientation, const std::vector<Texture>& textures,
                                        FileMap& files, const std::vector<SceneSprite>& sprites) {
    WriteGhostAssetFiles(directory, kept, files);
    // The sprite positions are floats in the C# records, so Min/Max and the subtractions are float.
    float fMinX = sprites.front().X, fMinY = sprites.front().Y, fMaxX = sprites.front().X + static_cast<float>(sprites.front().Width),
          fMaxY = sprites.front().Y + static_cast<float>(sprites.front().Height);
    for (const auto& s : sprites) {
        fMinX = std::min(fMinX, s.X);
        fMinY = std::min(fMinY, s.Y);
        fMaxX = std::max(fMaxX, s.X + static_cast<float>(s.Width));
        fMaxY = std::max(fMaxY, s.Y + static_cast<float>(s.Height));
    }
    std::vector<SceneSprite> ghostSprites = sprites;
    std::ranges::stable_sort(ghostSprites, [](const SceneSprite& a, const SceneSprite& b) {
        // Comparer<float>.Default: NaN sorts before every number.
        if (std::isnan(a.Depth)) return !std::isnan(b.Depth);
        if (std::isnan(b.Depth)) return false;
        return a.Depth < b.Depth;
    });
    for (auto& s : ghostSprites) {
        s.X = s.X - fMinX;
        s.Y = s.Y - fMinY;
    }
    Json textureArray = Json::Array();
    for (const auto& t : textures) textureArray.Add(t.ToJson());
    Json spriteArray = Json::Array();
    for (const auto& s : ghostSprites) spriteArray.Add(s.ToJson());
    Json ghostScene = Json::Object({{"schemaVersion", 1},
                                    {"house", 0},
                                    {"width", fMaxX - fMinX},
                                    {"height", fMaxY - fMinY},
                                    {"cameraOrientation", cameraOrientation},
                                    {"textures", std::move(textureArray)},
                                    {"sprites", std::move(spriteArray)},
                                    {"limitations", Json::Array()}});
    return Json::Object({{"x", fMinX + kept.ShiftX}, {"y", fMinY + kept.ShiftY}, {"scene", std::move(ghostScene)}});
}

bool SceneExporter::TryBuildPlacementGhost(const Content::ObjectRegistry& registry, SimulationWorld& world, std::int16_t house,
                                           AnimationState& state, std::int64_t revision, const std::string& directory,
                                           const std::vector<XObject*>& entities, int viewLevel, int cameraOrientation, int lotSize,
                                           std::optional<Json>& ghost) {
    ghost.reset();
    if (state.Revision != revision || !state.KeptState || state.KeptState->CameraOrientation != cameraOrientation ||
        state.KeptState->ViewLevel != viewLevel || static_cast<int>(state.KeptState->Heights.size()) < Size * Size)
        return false;
    Kept& kept = *state.KeptState;

    for (XObject* entity : entities) {
        if (dynamic_cast<XPerson*>(entity) != nullptr) return false;
        for (const auto& slot : entity->RuntimeSlots)
            if (slot->ReadWord(0x10) != 0) return false;
    }

    const int activeLotSize = world.Globals.size() > 23 && world.Globals[23] > 0 && world.Globals[23] <= Size ? world.Globals[23] : lotSize;
    const LotCamera camera(cameraOrientation, activeLotSize, activeLotSize);
    const float slotHeightOffsets[] = {0.f, 2.5f, 4.f, 4.05f, 0.f, 0.f, 0.f, 4.f, 0.f};
    std::unordered_map<const XObject*, Base::Vector3> objectPositions;
    std::unordered_set<const XObject*> resolvingContainment;

    const auto RootPosition = [&](const ObjectPosition& tile) {
        const float lift = kept.StoryFoundation(tile.Height) != nullptr
                               ? kept.StoryFoundation(tile.Height)->PointLift(static_cast<float>(tile.X) / 16.f, static_cast<float>(tile.Y) / 16.f)
                               : 0.f;
        return Base::Vector3{static_cast<float>(tile.X) / 16.f, static_cast<float>(tile.Y) / 16.f,
                             EntityTransform::StoryBase(tile.Height) +
                                 (ElevationAt(kept.Heights, kept.BaseHeight, static_cast<float>(tile.X) / 16.f + 0.5f,
                                              static_cast<float>(tile.Y) / 16.f + 0.5f) +
                                  lift) /
                                     40};
    };

    std::function<bool(XObject&, Base::Vector3&)> TryResolveObjectPosition;
    const auto TryResolveSlotPosition = [&](XObject& container, int index, Base::Vector3& position) -> bool {
        Base::Vector3 origin;
        if (!TryResolveObjectPosition(container, origin)) {
            position = {};
            return false;
        }
        if (index < 0) {
            position = origin;
            return true;
        }
        const auto& defSlots = container.DefinitionSlots;
        int matchedSlotIndex = -1;
        int matchIndex = 0;
        for (int sIndex = 0; sIndex < static_cast<int>(defSlots.size()); sIndex++) {
            if (defSlots[static_cast<std::size_t>(sIndex)].Type != 0) continue;
            if (matchIndex == index) {
                matchedSlotIndex = sIndex;
                break;
            }
            matchIndex++;
        }
        if (matchedSlotIndex < 0) {
            position = origin;
            return true;
        }
        const auto& slotDef = defSlots[static_cast<std::size_t>(matchedSlotIndex)];
        float height;
        const int slotHeight = slotDef.Height;
        if (slotHeight == 1 || slotHeight == 2 || slotHeight == 3 || slotHeight == 4 || slotHeight == 8) {
            height = slotHeightOffsets[slotHeight - 1];
        } else if (slotHeight >= 0 && slotHeight <= 9) {
            height = slotDef.Z;
        } else {
            position = {};
            return false;
        }
        const auto [rotatedX, rotatedY] = RotateCardinalOffset(container[ObjectData::Direction], slotDef.X / 16.f, slotDef.Y / 16.f);
        position = origin + Base::Vector3{rotatedX, rotatedY, height / 5};
        return true;
    };

    TryResolveObjectPosition = [&](XObject& entity, Base::Vector3& position) -> bool {
        const auto cached = objectPositions.find(&entity);
        if (cached != objectPositions.end()) {
            position = cached->second;
            return true;
        }
        if (!resolvingContainment.insert(&entity).second) {
            position = RootPosition(entity.Position);
            return true;
        }
        struct Release {
            std::unordered_set<const XObject*>& set;
            const XObject* item;
            ~Release() { set.erase(item); }
        } release{resolvingContainment, &entity};
        XObject* container = ContainmentParent(world, entity);
        if (container == nullptr && entity[ObjectData::ContainerId] != 0)
            container = world.ObjectById(entity[ObjectData::ContainerId]);
        if (dynamic_cast<XPerson*>(container) != nullptr) {
            position = {};
            return false;
        }
        const int hierarchySlot = entity[ObjectData::SlotHierNumber];
        if (hierarchySlot > 0 && container != nullptr) {
            if (!TryResolveSlotPosition(*container, hierarchySlot - 1, position)) return false;
        } else {
            position = RootPosition(entity.Position);
        }
        objectPositions.emplace(&entity, position);
        return true;
    };

    std::vector<Texture> textures;
    FileMap files;
    Base::Dictionary<SpriteKeyTuple, int, TupleHash> spriteTextures;
    Base::Dictionary<SpriteKeyTuple, int, TupleHash> spriteDepthTextures;
    std::vector<SceneSprite> sprites;

    for (XObject* entity : entities) {
        if (EntityTransform::LevelHidden(entity->Position.Height, viewLevel)) continue;
        if (entity->Position.X < 0 || entity->Position.Y < 0) continue;
        if ((*entity)[ObjectData::Hidden] != 0) continue;
        if (entity->Definition.size() > static_cast<std::size_t>(ObjdField::MasterId) &&
            static_cast<std::int16_t>(entity->Definition[static_cast<std::size_t>(ObjdField::SubIndex)]) < 0 &&
            entity->Definition[static_cast<std::size_t>(ObjdField::MasterId)] != 0)
            continue;
        const auto guid = static_cast<std::uint32_t>(entity->TypeRecord ? entity->TypeRecord->Key : 0);
        if (guid == 2179383033u) continue;
        const auto entry = registry.Find(guid);
        if (!entry) continue;
        Base::Vector3 origin;
        if (!TryResolveObjectPosition(*entity, origin)) return false;

        const int entityLevel = entity->Position.Height;
        std::shared_ptr<RoomMap> levelRooms;
        world.LotRoomMaps.TryGetValue(entityLevel, levelRooms);
        const std::optional<int> subtileRoom = ResolveGhostSubtileRoom(levelRooms.get(), origin, entity);
        AppendDgrpGhostSprites(*entry, guid, entity->Id, (*entity)[ObjectData::Graphic], origin, (*entity)[ObjectData::Direction],
                               entityLevel, camera, house, subtileRoom, IsHierarchyContained(entity),
                               (*entity)[ObjectData::LightingContribution0100] != 0, &entity->DynamicSpriteFlags, textures, files,
                               spriteTextures, spriteDepthTextures, sprites);
    }

    if (sprites.empty()) return true;
    ghost = FinalizeGhostObject(directory, kept, cameraOrientation, textures, files, sprites);
    return true;
}

bool SceneExporter::TryBuildCursorGhost(const Content::ObjectRegistry& registry, SimulationWorld& world, std::int16_t house,
                                        AnimationState& state, std::int64_t revision, const std::string& directory, std::uint32_t guid,
                                        std::int16_t objectId, std::int16_t graphic, ObjectPosition position, int direction,
                                        int cameraOrientation, int lotSize, const std::vector<std::int16_t>* dynamicSpriteFlags,
                                        std::optional<Json>& ghost) {
    ghost.reset();
    if (state.Revision != revision || !state.KeptState || state.KeptState->CameraOrientation != cameraOrientation ||
        (position.Height >= 1 && EntityTransform::LevelHidden(position.Height, state.KeptState->ViewLevel)) ||
        static_cast<int>(state.KeptState->Heights.size()) < Size * Size)
        return false;
    Kept& kept = *state.KeptState;
    if (position.Height < 1 || position.X < 0 || position.Y < 0 || guid == 2179383033u) return true;

    const auto entry = registry.Find(guid);
    if (!entry) return false;
    if (static_cast<std::int16_t>(entry->Definition[ObjdField::SubIndex]) < 0 && entry->Definition[ObjdField::MasterId] != 0) return true;

    const int activeLotSize = world.Globals.size() > 23 && world.Globals[23] > 0 && world.Globals[23] <= Size ? world.Globals[23] : lotSize;
    const LotCamera camera(cameraOrientation, activeLotSize, activeLotSize);
    XObject* source = world.ObjectById(objectId);
    const auto lift = [&](const ObjectPosition& p) {
        const auto* foundation = kept.StoryFoundation(p.Height);
        return foundation != nullptr ? foundation->PointLift(static_cast<float>(p.X) / 16.f, static_cast<float>(p.Y) / 16.f) : 0.f;
    };
    const ObjectPosition at = source == nullptr ? position : source->Position;
    const Base::Vector3 origin{static_cast<float>(at.X) / 16.f, static_cast<float>(at.Y) / 16.f,
                               EntityTransform::StoryBase(at.Height) +
                                   (ElevationAt(kept.Heights, kept.BaseHeight, static_cast<float>(at.X) / 16.f + 0.5f,
                                                static_cast<float>(at.Y) / 16.f + 0.5f) +
                                    lift(at)) /
                                       40};
    std::shared_ptr<RoomMap> levelRooms;
    world.LotRoomMaps.TryGetValue(position.Height, levelRooms);
    const std::optional<int> subtileRoom = ResolveGhostSubtileRoom(levelRooms.get(), origin, source);

    std::vector<Texture> textures;
    FileMap files;
    Base::Dictionary<SpriteKeyTuple, int, TupleHash> spriteTextures;
    Base::Dictionary<SpriteKeyTuple, int, TupleHash> spriteDepthTextures;
    std::vector<SceneSprite> sprites;
    if (!AppendDgrpGhostSprites(*entry, guid, objectId, graphic, origin, direction, position.Height, camera, house, subtileRoom, false,
                                false, dynamicSpriteFlags, textures, files, spriteTextures, spriteDepthTextures, sprites))
        return false;

    if (sprites.empty()) return true;
    ghost = FinalizeGhostObject(directory, kept, cameraOrientation, textures, files, sprites);
    return true;
}

bool SceneExporter::TryBuildWallPaintGhost(const IffFile& lot, SimulationWorld& world, const std::string& gameRoot, const std::string& directory,
                                           AnimationState& state, std::int64_t revision, int wallLevel, const std::string& wallMode,
                                           LotWalls& previewWalls, const std::set<std::tuple<int, int, int, int>>& changedWalls,
                                           int cameraOrientation, int lotSize, std::optional<Json>& wallPreview) {
    wallPreview.reset();
    if (state.Revision != revision || !state.KeptState || state.KeptState->CameraOrientation != cameraOrientation ||
        EntityTransform::LevelHidden(wallLevel, state.KeptState->ViewLevel) || state.KeptState->WallMode != wallMode ||
        static_cast<int>(state.KeptState->Heights.size()) < Size * Size)
        return false;
    Kept& kept = *state.KeptState;
    if (changedWalls.empty()) return true;

    const auto wallArtwork = FloorCatalog::TryOpenCoreIff(gameRoot, "walls.iff");
    if (!wallArtwork) return false;

    const int activeLotSize = world.Globals.size() > 23 && world.Globals[23] > 0 && world.Globals[23] <= Size ? world.Globals[23] : lotSize;
    const LotCamera camera(cameraOrientation, activeLotSize, activeLotSize);
    std::set<std::pair<int, int>> uniqueTiles;
    struct OrderedTile {
        int V, U, X, Y;
    };
    std::vector<OrderedTile> orderedTiles;
    for (const auto& changed : changedWalls) {
        const auto [changedX, changedY, changedLevel, changedDirection] = changed;
        (void)changedDirection;
        if (changedLevel != wallLevel) continue;
        if (static_cast<unsigned>(changedX) >= static_cast<unsigned>(lotSize) || static_cast<unsigned>(changedY) >= static_cast<unsigned>(lotSize) ||
            changedX >= LotWalls::Size || changedY >= LotWalls::Size)
            continue;
        if (!uniqueTiles.emplace(changedX, changedY).second) continue;
        const auto cp = camera.CameraPoint(static_cast<float>(changedX) + 0.5f, static_cast<float>(changedY) + 0.5f);
        orderedTiles.push_back({static_cast<int>(std::floor(cp.Y)), static_cast<int>(std::floor(cp.X)), changedX, changedY});
    }
    if (orderedTiles.empty()) return true;
    // The (V, U) keys are unique per tile, so the unstable List.Sort has a single possible result.
    std::ranges::sort(orderedTiles, [](const OrderedTile& a, const OrderedTile& b) { return a.V != b.V ? a.V < b.V : a.U < b.U; });

    const auto& dynamicWallFiles = DynamicWallEntries(gameRoot);
    const auto lotWallMap = ReadLotMaterialMap(lot, ResourceType::Parse("WALm"));
    std::shared_ptr<RoomMap> wallRooms;
    world.LotRoomMaps.TryGetValue(wallLevel, wallRooms);
    const auto& cutawayMask = kept.CutawayMask;
    const auto& objectStyles = kept.ObjectStyles;
    const auto& wallObjectKinds = kept.WallObjectKinds;
    const bool hasLiveObjects = kept.HasLiveObjects;
    const bool levelForcedDown = wallMode == "down" && wallLevel == kept.ViewLevel;
    const bool levelCutaway = wallMode == "cutaway" && wallLevel == kept.ViewLevel;
    const int upperLevel = LotGeometry::OffsetLevel(wallLevel, 1);
    const bool below = EntityTransform::Below(wallLevel, kept.ViewLevel);
    std::optional<LotArray> upperWalls;
    if (below) {
        if (upperLevel == kept.ViewLevel && kept.ViewLevelWalls) upperWalls = kept.ViewLevelWalls;
        else upperWalls = ReadWalls(lot, upperLevel);
    }
    std::optional<std::vector<std::uint16_t>> upperFloors;
    if (below) upperFloors = ReadFloors(lot, upperLevel);
    const bool upperForcedDown = wallMode == "down" && upperLevel == kept.ViewLevel;
    const bool upperCutaway = wallMode == "cutaway" && upperLevel == kept.ViewLevel;

    const auto IsCutawayPair = [&](int x1, int y1, int x2, int y2) {
        return cutawayMask && x1 >= 0 && y1 >= 0 && x1 < activeLotSize && y1 < activeLotSize && x2 >= 0 && y2 >= 0 && x2 < activeLotSize &&
               y2 < activeLotSize && (*cutawayMask)[static_cast<std::size_t>(y1 * activeLotSize + x1)] &&
               (*cutawayMask)[static_cast<std::size_t>(y2 * activeLotSize + x2)];
    };
    const auto kindAt = [&](int level, int x, int y, int side) {
        int kind = 0;
        wallObjectKinds.TryGetValue(std::tuple<int, int, int, int>{level, x, y, side}, kind);
        return kind;
    };
    const auto IsUpperDoorEdge = [&](int ownerX, int ownerY, int side, std::uint16_t storedStyle) {
        return kindAt(upperLevel, ownerX, ownerY, side) == 1 ||
               (!hasLiveObjects && (storedStyle == 3 || storedStyle == 5 || storedStyle == 6 || storedStyle == 15 || storedStyle == 23));
    };

    const auto UpperFloorTouchesSide = [&](int tx, int ty, int edgeSide) -> bool {
        if (!upperFloors || static_cast<unsigned>(tx) >= static_cast<unsigned>(activeLotSize) ||
            static_cast<unsigned>(ty) >= static_cast<unsigned>(activeLotSize))
            return false;
        const auto& floors = *upperFloors;
        const int uDiag = upperWalls && tx < upperWalls->Rows() && ty < upperWalls->Width() ? upperWalls->Element(tx, ty)[0] & 0x30 : 0;
        if (uDiag == 0x20) {
            const auto wTile = upperWalls->Element(tx, ty);
            const std::uint16_t basePat = floors[static_cast<std::size_t>(tx * Size + ty)] == 255 ? std::uint16_t{0} : floors[static_cast<std::size_t>(tx * Size + ty)];
            const std::uint16_t diagA = WallStyle0(wTile);
            const std::uint16_t diagB = WallPattern(wTile, 4);
            const std::uint16_t pat1 = diagA == 0 && diagB == 0 ? basePat : diagB;
            const std::uint16_t pat2 = diagA == 0 && diagB == 0 ? basePat : diagA;
            switch (edgeSide) {
                case 0: case 3: return HasFloorArtwork(pat2);
                case 1: case 2: return HasFloorArtwork(pat1);
                default: return HasFloorArtwork(pat1) || HasFloorArtwork(pat2);
            }
        }
        if (uDiag == 0x10) {
            const auto wTile = upperWalls->Element(tx, ty);
            const std::uint16_t basePat = floors[static_cast<std::size_t>(tx * Size + ty)] == 255 ? std::uint16_t{0} : floors[static_cast<std::size_t>(tx * Size + ty)];
            const std::uint16_t diagA = WallStyle0(wTile);
            const std::uint16_t diagB = WallPattern(wTile, 4);
            const std::uint16_t pat3 = diagA == 0 && diagB == 0 ? basePat : diagA;
            const std::uint16_t pat4 = diagA == 0 && diagB == 0 ? basePat : diagB;
            switch (edgeSide) {
                case 0: case 1: return HasFloorArtwork(pat3);
                case 2: case 3: return HasFloorArtwork(pat4);
                default: return HasFloorArtwork(pat3) || HasFloorArtwork(pat4);
            }
        }
        return HasFloorArtwork(floors[static_cast<std::size_t>(tx * Size + ty)]);
    };

    const auto CoveredByUpperSide0 = [&](int x, int y) -> bool {
        if (!below) return false;
        if (upperWalls && x < upperWalls->Rows() && y < upperWalls->Width()) {
            const auto uTile = upperWalls->Element(x, y);
            const std::uint16_t uStyle0 = WallStyle0(uTile);
            if ((uTile[0] & 1) != 0 && NormalizedWallStyle(uStyle0) == 1 &&
                !((upperForcedDown || (upperCutaway && IsCutawayPair(x, y, x - 1, y))) && IsUpperDoorEdge(x, y, 0, uStyle0)))
                return true;
        }
        return UpperFloorTouchesSide(x, y, 0) || UpperFloorTouchesSide(x - 1, y, 2);
    };
    const auto CoveredByUpperSide1 = [&](int x, int y) -> bool {
        if (!below) return false;
        if (upperWalls && x < upperWalls->Rows() && y < upperWalls->Width()) {
            const auto uTile = upperWalls->Element(x, y);
            const std::uint16_t uStyle1 = WallStyle1(uTile);
            if ((uTile[0] & 2) != 0 && NormalizedWallStyle(uStyle1) == 1 &&
                !((upperForcedDown || (upperCutaway && IsCutawayPair(x, y, x, y - 1))) && IsUpperDoorEdge(x, y, 1, uStyle1)))
                return true;
        }
        return UpperFloorTouchesSide(x, y, 1) || UpperFloorTouchesSide(x, y - 1, 3);
    };
    const auto CoveredByUpperDiagonal = [&](int x, int y, int diag) -> bool {
        if (!below) return false;
        if (upperWalls && x < upperWalls->Rows() && y < upperWalls->Width()) {
            const auto uTile = upperWalls->Element(x, y);
            const std::uint16_t uStyle1 = WallStyle1(uTile);
            if ((uTile[0] & 0x30) == diag && IsSolidWallStyle(uStyle1) &&
                !((upperForcedDown || (upperCutaway && cutawayMask && (*cutawayMask)[static_cast<std::size_t>(y * activeLotSize + x)])) &&
                  IsUpperDoorEdge(x, y, 1, uStyle1)))
                return true;
        }
        return UpperFloorTouchesSide(x, y, 4);
    };

    std::vector<Texture> textures;
    FileMap files;
    WallTextures wallTextures;
    Base::Dictionary<std::tuple<int, int>, int, TupleHash> wallSplitTextures;
    WallDepthTextures wallDepthTextures;
    std::vector<SceneSprite> sprites;

    const auto Elevation = [&](float x, float y) { return ElevationAt(kept.Heights, kept.BaseHeight, x, y); };
    const auto IsDoorEdge = [&](int ownerX, int ownerY, int side, std::uint16_t storedStyle) {
        return kindAt(wallLevel, ownerX, ownerY, side) == 1 ||
               (!hasLiveObjects && (storedStyle == 3 || storedStyle == 5 || storedStyle == 6 || storedStyle == 15 || storedStyle == 23));
    };
    const auto IsWindowEdge = [&](int ownerX, int ownerY, int side, std::uint16_t storedStyle) {
        return kindAt(wallLevel, ownerX, ownerY, side) == 2 ||
               (!hasLiveObjects && (storedStyle == 4 || storedStyle == 9 || storedStyle == 10 || storedStyle == 11 ||
                                    (storedStyle >= 16 && storedStyle <= 22)));
    };
    const auto WallTexture = [&](std::uint16_t pattern, const WallStyleArt& styleArt, int frame, bool isDown, int zoom, bool sealTop = false) {
        return ResolveWallTexture(wallArtwork.get(), gameRoot, lotWallMap, dynamicWallFiles, pattern, styleArt, frame, isDown, zoom, textures,
                                  files, wallTextures, nullptr, sealTop);
    };
    const auto ArchitectureDepthOf = [&](int configuration, int colorTexture) {
        const int width = textures[static_cast<std::size_t>(colorTexture)].Width;
        const int height = textures[static_cast<std::size_t>(colorTexture)].Height;
        return ResolveArchitectureDepthTexture(configuration, width, height, textures, files, wallDepthTextures);
    };
    const auto Zoom = [&](std::uint16_t pattern, const WallStyleArt& wallStyle, int zoom, float scale,
                          const std::array<std::array<int, 4>, 4>& rectangles, int configuration, int artFace, bool isDown,
                          bool sealTop) -> std::optional<ZoomImage> {
        const int art = WallTexture(pattern, wallStyle, artFace, isDown, zoom, sealTop);
        if (art < 0) return std::nullopt;
        const auto& medium = WallRectangles()[static_cast<std::size_t>(artFace)];
        const auto& zoomed = rectangles[static_cast<std::size_t>(artFace)];
        ZoomImage image;
        image.Texture = art;
        image.X = static_cast<float>(zoomed[0]) / scale - static_cast<float>(medium[0]);
        image.Y = static_cast<float>(zoomed[1]) / scale - static_cast<float>(medium[1]);
        image.Width = static_cast<float>(zoomed[2]) / scale;
        image.Height = static_cast<float>(zoomed[3]) / scale;
        image.DepthTexture = ArchitectureDepthOf(configuration, art);
        return image;
    };

    for (const OrderedTile& tile : orderedTiles) {
        const int v = tile.V, u = tile.U, sourceX = tile.X, sourceY = tile.Y;
        const auto Cutaway = [&](int otherX, int otherY) {
            return levelCutaway && cutawayMask && otherX >= 0 && otherY >= 0 && otherX < activeLotSize && otherY < activeLotSize &&
                   (*cutawayMask)[static_cast<std::size_t>(sourceY * activeLotSize + sourceX)] &&
                   (*cutawayMask)[static_cast<std::size_t>(otherY * activeLotSize + otherX)];
        };

        const auto AddFace = [&](int face, int neighbourX, int neighbourY) {
            const auto [ownerX, ownerY, side] = EdgeOwner(sourceX, sourceY, neighbourX, neighbourY);
            if (ownerX < 0 || ownerY < 0 || ownerX >= activeLotSize || ownerY >= activeLotSize || ownerX >= LotWalls::Size ||
                ownerY >= LotWalls::Size)
                return;
            const auto owner = previewWalls.At(ownerX, ownerY);
            if ((owner[0] & (side == 0 ? 1 : 2)) == 0) return;
            const int sourceDirection = camera.SourceWallDirection(face);
            const std::uint16_t storedStyle = previewWalls.GetStyle(ownerX, ownerY, side);
            const std::uint16_t style = NormalizedWallStyle(storedStyle);
            if (style != 1 || !changedWalls.contains({sourceX, sourceY, wallLevel, sourceDirection})) return;
            const bool faceDown = levelForcedDown || Cutaway(neighbourX, neighbourY);
            if (faceDown && IsDoorEdge(ownerX, ownerY, side, storedStyle)) return;
            const bool sealTop = !faceDown && (side == 0 ? CoveredByUpperSide0(ownerX, ownerY) : CoveredByUpperSide1(ownerX, ownerY));
            const int patternSlot = neighbourX < sourceX ? 4 : neighbourX > sourceX ? 7 : neighbourY < sourceY ? 5 : 6;
            const std::uint16_t pattern = previewWalls.GetPattern(sourceX, sourceY, patternSlot);
            std::optional<WallStyleArt> objectStyle;
            if (const WallStyleArt* found = objectStyles.Find({wallLevel, ownerX, ownerY, side})) objectStyle = *found;
            const WallStyleArt wallStyle = faceDown && IsWindowEdge(ownerX, ownerY, side, storedStyle) ? WallStyleArt::Base(1)
                                                                                                        : ResolveWallStyle(style, objectStyle);
            const int texture = WallTexture(pattern, wallStyle, face, faceDown, 1, sealTop);
            if (texture < 0) return;
            const auto* foundation = kept.StoryFoundation(wallLevel);
            const float altitude =
                (Elevation(static_cast<float>(sourceX), static_cast<float>(sourceY)) +
                 (foundation != nullptr ? foundation->EdgeLift(sourceX, sourceY, neighbourX, neighbourY) : 0.f)) /
                    40.f +
                EntityTransform::StoryBase(wallLevel);
            const auto interval = camera.SpriteDepthCamera(static_cast<float>(u), static_cast<float>(v), altitude);
            const auto point = camera.ProjectCamera(static_cast<float>(u), static_cast<float>(v), altitude * 40);
            const auto& rectangle = WallRectangles()[static_cast<std::size_t>(face)];
            int faceSubX, faceSubY;
            switch (sourceDirection) {
                case 0: faceSubX = 2; faceSubY = 8; break;
                case 1: faceSubX = 8; faceSubY = 2; break;
                case 2: faceSubX = 13; faceSubY = 8; break;
                default: faceSubX = 8; faceSubY = 13; break;
            }
            std::optional<int> faceRoom;
            if (wallRooms && sourceX >= 0 && sourceY >= 0 && sourceX < wallRooms->Width && sourceY < wallRooms->Height)
                faceRoom = wallRooms->RoomAtPosition(sourceX * 16 + faceSubX, sourceY * 16 + faceSubY);
            else if (wallRooms)
                faceRoom = wallRooms->RoomAt(sourceX, sourceY);
            SceneSprite sprite;
            sprite.Texture = texture;
            sprite.X = point.X - 34 + static_cast<float>(rectangle[0]);
            sprite.Y = point.Y - 158 + static_cast<float>(rectangle[1]);
            sprite.Width = rectangle[2];
            sprite.Height = rectangle[3];
            sprite.Flip = false;
            sprite.ObjectID = 0;
            sprite.Depth = camera.DepthOrderCamera(static_cast<float>(u), static_cast<float>(v)) - 0.5f;
            sprite.Layer = 1;
            sprite.DepthTexture = ArchitectureDepthOf(face + 4, texture);
            sprite.DepthNear = interval.first;
            sprite.DepthFar = interval.second;
            sprite.Wall = WallSide{sourceX, sourceY, wallLevel, sourceDirection, 0, std::nullopt, std::nullopt};
            sprite.Level = wallLevel;
            sprite.Room = faceRoom;
            sprite.ArchitectureDepth = WallDepth{sourceX, sourceY, wallLevel, face + 4};
            if (NearArt) sprite.Near = Zoom(pattern, wallStyle, 2, 2.f, NearWallRectangles(), face, face, faceDown, sealTop);
            if (FarArt) sprite.Far = Zoom(pattern, wallStyle, 0, 0.5f, FarWallRectangles(), face + 8, face, faceDown, sealTop);
            sprites.push_back(std::move(sprite));
        };

        const auto AddDiagonal = [&]() {
            const auto owner = previewWalls.At(sourceX, sourceY);
            const int sourceDiag = owner[0] & 0x30;
            if (sourceDiag != 0x10 && sourceDiag != 0x20) return;
            const int cameraDiag = camera.Orientation() % 2 == 0 ? sourceDiag : sourceDiag ^ 0x30;
            const int face = cameraDiag == 0x10 ? 2 : 3;
            const int sourceDirection = camera.SourceWallDirection(face);
            const std::uint16_t storedStyle = previewWalls.GetStyle(sourceX, sourceY, 1);
            if (NormalizedWallStyle(storedStyle) != 1 || !changedWalls.contains({sourceX, sourceY, wallLevel, sourceDirection})) return;
            const std::uint16_t style = storedStyle;
            const bool diagDown = levelForcedDown || (levelCutaway && IsSolidWallStyle(style) && cutawayMask &&
                                                      (*cutawayMask)[static_cast<std::size_t>(sourceY * activeLotSize + sourceX)]);
            if (diagDown && IsDoorEdge(sourceX, sourceY, 1, storedStyle)) return;
            const bool sealTop = !diagDown && IsSolidWallStyle(style) && CoveredByUpperDiagonal(sourceX, sourceY, sourceDiag);
            const int extraDiagTop = face == 3 && sealTop ? 2 : 0;
            const auto [primarySlot, facingSide] = DiagonalFacingSlotAndSide(sourceDiag, camera.Orientation());
            const int secondarySlot = primarySlot == 6 ? 7 : 6;
            const std::uint16_t primaryPattern = previewWalls.GetPattern(sourceX, sourceY, primarySlot);
            const std::uint16_t secondaryPattern = previewWalls.GetPattern(sourceX, sourceY, secondarySlot);
            const std::uint16_t pattern = primaryPattern != 0 ? primaryPattern : secondaryPattern;
            const std::uint16_t leftPattern = secondaryPattern != 0 ? secondaryPattern : primaryPattern;
            std::optional<WallStyleArt> objectStyle;
            if (const WallStyleArt* found = objectStyles.Find({wallLevel, sourceX, sourceY, 1})) objectStyle = *found;
            const WallStyleArt wallStyle = diagDown && IsWindowEdge(sourceX, sourceY, 1, storedStyle) ? WallStyleArt::Base(1)
                                                                                                       : ResolveWallStyle(style, objectStyle);
            const auto DiagTexture = [&](int zoom) -> int {
                if (face == 3 && leftPattern != pattern) {
                    const int left = WallTexture(leftPattern, wallStyle, face, diagDown, zoom, sealTop);
                    const int right = WallTexture(pattern, wallStyle, face, diagDown, zoom, sealTop);
                    return SplitVerticalWallTexture(left, right, textures, files, wallSplitTextures);
                }
                return WallTexture(pattern, wallStyle, face, diagDown, zoom, sealTop);
            };
            const auto DiagZoom = [&](int zoom, float scale, const std::array<std::array<int, 4>, 4>& rectangles,
                                      int configuration) -> std::optional<ZoomImage> {
                const int art = DiagTexture(zoom);
                if (art < 0) return std::nullopt;
                const auto& medium = WallRectangles()[static_cast<std::size_t>(face)];
                const auto& zoomed = rectangles[static_cast<std::size_t>(face)];
                ZoomImage image;
                image.Texture = art;
                image.X = static_cast<float>(zoomed[0]) / scale - static_cast<float>(medium[0]);
                image.Y = static_cast<float>(zoomed[1]) / scale - static_cast<float>(medium[1]);
                image.Width = static_cast<float>(zoomed[2]) / scale;
                image.Height = static_cast<float>(zoomed[3]) / scale + static_cast<float>(extraDiagTop);
                image.DepthTexture = ArchitectureDepthOf(configuration, art);
                return image;
            };
            const int texture = DiagTexture(1);
            if (texture < 0) return;
            const auto* foundation = kept.StoryFoundation(wallLevel);
            const float altitude = (Elevation(static_cast<float>(sourceX), static_cast<float>(sourceY)) +
                                    (foundation != nullptr ? foundation->TileTopLift(sourceX, sourceY) : 0.f)) /
                                       40.f +
                                   EntityTransform::StoryBase(wallLevel);
            const auto interval = camera.SpriteDepthCamera(static_cast<float>(u), static_cast<float>(v), altitude);
            const auto point = camera.ProjectCamera(static_cast<float>(u), static_cast<float>(v), altitude * 40);
            const auto& rectangle = WallRectangles()[static_cast<std::size_t>(face)];
            int diagSubX, diagSubY;
            if (sourceDiag == 0x10) {
                diagSubX = primarySlot == 6 ? 4 : 12;
                diagSubY = primarySlot == 6 ? 4 : 12;
            } else {
                diagSubX = primarySlot == 6 ? 4 : 12;
                diagSubY = primarySlot == 6 ? 12 : 4;
            }
            std::optional<int> diagRoom;
            if (wallRooms && sourceX >= 0 && sourceY >= 0 && sourceX < wallRooms->Width && sourceY < wallRooms->Height)
                diagRoom = wallRooms->RoomAtPosition(sourceX * 16 + diagSubX, sourceY * 16 + diagSubY);
            else if (wallRooms)
                diagRoom = wallRooms->RoomAt(sourceX, sourceY);
            SceneSprite sprite;
            sprite.Texture = texture;
            sprite.X = point.X - 34 + static_cast<float>(rectangle[0]);
            sprite.Y = point.Y - 158 + static_cast<float>(rectangle[1]) - static_cast<float>(extraDiagTop);
            sprite.Width = rectangle[2];
            sprite.Height = rectangle[3] + extraDiagTop;
            sprite.Flip = false;
            sprite.ObjectID = 0;
            sprite.Depth = camera.DepthOrderCamera(static_cast<float>(u), static_cast<float>(v)) - 0.5f;
            sprite.Layer = 1;
            sprite.DepthTexture = ArchitectureDepthOf(face + 4, texture);
            sprite.DepthNear = interval.first;
            sprite.DepthFar = interval.second;
            sprite.Wall = WallSide{sourceX, sourceY, wallLevel, sourceDirection, 0, sourceDiag, facingSide};
            sprite.Level = wallLevel;
            sprite.Room = diagRoom;
            sprite.ArchitectureDepth = WallDepth{sourceX, sourceY, wallLevel, face + 4};
            if (NearArt) sprite.Near = DiagZoom(2, 2.f, NearWallRectangles(), face);
            if (FarArt) sprite.Far = DiagZoom(0, 0.5f, FarWallRectangles(), face + 8);
            sprites.push_back(std::move(sprite));
        };

        const auto [leftX, leftY] = camera.SourceTile(u - 1, v);
        const auto [upX, upY] = camera.SourceTile(u, v - 1);
        AddFace(0, leftX, leftY);
        AddFace(1, upX, upY);
        AddDiagonal();
    }

    if (sprites.empty()) return true;

    WriteGhostAssetFiles(directory, kept, files);
    float minX = sprites.front().X, minY = sprites.front().Y, maxX = sprites.front().X + static_cast<float>(sprites.front().Width),
          maxY = sprites.front().Y + static_cast<float>(sprites.front().Height);
    for (const auto& s : sprites) {
        minX = std::min(minX, s.X);
        minY = std::min(minY, s.Y);
        maxX = std::max(maxX, s.X + static_cast<float>(s.Width));
        maxY = std::max(maxY, s.Y + static_cast<float>(s.Height));
    }
    Json textureArray = Json::Array();
    for (const auto& t : textures) textureArray.Add(t.ToJson());
    Json spriteArray = Json::Array();
    for (SceneSprite s : sprites) {
        s.X = s.X - minX;
        s.Y = s.Y - minY;
        spriteArray.Add(s.ToJson());
    }
    Json ghostScene = Json::Object({{"schemaVersion", 1},
                                    {"house", 0},
                                    {"width", maxX - minX},
                                    {"height", maxY - minY},
                                    {"lotWidth", lotSize},
                                    {"lotHeight", lotSize},
                                    {"viewLevel", wallLevel},
                                    {"stories", std::max(Stories(lot), wallLevel)},
                                    {"cameraOrientation", cameraOrientation},
                                    {"textures", std::move(textureArray)},
                                    {"sprites", std::move(spriteArray)},
                                    {"limitations", Json::Array()}});
    wallPreview = Json::Object({{"x", minX + kept.ShiftX}, {"y", minY + kept.ShiftY}, {"scene", std::move(ghostScene)}});
    return true;
}

}  // namespace SimsSimulation
