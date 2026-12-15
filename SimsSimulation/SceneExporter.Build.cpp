// SceneExporter.LotBuilder.cs, `Build`: one function whose local functions are `[&]` lambdas in the C# order, ported in
// sections. A section ends where the C# next declares something the following section needs.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <map>
#include <sstream>

#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsSimulation/EntityTransform.hpp"
#include "SimsSimulation/FanSeasonsGround.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using namespace SimsEngine::World;
using SimsEngine::Content::ObjectEntry;

SceneExporter::BuildResult SceneExporter::Build(
    const std::shared_ptr<const IffFile>& lotShared, SimulationWorld& world, const SimsEngine::Content::ObjectRegistry& registry,
    const std::string& gameRoot, const std::string& directory, std::int16_t house, std::int64_t revision, int viewLevel,
    std::string wallMode, int cameraOrientation, std::optional<std::pair<int, int>> cutawayTile, bool roofsVisible,
    AnimationState* retain, bool animating, std::int64_t sequence, std::int64_t updates,
    const std::vector<std::uint16_t>* cutawayRooms, std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom,
    const BuildOptions& options) {
    const IffFile& lot = *lotShared;
    const bool showLoweredPortals = options.ShowLoweredPortals;
    const float subTickAlpha = options.SubTickAlpha;
    const bool directAnimation = options.DirectAnimation;
    const bool hideInteriorPeople = options.HideInteriorPeople;
    const bool allowPlumbbob = options.AllowPlumbbob;
    const std::optional<std::int16_t> authoritativeSelectedPersonId = options.AuthoritativeSelectedPersonId;
    const bool raiseHoveredWalls = options.RaiseHoveredWalls;
    const std::shared_ptr<SimsNative::Plugins::IPluginObjectSpriteModifier>& spriteModifier = options.SpriteModifier;
    const int cachedSpriteVariant = options.CachedSpriteVariant;
    const std::optional<int> storiesOverride = options.StoriesOverride;
    const bool lotThumbnail = options.LotThumbnail;
    const bool externalSeasonsPresented = options.ExternalSeasonsPresented;
    const bool includeVoxelMap = options.IncludeVoxelMap;
    const bool cutawayDeltaOnly = options.CutawayDeltaOnly;

    if (roofsVisible) wallMode = "up";
    const auto shadowParts = GetShadowParts(registry);
    // SIMI global 23 defines the active lot size, while saved ARRY layers retain a fixed 64-cell
    // storage stride.
    const int lotSize = world.Globals.size() > 23 && world.Globals[23] > 0 && world.Globals[23] <= Size ? world.Globals[23] : Size;
    std::vector<bool> thumbnailMask, thumbnailUnmasked;  // empty unless lotThumbnail
    if (lotThumbnail) {
        thumbnailMask.assign(Size * Size, false);
        thumbnailUnmasked.assign(Size * Size, false);
        const auto flagsArray = ReadArray(lot, 8);
        bool anyMasked = false;
        if (flagsArray) {
            for (int fx = 0; fx < Size && fx < flagsArray->Rows(); fx++)
                for (int fy = 0; fy < Size && fy < flagsArray->Width(); fy++) {
                    const int f = flagsArray->Element(fx, fy)[0];
                    if ((f & 0x20) == 0) {
                        thumbnailUnmasked[static_cast<std::size_t>(fx * Size + fy)] = true;
                        if ((f & 0x01) != 0) {
                            thumbnailMask[static_cast<std::size_t>(fx * Size + fy)] = true;
                            anyMasked = true;
                        }
                    }
                }
        }
        if (!anyMasked) {
            for (int fx = 1; fx < lotSize - 1; fx++)
                for (int fy = 1; fy < lotSize - 1; fy++) {
                    thumbnailMask[static_cast<std::size_t>(fx * Size + fy)] = true;
                    thumbnailUnmasked[static_cast<std::size_t>(fx * Size + fy)] = true;
                }
        }
    }
    const auto IsInThumbnailLot = [&](int tx, int ty) {
        return !lotThumbnail || (static_cast<std::uint32_t>(tx) < static_cast<std::uint32_t>(Size) &&
                                 static_cast<std::uint32_t>(ty) < static_cast<std::uint32_t>(Size) &&
                                 thumbnailMask[static_cast<std::size_t>(tx * Size + ty)]);
    };
    const auto IsObjectTileInThumbnailLot = [&](int tx, int ty, bool wallMounted) {
        if (!lotThumbnail) return true;
        if (static_cast<std::uint32_t>(tx) >= static_cast<std::uint32_t>(Size) || static_cast<std::uint32_t>(ty) >= static_cast<std::uint32_t>(Size)) return false;
        if (thumbnailMask[static_cast<std::size_t>(tx * Size + ty)]) return true;
        if (!wallMounted || !thumbnailUnmasked[static_cast<std::size_t>(tx * Size + ty)]) return false;
        return IsInThumbnailLot(tx - 1, ty) || IsInThumbnailLot(tx + 1, ty) || IsInThumbnailLot(tx, ty - 1) || IsInThumbnailLot(tx, ty + 1);
    };
    static const bool ProfileEnabled = std::getenv("SIMS_PROFILE") != nullptr;
    auto lapWatch = std::chrono::steady_clock::now();
    std::string lapText;
    const auto Lap = [&](const std::string& name) {
        if (!ProfileEnabled) return;
        const auto now = std::chrono::steady_clock::now();
        lapText += " " + name + "=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now - lapWatch).count());
        lapWatch = now;
    };
    const auto fanGround = animating || lotThumbnail ? nullptr : FanSeasonsGround::For(&world, &registry, house, externalSeasonsPresented);
    const bool viewingBasement = LotGeometry::IsBasement(viewLevel);
    const bool buriedBasement = !viewingBasement && !lotThumbnail && LotTiles::HasBasement(lot);
    const auto Hidden = [&](int level) {
        return EntityTransform::LevelHidden(level, viewLevel) || (LotGeometry::IsBasement(level) && !viewingBasement && !buriedBasement);
    };
    std::optional<Base::HashSet<std::tuple<int, int>, TupleHash>> stairwells;
    if (buriedBasement && world.LotTileFlags) {
        const auto& stairwellTiles = *world.LotTileFlags;
        for (XObject* item : world.WalkOrder) {
            if (item->Position.Height != 1 || !item->TypeRecord || item->TypeRecord->AutonomyAlternativeTypeFlag != 3 ||
                (static_cast<std::uint16_t>((*item)[ObjectData::PlacementFlags]) & 1) != 0 ||
                !stairwellTiles.Dug(item->Position.X >> 4, item->Position.Y >> 4))
                continue;
            if (!stairwells) stairwells.emplace();
            stairwells->Add({item->Position.X >> 4, item->Position.Y >> 4});
        }
    }
    // string.Join(';', stairwells.Order()): the tuples sorted by X then Y, each written "(X, Y)".
    std::string stairwellKey;
    if (stairwells) {
        std::vector<std::tuple<int, int>> ordered;
        for (const auto& tile : *stairwells) ordered.push_back(tile);
        std::sort(ordered.begin(), ordered.end());
        for (std::size_t i = 0; i < ordered.size(); i++) {
            if (i > 0) stairwellKey += ';';
            stairwellKey += "(" + std::to_string(std::get<0>(ordered[i])) + ", " + std::to_string(std::get<1>(ordered[i])) + ")";
        }
    }
    const std::optional<std::string> fanGroundKey = fanGround ? std::optional<std::string>(fanGround->Key()) : std::nullopt;
    const int modifierVariant = spriteModifier ? spriteModifier->SpriteVariant() : 0;
    Kept* candidateStatic = retain != nullptr ? retain->KeptState.get() : nullptr;
    Kept* prevStatic =
        !animating && !lotThumbnail && !roofsVisible && revision < 1000000 && candidateStatic != nullptr &&
                candidateStatic->Lot.get() == lotShared.get() && candidateStatic->CachedLightingHouse == house &&
                candidateStatic->ViewLevel == viewLevel && candidateStatic->CameraOrientation == cameraOrientation &&
                !candidateStatic->RoofsVisible && candidateStatic->StoriesOverride == storiesOverride &&
                candidateStatic->FanGroundKey == fanGroundKey && candidateStatic->StairwellKey == stairwellKey &&
                candidateStatic->SpriteVariant == modifierVariant && candidateStatic->SpriteModifier == spriteModifier &&
                candidateStatic->Textures.size() < 8192 && candidateStatic->UnshiftedTerrain && candidateStatic->UnshiftedStaticMeshes &&
                candidateStatic->StaticMeshVertices
            ? candidateStatic
            : nullptr;
    if (cutawayDeltaOnly && (prevStatic == nullptr || prevStatic != retain->KeptState.get() || !prevStatic->Exported ||
                             prevStatic->WallMode != wallMode))
        return std::monostate{};
    const std::shared_ptr<Kept> keptOwner = animating || cutawayDeltaOnly ? retain->KeptState : std::make_shared<Kept>();
    Kept& kept = *keptOwner;
    std::vector<float> heights = animating ? kept.Heights : prevStatic != nullptr ? prevStatic->Heights : ReadHeights(lot);
    const float baseHeight = animating ? kept.BaseHeight : prevStatic != nullptr ? prevStatic->BaseHeight : heights[0];
    std::shared_ptr<LotFoundation> foundation =
        animating ? kept.Foundation : prevStatic != nullptr ? prevStatic->Foundation : std::make_shared<LotFoundation>(LotFoundation::Read(lot));
    if (viewingBasement || (foundation && !foundation->Any())) foundation = nullptr;
    std::shared_ptr<LotFoundation> upperFoundation;
    if (animating) {
        upperFoundation = kept.UpperFoundation;
    } else if (prevStatic != nullptr) {
        upperFoundation = prevStatic->UpperFoundation;
    } else {
        auto upper = UpperFoundation(foundation.get(), lot, world);
        upperFoundation = upper.SameAsGround ? foundation : upper.Value ? std::make_shared<LotFoundation>(std::move(*upper.Value)) : nullptr;
    }
    const auto StoryFoundation = [&](int level) -> const LotFoundation* {
        return LotGeometry::IsBasement(level) ? nullptr : level >= 2 ? upperFoundation.get() : foundation.get();
    };
    const RoomMap* rooms = nullptr;
    {
        std::shared_ptr<RoomMap> roomMap;
        if (world.LotRoomMaps.TryGetValue(viewLevel, roomMap)) rooms = roomMap.get();
    }
    const LotCamera camera(cameraOrientation, lotSize, lotSize);
    const auto stamp = LightingStamp(world);
    std::optional<SceneLighting::State> baseLighting;
    const Kept* lightingCacheSource = animating ? &kept : prevStatic;
    if (lightingCacheSource != nullptr && lightingCacheSource->CachedLightingHouse == house &&
        lightingCacheSource->CachedLightingXor == stamp.Xor && lightingCacheSource->CachedLightingSum == stamp.Sum &&
        lightingCacheSource->CachedLightingRoomCount == stamp.RoomCount && lightingCacheSource->CachedLightingMapRooms == stamp.MapRooms &&
        lightingCacheSource->CachedLightingMinute == stamp.Minute && lightingCacheSource->CachedLightingPhase == stamp.Phase) {
        baseLighting = lightingCacheSource->CachedLighting;
        if (!animating) {
            kept.CachedLighting = baseLighting;
            kept.CachedLightingHouse = house;
            kept.CachedLightingXor = stamp.Xor;
            kept.CachedLightingSum = stamp.Sum;
            kept.CachedLightingRoomCount = stamp.RoomCount;
            kept.CachedLightingMapRooms = stamp.MapRooms;
            kept.CachedLightingMinute = stamp.Minute;
            kept.CachedLightingPhase = stamp.Phase;
        }
    } else {
        const SceneLighting::State* previousLighting =
            lightingCacheSource != nullptr && lightingCacheSource->CachedLighting ? &*lightingCacheSource->CachedLighting : nullptr;
        baseLighting = SceneLighting::Build(world, rooms, house, previousLighting);
        kept.CachedLighting = baseLighting;
        kept.CachedLightingHouse = house;
        kept.CachedLightingXor = stamp.Xor;
        kept.CachedLightingSum = stamp.Sum;
        kept.CachedLightingRoomCount = stamp.RoomCount;
        kept.CachedLightingMapRooms = stamp.MapRooms;
        kept.CachedLightingMinute = stamp.Minute;
        kept.CachedLightingPhase = stamp.Phase;
    }

    const auto TileSpriteLightByte = [&](std::optional<int> subtileRoom) -> int {
        if (house == 99 || !baseLighting) return 255;
        if (subtileRoom && *subtileRoom >= 0 && *subtileRoom < static_cast<int>(baseLighting->Rooms.size()))
            return baseLighting->Rooms[static_cast<std::size_t>(*subtileRoom)].R;
        return baseLighting->Outside.R;
    };

    const auto HeightAt = [&](int x, int y) { return HeightAtArray(heights, x, y); };
    const auto Elevation = [&](float x, float y) { return ElevationAt(heights, baseHeight, x, y); };
    const auto ClampedElevation = [&](float x, float y) {
        return Elevation(std::clamp(x, 1.f, std::max(1.f, static_cast<float>(lotSize) - 1.001f)),
                         std::clamp(y, 1.f, std::max(1.f, static_cast<float>(lotSize) - 1.001f)));
    };
    const auto Lift = [&](float x, float y, int level = 1) {
        const LotFoundation* story = StoryFoundation(level);
        return story != nullptr ? story->PointLift(x, y) : 0.f;
    };
    const auto TileTop = [&](int x, int y, int level = 1) {
        const LotFoundation* story = StoryFoundation(level);
        return story != nullptr ? story->TileTopLift(x, y) : 0.f;
    };
    const auto EdgeLift = [&](int ax, int ay, int bx, int by, int level = 1) {
        const LotFoundation* story = StoryFoundation(level);
        return story != nullptr ? story->EdgeLift(ax, ay, bx, by) : 0.f;
    };
    const auto RoofLift = [&](const DrawnRoof& roof) {
        return FoundationAreaLift(foundation.get(), roof.X, roof.Y, roof.Right(), roof.Bottom());
    };
    std::map<const RoofGrid*, std::optional<std::vector<float>>> roofCellLifts;
    const auto RoofCellLift = [&](const RoofGrid& grid, int row, int column) -> float {
        auto found = roofCellLifts.find(&grid);
        if (found == roofCellLifts.end()) found = roofCellLifts.emplace(&grid, FoundationRoofCellLift(foundation.get(), grid)).first;
        return found->second ? (*found->second)[static_cast<std::size_t>(row * grid.Size() + column)] : 0.f;
    };
    const auto AvatarElevation = [&](float x, float y, int level) { return ClampedElevation(x, y) + Lift(x, y, level); };
    const auto WallMountExtra = [&](int flags2, int placement, int direction, float x, float y, int level) -> float {
        const LotFoundation* mounted = StoryFoundation(level);
        if (mounted == nullptr || (flags2 & 0xc000) == 0) return 0.f;
        return std::max(0.f, mounted->WallObjectLift(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)), direction, placement) -
                                 Lift(x, y, level));
    };
    Base::HashSet<int> nonInteractiveIds;

    std::vector<TerrainVertex> terrain;                       // animating: unused (the C# null)
    std::vector<std::tuple<Vertex, int, int>> meshVertices;   // animating: unused
    if (!animating && prevStatic != nullptr) {
        terrain = *prevStatic->UnshiftedTerrain;
        meshVertices = *prevStatic->StaticMeshVertices;
    }
    std::vector<Texture> ownTextures;
    if (!animating && prevStatic != nullptr) ownTextures = prevStatic->Textures;
    std::vector<Texture>& textures = animating ? kept.Textures : ownTextures;
    const int animationStart = animating ? static_cast<int>(textures.size()) : 0;
    FileMap files;
    std::vector<Mesh> meshes;
    std::vector<SceneSprite> sprites;
    Base::HashSet<std::string> missingResources;
    std::shared_ptr<const IffFile> floorArtwork;
    if (animating && kept.HasFloorArtwork) {
        floorArtwork = kept.FloorArtwork;
    } else if (prevStatic != nullptr && prevStatic->HasFloorArtwork) {
        floorArtwork = prevStatic->FloorArtwork;
        kept.FloorArtwork = floorArtwork;
        kept.HasFloorArtwork = true;
    } else {
        floorArtwork = FloorCatalog::TryOpenCoreIff(gameRoot, "floors.iff");
        kept.FloorArtwork = floorArtwork;
        kept.HasFloorArtwork = true;
    }
    using FloorShadowTextureMap = decltype(Kept::FloorShadowTextures);
    using SpriteTextureDict = decltype(Kept::SpriteTextures);
    using SpeechTextureDict = decltype(Kept::SpeechImageTextures);
    FloorShadowTextureMap ownFloorShadowTextures;
    if (!animating && prevStatic != nullptr) ownFloorShadowTextures = prevStatic->FloorShadowTextures;
    FloorShadowTextureMap& floorShadowTextures = animating ? kept.FloorShadowTextures : ownFloorShadowTextures;
    SpriteTextureDict ownSpriteTextures;
    if (!animating && prevStatic != nullptr) ownSpriteTextures = prevStatic->SpriteTextures;
    SpriteTextureDict& spriteTextures = animating ? kept.SpriteTextures : ownSpriteTextures;
    SpeechTextureDict ownSpeechImageTextures;
    if (!animating && prevStatic != nullptr) ownSpeechImageTextures = prevStatic->SpeechImageTextures;
    SpeechTextureDict& speechImageTextures = animating ? kept.SpeechImageTextures : ownSpeechImageTextures;
    SpriteTextureDict ownSpriteDepthTextures;
    if (!animating && prevStatic != nullptr) ownSpriteDepthTextures = prevStatic->SpriteDepthTextures;
    SpriteTextureDict& spriteDepthTextures = animating ? kept.SpriteDepthTextures : ownSpriteDepthTextures;
    if (prevStatic != nullptr) {
        kept.ObjectSprites = prevStatic->ObjectSprites;
        kept.AvatarTextures = prevStatic->AvatarTextures;
    }

    const auto FloorShadowTexture = [&](int shadowId, int attenuation, int zoom) -> std::optional<int> {
        // floors.iff stores pre-authored shadow SPR2s at 0x300..0x350 for IDs 0/16; other IDs modulate base diamond (z-1)*0x100.
        if (!floorArtwork || shadowId < 0 || shadowId > 255 || attenuation >= 0xf8 || zoom < 1 || zoom > 3) return std::nullopt;
        const std::tuple<int, int, int> key{shadowId, attenuation, zoom};
        {
            std::optional<int> cached;
            if (floorShadowTextures.TryGetValue(key, cached)) return cached;
        }
        floorShadowBytesCache.TrimIfNeeded(512);
        const auto cachedPixels = floorShadowBytesCache.GetOrAdd({floorArtwork.get(), shadowId, attenuation, zoom}, [&]() -> FloorShadowBytes {
            const IffFile& artwork = *floorArtwork;
            const int sId = shadowId, atten = attenuation, z = zoom;
            const std::uint16_t spriteId = sId == 0 || sId == 16
                                               ? static_cast<std::uint16_t>(0x300 + (z - 1) * 0x20 + (sId == 16 ? 0x10 : 0))
                                               : static_cast<std::uint16_t>((z - 1) * 0x100);
            const IffChunk* chunk = artwork.Find(ResourceType::Spr2, spriteId);
            if (chunk == nullptr) return {};
            const auto art = CachedDepthSprite(artwork, *chunk);
            if (art->Frames().empty()) return {};
            const DepthFrame& frame = art->Frames()[0];
            const bool generated = !(sId == 0 || sId == 16);
            std::array<int, 4> lookupTypes{};
            if (generated) {
                lookupTypes = ShadowLookupValues(sId);
                for (const int type : lookupTypes)
                    if (type == 2 || type == 4 || type == 6) return {};
            }
            std::vector<std::uint8_t> buffer(static_cast<std::size_t>(frame.Width) * static_cast<std::size_t>(frame.Height) * 4);
            const int generatedWidth = frame.Width + (frame.Width & 1);
            const float scale = generatedWidth > 0 ? 2.f / static_cast<float>(generatedWidth) : 0.f;
            bool anyVisible = false;
            for (int pixel = 0; pixel < frame.Width * frame.Height; pixel++) {
                if (frame.Alpha[static_cast<std::size_t>(pixel)] == 0) continue;
                int shadeByte;
                if (generated) {
                    const int row = pixel / frame.Width;
                    const int column = pixel - row * frame.Width;
                    const float halfX = (static_cast<float>(column) - static_cast<float>(generatedWidth) * 0.5f) * 0.5f;
                    const float halfY = static_cast<float>(row) - static_cast<float>(frame.Height) * 0.5f;
                    const float u = std::clamp(0.5f + scale * (halfY + halfX), 0.f, 1.f);
                    const float v = std::clamp(0.5f + scale * (halfY - halfX), 0.f, 1.f);
                    const float shade = EvaluateFloorShadowShade(lookupTypes, u, v);
                    shadeByte = std::clamp(static_cast<int>(std::clamp(1.f - shade, 0.f, 1.f) * 255.f + 0.5f), 0, 255);
                } else {
                    shadeByte = frame.Indices[static_cast<std::size_t>(pixel)];
                }
                const int adjusted = shadeByte + atten;
                if (adjusted >= 0xf8) continue;
                const auto opacity = static_cast<std::uint8_t>(std::clamp(255 - adjusted, 0, 255) * frame.Alpha[static_cast<std::size_t>(pixel)] / 31);
                if (opacity == 0) continue;
                buffer[static_cast<std::size_t>(pixel) * 4 + 3] = opacity;
                anyVisible = true;
            }
            if (!anyVisible) return {};
            return FloorShadowBytes{frame.Width, frame.Height, std::move(buffer)};
        });
        if (!cachedPixels->Bytes) {
            floorShadowTextures.Set(key, std::nullopt);
            return std::nullopt;
        }
        const std::string attenuationTag = attenuation < 0 ? "m" + std::to_string(-attenuation) : std::to_string(attenuation);
        const std::string name = "floor-shadow-" + std::to_string(shadowId) + "-" + attenuationTag + "-" + std::to_string(zoom) + ".rgba";
        files.Set(name, std::make_shared<const std::vector<std::uint8_t>>(*cachedPixels->Bytes));
        const int texture = static_cast<int>(textures.size());
        textures.push_back(Texture{name, cachedPixels->Width, cachedPixels->Height, "rgba"});
        floorShadowTextures.Set(key, texture);
        return texture;
    };
    const auto FloorShadowAtFn = [&](std::optional<int> shadowId, int shadowBrightness, int roomLightByte, int zoom, float x, float y,
                                     float altitude = 0) -> std::optional<ZoomImage> {
        if (!shadowId || *shadowId < 0 || *shadowId > 255) return std::nullopt;
        const int attenuation = std::clamp(shadowBrightness - roomLightByte + 0xff, -255, 0xf8);
        const std::optional<int> textureIndex = FloorShadowTexture(*shadowId, attenuation, zoom);
        if (!textureIndex) return std::nullopt;
        const auto point = camera.Project(x, y, altitude * 40.f);
        const Texture& dimensions = textures[static_cast<std::size_t>(*textureIndex)];
        const float factor = zoom == 1 ? 0.5f : zoom == 3 ? 2.f : 1.f;
        const float shadowWidth = static_cast<float>(dimensions.Width) / factor;
        const float shadowHeight = static_cast<float>(dimensions.Height) / factor;
        return ZoomImage{*textureIndex, point.X - shadowWidth / 2, point.Y - shadowHeight / 2, shadowWidth, shadowHeight, std::nullopt};
    };
    std::optional<LotArray> viewWallsForMask = animating ? kept.ViewLevelWalls : ReadWalls(lot, viewLevel);
    std::optional<Mask> cutawayMask;
    if (animating && kept.ViewLevel == viewLevel && kept.WallMode == wallMode && kept.CameraOrientation == cameraOrientation &&
        kept.CutawayTile == cutawayTile && kept.CutawaySim == cutawaySim && kept.CutawayZoom == cutawayZoom &&
        kept.CutawayRaiseHoveredWalls == raiseHoveredWalls && CutawayRoomsSequenceEqual(kept.CutawayRooms, cutawayRooms))
        cutawayMask = kept.CutawayMask;
    else
        cutawayMask = ComputeCutawayMask(rooms, camera, lotSize, wallMode, cutawayTile,
                                         cutawayRooms, cutawaySim, cutawayZoom, heights, baseHeight, raiseHoveredWalls,
                                         viewWallsForMask ? &*viewWallsForMask : nullptr, foundation.get());

    const auto IsCutawayPair = [&](int x1, int y1, int x2, int y2) {
        return cutawayMask && x1 >= 0 && y1 >= 0 && x1 < lotSize && y1 < lotSize && x2 >= 0 && y2 >= 0 && x2 < lotSize && y2 < lotSize &&
               (*cutawayMask)[static_cast<std::size_t>(y1 * lotSize + x1)] && (*cutawayMask)[static_cast<std::size_t>(y2 * lotSize + x2)];
    };

    const auto IsWallObjectLowered = [&](int level, int tileX, int tileY, int flags1, int flags2, int wallPlacement, int direction,
                                         bool unresetPortalFallback = false) {
        if (roofsVisible || level != viewLevel || showLoweredPortals) return false;
        // Flags bit 0x400 marks cutaway-hidden wall objects (paintings/lamps/phones omit it to stay visible).
        const bool hideForCutaway = (flags1 & 0x400) != 0 || (unresetPortalFallback && (flags2 & 0xc000) != 0);
        if (!hideForCutaway) return false;
        if (wallMode == "down") return true;
        if (wallMode != "cutaway" || !cutawayMask) return false;
        if (tileX < 0 || tileY < 0 || tileX >= lotSize || tileY >= lotSize) return false;
        if (!(*cutawayMask)[static_cast<std::size_t>(tileY * lotSize + tileX)]) return false;
        const int maskedPlacement = wallPlacement & 5;
        if (!(maskedPlacement == 1 || maskedPlacement == 4)) return true;
        const int dir = (direction & 7) >> 1;
        const int side = (dir + (maskedPlacement == 1 ? 0 : 2)) & 3;
        int nx, ny;
        switch (side) {
            case 0: nx = tileX; ny = tileY - 1; break;
            case 1: nx = tileX + 1; ny = tileY; break;
            case 2: nx = tileX; ny = tileY + 1; break;
            default: nx = tileX - 1; ny = tileY; break;
        }
        return IsCutawayPair(tileX, tileY, nx, ny);
    };

    // @@NEXT-SECTION@@
    (void)animationStart; (void)sequence; (void)updates; (void)directAnimation; (void)hideInteriorPeople; (void)allowPlumbbob;
    (void)authoritativeSelectedPersonId; (void)cachedSpriteVariant; (void)includeVoxelMap; (void)shadowParts; (void)Hidden;
    (void)IsObjectTileInThumbnailLot; (void)Lap; (void)terrain; (void)meshVertices; (void)missingResources; (void)sprites; (void)meshes;
    (void)TileSpriteLightByte; (void)HeightAt; (void)TileTop; (void)EdgeLift; (void)RoofLift; (void)RoofCellLift; (void)AvatarElevation;
    (void)WallMountExtra; (void)nonInteractiveIds; (void)speechImageTextures; (void)spriteTextures; (void)spriteDepthTextures;
    (void)FloorShadowAtFn; (void)IsWallObjectLowered; (void)directory; (void)lapText; (void)subTickAlpha;
    return std::monostate{};
}

}  // namespace SimsSimulation
