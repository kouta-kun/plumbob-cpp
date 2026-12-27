// SceneExporter.LotBuilder.cs, `Build`: one function whose local functions are `[&]` lambdas in the C# order, ported in
// sections. A section ends where the C# next declares something the following section needs.
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <map>
#include <sstream>

#include "Base/FloatClass.hpp"
#include "Base/GsImage.hpp"
#include "SimsSimulation/ArtPictures.hpp"
#include "Base/PaletteImage.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Formats/LotObjects.hpp"
#include "SimsEngine/Formats/ObjectState.hpp"
#include "SimsEngine/Formats/ObjectTypeTable.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/World/LotRoof.hpp"
#include "SimsEngine/World/LotRoofGrid.hpp"
#include "SimsEngine/World/LotRoofCoverage.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsEngine/World/RoofCellMesh.hpp"
#include "SimsEngine/World/RoofFootprint.hpp"
#include "SimsEngine/World/RoofShade.hpp"
#include "SimsEngine/World/RoofShapeMesh.hpp"
#include "Base/File.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsSimulation/EntityTransform.hpp"
#include "SimsSimulation/FanSeasonsGround.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "Base/Culture.hpp"
#include "SimsSimulation/SceneExporter.hpp"
#include "Base/MemMark.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsSimulation/AvatarSceneGeometry.hpp"
#include "SimsSimulation/BitmapCodec.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"
#include "SimsSimulation/SimPortrait.hpp"
#include <numbers>
#include <unordered_map>
#include <unordered_set>

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using namespace SimsEngine::World;
using SimsEngine::Content::ObjectEntry;

namespace {

// The C# `world.HeadSeekGeometryResolver` closure keeps the exporter's locals alive after Build returns: the simulation
// calls it on later ticks. Everything that closure (BuildAvatar, ObjectPosition and what they call) touches lives here,
// on the heap, owned by the resolver that Build installs.
struct HeadSeekClosure {
    SimulationWorld* world = nullptr;
    std::optional<SimsSimulation::LotCamera> camera;
    int lotSize = 0;
    int viewLevel = 0;
    int cameraOrientation = 0;
    bool animating = false;
    bool allowPlumbbob = true;
    float subTickAlpha = 0;
    std::int64_t updates = 0;
    std::vector<float> heights;
    float baseHeight = 0;
    std::shared_ptr<LotFoundation> foundation;
    std::shared_ptr<LotFoundation> upperFoundation;
    std::function<bool(int)> Hidden;
    std::function<const LotFoundation*(int)> StoryFoundation;
    std::function<float(float, float)> Elevation;
    std::function<float(float, float)> ClampedElevation;
    std::function<float(float, float, int)> Lift;
    std::function<float(float, float, int)> AvatarElevation;
    std::function<float(int, int, int, float, float, int)> WallMountExtra;
    Base::HashSet<int> nonInteractiveIds;
    Base::HashSet<std::string> missingResources;

    // ---- avatar and object positions (C# locals captured by BuildAvatar / ObjectPosition / SlotPosition) ----
    using PartList = std::shared_ptr<const std::vector<AvatarSceneGeometry::Part>>;
    std::shared_ptr<AvatarSceneGeometry> avatarGeometry;
    Base::Dictionary<std::int16_t, PartList> avatarParts;
    SceneExporter::VertexArena* avatarVertexArena = nullptr;
    Base::HashSet<std::int16_t> buildingAvatars;
    XPerson* selectedPerson = nullptr;
    std::optional<Base::Dictionary<std::int16_t, std::vector<std::uint32_t>>> heldPropGuidsByPerson;
    std::unordered_map<XObject*, Base::Vector3> objectPositions;
    std::unordered_set<XObject*> resolvingContainment;
    std::array<float, 9> slotHeightOffsets{0.f, 2.5f, 4.f, 4.05f, 0.f, 0.f, 0.f, 4.f, 0.f};

    void BuildAvatar(XPerson& person, bool refreshPose = false, bool poseOnly = false);
    Base::Vector3 ObjectPosition(XObject& entity);
    Base::Vector3 RootPosition(const SimsEngine::Simulation::ObjectPosition& tile);
    Base::Vector3 SlotPosition(XObject& container, int index);
};

void HeadSeekClosure::BuildAvatar(XPerson& person, bool refreshPose, bool poseOnly) {
    if (!refreshPose && avatarParts.ContainsKey(person.Id)) return;
    PartList previousParts;
    const bool hadPreviousParts = avatarParts.TryGetValue(person.Id, previousParts);
    if (refreshPose) avatarParts.Remove(person.Id);
    if (!buildingAvatars.Add(person.Id)) {
        if (refreshPose && hadPreviousParts) avatarParts.Set(person.Id, previousParts);
        if (!refreshPose) avatarParts.Set(person.Id, std::make_shared<const std::vector<AvatarSceneGeometry::Part>>());
        return;
    }
    struct Release {
        Base::HashSet<std::int16_t>& set;
        std::int16_t id;
        ~Release() { set.Remove(id); }
    } release{buildingAvatars, person.Id};
    try {
        std::optional<Base::Vector3> attachmentRoot;
        std::optional<float> inheritedRootDirection;
        XObject* parent = SceneExporter::ContainmentParent(*world, person);
        Base::Vector2 appPos;
        float appDir = 0;
        if (world->OffLotTransit.TryGetApproachingPersonVisual(person.Id, animating ? subTickAlpha : 0.f, appPos, appDir)) {
            const float appAlt = EntityTransform::StoryBase(person.Position.Height) + AvatarElevation(appPos.X, appPos.Y, person.Position.Height) / 40.f;
            attachmentRoot = Base::Vector3(appPos.X, appPos.Y, appAlt);
            inheritedRootDirection = appDir;
            if (appPos.X < 1.1f || appPos.Y < 1.1f || appPos.X > static_cast<float>(lotSize) - 1.1f || appPos.Y > static_cast<float>(lotSize) - 1.1f)
                nonInteractiveIds.Add(person.Id);
        } else if (person[ObjectData::SlotHierNumber] == 2 && dynamic_cast<XPerson*>(parent) != nullptr &&
                   SceneExporter::HeadSlotTargets(*world, *static_cast<XPerson*>(parent), &person) &&
                   static_cast<XPerson*>(parent)->Position.Height >= 1 &&
                   (!Hidden(static_cast<XPerson*>(parent)->Position.Height) ||
                    (static_cast<XPerson*>(parent)->Position.Height == LotGeometry::OffsetLevel(viewLevel, 1) &&
                     (*static_cast<XPerson*>(parent))[PersonData::WalkingUpStairs] != 0))) {
            XPerson& parentPerson = *static_cast<XPerson*>(parent);
            BuildAvatar(parentPerson, refreshPose, poseOnly);
            if (const auto headPosition = avatarGeometry->HeadPosition(&parentPerson)) {
                attachmentRoot = *headPosition;
                inheritedRootDirection = avatarGeometry->RootDirection(&parentPerson);
            }
        }

        // headIndicatorKind: 1=selected plumbbob, 2=date plumbbob, 3=fame star.
        bool headSlotOccupied = false;
        if (person.Slots.size() > 2 && person.Slots[2] != 0) {
            for (XObject* item : world->WalkOrder) {
                if (item != &person && (*item)[ObjectData::SlotHierNumber] == 2 && SceneExporter::ContainmentParent(*world, *item) == &person &&
                    SceneExporter::HeadSlotTargets(*world, person, item)) {
                    headSlotOccupied = true;
                    break;
                }
            }
        }
        const int headIndicatorKind =
            headSlotOccupied || !allowPlumbbob ? 0
            : selectedPerson != nullptr && person.Id == selectedPerson->Id ? 1
            : selectedPerson != nullptr && (*selectedPerson)[PersonData::AutoFollowHotDate] > 0 &&
                    (*selectedPerson)[PersonData::AutoFollowHotDate] == person.Id ? 2
            : person[PersonData::FameStarPower09] >= 10 ? 3 : 0;

        AvatarSceneGeometry::BuildOptions buildOptions;
        buildOptions.AttachmentRoot = attachmentRoot;
        buildOptions.InheritedRootDirection = inheritedRootDirection;
        buildOptions.HeadIndicatorKind = headIndicatorKind;
        buildOptions.SubTickAlpha = animating ? subTickAlpha : 0.f;
        buildOptions.Updates = updates;
        buildOptions.CareerHost = world->CareerHost;
        if (heldPropGuidsByPerson) buildOptions.HeldPropGuids = heldPropGuidsByPerson->Find(person.Id);
        buildOptions.PoseOnly = poseOnly;
        buildOptions.Arena = avatarVertexArena;
        const int personLevel = person.Position.Height;
        auto built = std::make_shared<const std::vector<AvatarSceneGeometry::Part>>(avatarGeometry->Build(
            &person, personLevel, cameraOrientation, [this, personLevel](float x, float y) { return AvatarElevation(x, y, personLevel); },
            *camera, buildOptions));
        avatarParts.Set(person.Id, poseOnly && hadPreviousParts ? previousParts : built);
    } catch (...) {
        if (refreshPose && hadPreviousParts) avatarParts.Set(person.Id, previousParts);
        throw;
    }
}

Base::Vector3 HeadSeekClosure::RootPosition(const SimsEngine::Simulation::ObjectPosition& tile) {
    const float fx = static_cast<float>(tile.X) / 16.f, fy = static_cast<float>(tile.Y) / 16.f;
    return Base::Vector3(fx, fy, EntityTransform::StoryBase(tile.Height) + (Elevation(fx + 0.5f, fy + 0.5f) + Lift(fx, fy, tile.Height)) / 40);
}

Base::Vector3 HeadSeekClosure::ObjectPosition(XObject& entity) {
    if (const auto cached = objectPositions.find(&entity); cached != objectPositions.end()) return cached->second;
    if (!resolvingContainment.insert(&entity).second) return RootPosition(entity.Position);
    struct Release {
        std::unordered_set<XObject*>& set;
        XObject* entity;
        ~Release() { set.erase(entity); }
    } release{resolvingContainment, &entity};
    XObject* container = SceneExporter::ContainmentParent(*world, entity);
    if (container == nullptr && entity[ObjectData::ContainerId] != 0) container = world->ObjectById(entity[ObjectData::ContainerId]);
    const auto position = SceneExporter::ResolveObjectPosition(
        entity, container,
        [this, &entity](const SimsEngine::Simulation::ObjectPosition& tile) {
            return RootPosition(tile) + Base::Vector3(0.f, 0.f,
                                                      WallMountExtra(static_cast<std::uint16_t>(entity[ObjectData::FlagField2]),
                                                                     entity[ObjectData::WallPlacementFlags], entity[ObjectData::Direction],
                                                                     static_cast<float>(tile.X) / 16.f, static_cast<float>(tile.Y) / 16.f, tile.Height) / 40.f);
        },
        [this](XPerson& person) { return avatarParts.ContainsKey(person.Id) ? avatarGeometry->HeadPosition(&person).value_or(SlotPosition(person, 1)) : SlotPosition(person, 1); },
        [this](XObject& parent, int slotIndex) { return SlotPosition(parent, slotIndex); },
        [this](XPerson& person) { return avatarParts.ContainsKey(person.Id) ? avatarGeometry->HandPosition(&person).value_or(SlotPosition(person, 0)) : SlotPosition(person, 0); },
        [this](XPerson& person) { return avatarParts.ContainsKey(person.Id) ? avatarGeometry->PelvisPosition(&person).value_or(SlotPosition(person, 2)) : SlotPosition(person, 2); },
        [this](XPerson& person) {
            return avatarParts.ContainsKey(person.Id) ? avatarGeometry->HeadAttachmentPosition(&person).value_or(SlotPosition(person, 3)) : SlotPosition(person, 3);
        });
    objectPositions.emplace(&entity, position);
    return position;
}

Base::Vector3 HeadSeekClosure::SlotPosition(XObject& container, int index) {
    const Base::Vector3 origin = ObjectPosition(container);
    if (index < 0) return origin;
    const auto& defSlots = container.DefinitionSlots;
    int matchedSlotIndex = -1;
    int matchIndex = 0;
    for (std::size_t slot = 0; slot < defSlots.size(); slot++) {
        if (defSlots[slot].Type != 0) continue;
        if (matchIndex == index) {
            matchedSlotIndex = static_cast<int>(slot);
            break;
        }
        matchIndex++;
    }
    if (matchedSlotIndex < 0) return origin;
    const auto& item = defSlots[static_cast<std::size_t>(matchedSlotIndex)];
    float height;
    switch (item.Height) {
        case 1: case 2: case 3: case 4: case 8: height = slotHeightOffsets[static_cast<std::size_t>(item.Height - 1)]; break;
        case 0: case 5: case 6: case 7: case 9: height = item.Z; break;
        default: throw Base::InvalidDataException("Invalid object containment slot height");
    }
    const auto [rotatedX, rotatedY] = SceneExporter::RotateCardinalOffset(container[ObjectData::Direction], item.X / 16.f, item.Y / 16.f);
    return origin + Base::Vector3(rotatedX, rotatedY, dynamic_cast<XPerson*>(&container) != nullptr ? 0.f : height / 5);
}

}  // namespace

SceneExporter::BuildResult SceneExporter::Build(
    const std::shared_ptr<const IffFile>& lotShared, SimulationWorld& world, const SimsEngine::Content::ObjectRegistry& registry,
    const std::string& gameRoot, const std::string& directory, std::int16_t house, std::int64_t revision, int viewLevel,
    std::string wallMode, int cameraOrientation, std::optional<std::pair<int, int>> cutawayTile, bool roofsVisible,
    AnimationState* retain, bool animating, std::int64_t sequence, std::int64_t updates,
    const std::vector<std::uint16_t>* cutawayRooms, std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom,
    const BuildOptions& options) {
    const struct Release {
        ~Release() {
            if (HalfArt) ReleaseFullSizeArt();
        }
    } release;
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
    const auto st = std::make_shared<HeadSeekClosure>();
    HeadSeekClosure* const self = st.get();
    self->world = &world;
    self->lotSize = lotSize;
    self->viewLevel = viewLevel;
    self->cameraOrientation = cameraOrientation;
    self->animating = animating;
    self->allowPlumbbob = options.AllowPlumbbob;
    self->subTickAlpha = options.SubTickAlpha;
    self->updates = updates;
    self->camera.emplace(cameraOrientation, lotSize, lotSize);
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
        Base::MemMark(("export: " + name).c_str());
        if (!ProfileEnabled) return;
        const auto now = std::chrono::steady_clock::now();
        lapText += " " + name + "=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now - lapWatch).count());
        lapWatch = now;
    };
    const auto fanGround = animating || lotThumbnail ? nullptr : FanSeasonsGround::For(&world, &registry, house, externalSeasonsPresented);
    const bool viewingBasement = LotGeometry::IsBasement(viewLevel);
    const bool buriedBasement = !viewingBasement && !lotThumbnail && LotTiles::HasBasement(lot);
    self->Hidden = [viewLevel, viewingBasement, buriedBasement](int level) {
        return EntityTransform::LevelHidden(level, viewLevel) || (LotGeometry::IsBasement(level) && !viewingBasement && !buriedBasement);
    };
    const auto& Hidden = self->Hidden;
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
                candidateStatic->Textures.size() < 8192 && candidateStatic->Exported && candidateStatic->StaticMeshCount &&
                candidateStatic->StaticMeshVertices
            ? candidateStatic
            : nullptr;
    if (cutawayDeltaOnly && (prevStatic == nullptr || prevStatic != retain->KeptState.get() || !prevStatic->Exported ||
                             prevStatic->WallMode != wallMode))
        return std::monostate{};
    // The last scene is taken over, not copied: what is kept of it is moved out, and the arrays built anew fill the
    // memory of the old ones. Only a scene nothing else holds can be; on the PS2 the client has read it and dropped it.
    std::shared_ptr<ExportedLotScene> last;
    if (!animating && !cutawayDeltaOnly && candidateStatic != nullptr) {
#ifdef _EE
        InMemorySessionAssets::PruneOldScenes(directory, revision);
#endif
        if (candidateStatic->Exported && candidateStatic->Exported.use_count() == 1)
            last = std::const_pointer_cast<ExportedLotScene>(std::move(candidateStatic->Exported));
        if (prevStatic == nullptr) {
            // Nothing of it is wanted but its memory.
            candidateStatic->Exported.reset();
            candidateStatic->StaticMeshVertices.reset();
            if (last) {
                last->Meshes = MeshList();
                last->Textures = {};
            }
        }
    }
    const std::shared_ptr<Kept> keptOwner = animating || cutawayDeltaOnly ? retain->KeptState : std::make_shared<Kept>();
    Kept& kept = *keptOwner;
    self->heights = animating ? kept.Heights : prevStatic != nullptr ? prevStatic->Heights : ReadHeights(lot);
    std::vector<float>& heights = self->heights;
    self->baseHeight = animating ? kept.BaseHeight : prevStatic != nullptr ? prevStatic->BaseHeight : heights[0];
    const float& baseHeight = self->baseHeight;
    self->foundation =
        animating ? kept.Foundation : prevStatic != nullptr ? prevStatic->Foundation : std::make_shared<LotFoundation>(LotFoundation::Read(lot));
    std::shared_ptr<LotFoundation>& foundation = self->foundation;
    if (viewingBasement || (foundation && !foundation->Any())) foundation = nullptr;
    std::shared_ptr<LotFoundation>& upperFoundation = self->upperFoundation;
    if (animating) {
        upperFoundation = kept.UpperFoundation;
    } else if (prevStatic != nullptr) {
        upperFoundation = prevStatic->UpperFoundation;
    } else {
        auto upper = UpperFoundation(foundation.get(), lot, world);
        upperFoundation = upper.SameAsGround ? foundation : upper.Value ? std::make_shared<LotFoundation>(std::move(*upper.Value)) : nullptr;
    }
    self->StoryFoundation = [self](int level) -> const LotFoundation* {
        return LotGeometry::IsBasement(level) ? nullptr : level >= 2 ? self->upperFoundation.get() : self->foundation.get();
    };
    const auto& StoryFoundation = self->StoryFoundation;
    const RoomMap* rooms = nullptr;
    {
        std::shared_ptr<RoomMap> roomMap;
        if (world.LotRoomMaps.TryGetValue(viewLevel, roomMap)) rooms = roomMap.get();
    }
    const LotCamera& camera = *self->camera;
    const auto stamp = LightingStamp(world);
    // A new lot (a wall or a floor was laid) or another turn of the camera builds the scene again, but an object's
    // sprites make the same pictures as before. Their files are still in the directory, so a texture the last scene
    // had is listed again as it was, with nothing read, decoded or written.
    const Kept* priorArt = !animating && !lotThumbnail && prevStatic == nullptr && candidateStatic != nullptr &&
                                   candidateStatic->CachedLightingHouse == house && candidateStatic->SpriteVariant == modifierVariant &&
                                   candidateStatic->SpriteModifier == spriteModifier
                               ? candidateStatic
                               : nullptr;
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
    self->Elevation = [self](float x, float y) { return ElevationAt(self->heights, self->baseHeight, x, y); };
    const auto& Elevation = self->Elevation;
    const auto& ClampedElevation = self->ClampedElevation;
    self->ClampedElevation = [self](float x, float y) {
        return self->Elevation(std::clamp(x, 1.f, std::max(1.f, static_cast<float>(self->lotSize) - 1.001f)),
                               std::clamp(y, 1.f, std::max(1.f, static_cast<float>(self->lotSize) - 1.001f)));
    };
        self->Lift = [self](float x, float y, int level) {
        const LotFoundation* story = self->StoryFoundation(level);
        return story != nullptr ? story->PointLift(x, y) : 0.f;
    };
    [[maybe_unused]] const auto Lift = [self](float x, float y, int level = 1) { return self->Lift(x, y, level); };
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
    self->AvatarElevation = [self](float x, float y, int level) { return self->ClampedElevation(x, y) + self->Lift(x, y, level); };
    const auto& AvatarElevation = self->AvatarElevation;
    self->WallMountExtra = [self](int flags2, int placement, int direction, float x, float y, int level) -> float {
        const LotFoundation* mounted = self->StoryFoundation(level);
        if (mounted == nullptr || (flags2 & 0xc000) == 0) return 0.f;
        return std::max(0.f, mounted->WallObjectLift(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)), direction, placement) -
                                 self->Lift(x, y, level));
    };
    const auto& WallMountExtra = self->WallMountExtra;
    Base::HashSet<int>& nonInteractiveIds = self->nonInteractiveIds;

    TerrainList terrain(lotSize);                            // animating: unused (the C# null)
    MeshVertexList meshVertices;                             // animating: unused
    if (prevStatic == nullptr && last) {
        terrain = std::move(last->Terrain);  // for its memory
        terrain.clear();
    }
    if (!animating && prevStatic != nullptr) {
        // The scene as last exported has the static geometry, moved by the kept shift: no second copy of it is kept.
        terrain = last ? std::move(last->Terrain) : prevStatic->Exported->Terrain;
        for (auto& vertex : terrain.Points()) {
            vertex.X -= prevStatic->ShiftX;
            vertex.Y -= prevStatic->ShiftY;
        }
        meshVertices = std::move(*prevStatic->StaticMeshVertices);
    }
    Base::HashSet<std::string> carried;  // the files of the textures taken over
    std::vector<Texture> ownTextures;
    if (!animating && prevStatic != nullptr) ownTextures = std::move(prevStatic->Textures);
    std::vector<Texture>& textures = animating ? kept.Textures : ownTextures;
    const int animationStart = animating ? static_cast<int>(textures.size()) : 0;
    FileMap files;
    MeshList meshes;
    SpriteList sprites;  // refilled in the blocks of the last scene's list
    if (last) {
        sprites = std::move(last->Sprites);
        sprites.clear();
    }
    Base::HashSet<std::string>& missingResources = self->missingResources;
    std::shared_ptr<const IffFile> floorArtwork;
    if (animating && kept.HasFloorArtwork) {
        floorArtwork = kept.FloorArtwork;
    } else if (prevStatic != nullptr && prevStatic->HasFloorArtwork) {
        floorArtwork = std::move(prevStatic->FloorArtwork);
        kept.FloorArtwork = floorArtwork;
        kept.HasFloorArtwork = true;
    } else if (priorArt != nullptr && priorArt->HasFloorArtwork) {
        // The game's own floors.iff, not the lot's: what has been read of it need not be read again.
        floorArtwork = priorArt->FloorArtwork;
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
    if (!animating && prevStatic != nullptr) ownFloorShadowTextures = std::move(prevStatic->FloorShadowTextures);
    FloorShadowTextureMap& floorShadowTextures = animating ? kept.FloorShadowTextures : ownFloorShadowTextures;
    SpriteTextureDict ownSpriteTextures;
    if (!animating && prevStatic != nullptr) ownSpriteTextures = std::move(prevStatic->SpriteTextures);
    SpriteTextureDict& spriteTextures = animating ? kept.SpriteTextures : ownSpriteTextures;
    SpeechTextureDict ownSpeechImageTextures;
    if (!animating && prevStatic != nullptr) ownSpeechImageTextures = std::move(prevStatic->SpeechImageTextures);
    SpeechTextureDict& speechImageTextures = animating ? kept.SpeechImageTextures : ownSpeechImageTextures;
    SpriteTextureDict ownSpriteDepthTextures;
    if (!animating && prevStatic != nullptr) ownSpriteDepthTextures = std::move(prevStatic->SpriteDepthTextures);
    SpriteTextureDict& spriteDepthTextures = animating ? kept.SpriteDepthTextures : ownSpriteDepthTextures;
    if (prevStatic != nullptr) {
        kept.ObjectSprites = std::move(prevStatic->ObjectSprites);
        kept.AvatarTextures = std::move(prevStatic->AvatarTextures);
    }

    // A texture of an earlier scene as one of this scene's, or nothing if its file has gone.
    const auto CarryTexture = [&](const Texture& texture) -> std::optional<int> {
        const std::string path = Base::Path::Combine(directory, texture.File);
        std::error_code error;
        if (!(InMemorySessionAssets::IsInMemoryPath(directory) ? InMemorySessionAssets::ContainsFile(path)
                                                               : std::filesystem::is_regular_file(path, error)))
            return std::nullopt;
        carried.Add(texture.File);
        textures.push_back(texture);
        return static_cast<int>(textures.size()) - 1;
    };
    const auto CarryIndex = [&](int index) -> std::optional<int> {
        if (index < 0 || index >= static_cast<int>(priorArt->Textures.size())) return std::nullopt;
        return CarryTexture(priorArt->Textures[static_cast<std::size_t>(index)]);
    };
    // Looks `key` up in one of the sprite texture dictionaries, then among the last scene's and the ones it retired.
    using RetiredDict = decltype(Kept::RetiredTextures);
    const auto FindSpriteTexture = [&](SpriteTextureDict& dictionary, SpriteTextureDict Kept::* prior, RetiredDict Kept::* retired,
                                       const SpriteKey& key, int& index) {
        if (dictionary.TryGetValue(key, index)) return true;
        if (priorArt == nullptr) return false;
        std::optional<int> taken;
        if (const int* old = (priorArt->*prior).Find(key)) taken = CarryIndex(*old);
        else if (const Texture* kept = (priorArt->*retired).Find(key)) taken = CarryTexture(*kept);
        if (!taken) return false;
        index = *taken;
        dictionary.Set(key, index);
        return true;
    };

    const auto FloorShadowTexture = [&](int shadowId, int attenuation, int zoom) -> std::optional<int> {
        // floors.iff stores pre-authored shadow SPR2s at 0x300..0x350 for IDs 0/16; other IDs modulate base diamond (z-1)*0x100.
        if (!floorArtwork || shadowId < 0 || shadowId > 255 || attenuation >= 0xf8 || zoom < 1 || zoom > 3) return std::nullopt;
        const std::tuple<int, int, int> key{shadowId, attenuation, zoom};
        {
            std::optional<int> cached;
            if (floorShadowTextures.TryGetValue(key, cached)) return cached;
            if (priorArt != nullptr && priorArt->FloorShadowTextures.TryGetValue(key, cached)) {
                if (cached) cached = CarryIndex(*cached);
                else {
                    floorShadowTextures.Set(key, cached);
                    return cached;
                }
                if (cached) {
                    floorShadowTextures.Set(key, cached);
                    return cached;
                }
            }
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
        const int texture = static_cast<int>(textures.size());
        textures.push_back(StoreArt(files, name, cachedPixels->Width, cachedPixels->Height, "rgba", std::make_shared<const std::vector<std::uint8_t>>(*cachedPixels->Bytes)));
        floorShadowTextures.Set(key, texture);
        return texture;
    };
    const auto FloorShadowAtFn = [&](std::optional<int> shadowId, int shadowBrightness, int roomLightByte, int zoom, float x, float y,
                                     float altitude = 0) -> std::optional<ZoomImage> {
        if (!shadowId || *shadowId < 0 || *shadowId > 255 || (zoom == 3 && !NearArt) || (zoom == 1 && !FarArt))
            return std::nullopt;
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
    std::optional<LotArray> ownViewWalls;
    if (!animating) ownViewWalls = ReadWalls(lot, viewLevel);
    std::optional<LotArray>& viewWallsForMask = animating ? kept.ViewLevelWalls : ownViewWalls;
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

    bool hasLiveObjects = false;
    for (XObject* walkItem : world.WalkOrder) {
        if (dynamic_cast<XPerson*>(walkItem) == nullptr) {
            hasLiveObjects = true;
            break;
        }
    }
    Base::HashSet<std::int16_t> ownWallObjectIds;
    Base::HashSet<std::int16_t>& wallObjectIds = animating ? kept.WallObjectIds : ownWallObjectIds;
    std::vector<SavedDoor> ownSavedDoors;
    std::vector<SavedDoor>& savedDoors = animating ? kept.SavedDoors : ownSavedDoors;
    std::optional<Mask> ownWallAdjacentTiles;
    if (!animating) ownWallAdjacentTiles = Mask(static_cast<std::size_t>(lotSize * lotSize));
    std::optional<Mask>& wallAdjacentTiles = animating ? kept.WallAdjacentTiles : ownWallAdjacentTiles;
    std::optional<LotArray>& viewLevelWalls = viewWallsForMask;
    std::optional<std::vector<std::tuple<int, int, int, int>>> ownCutawayWallPairs;
    if (!animating) ownCutawayWallPairs.emplace();
    std::optional<std::vector<std::tuple<int, int, int, int>>>& cutawayWallPairs = animating ? kept.CutawayWallPairs : ownCutawayWallPairs;
    std::optional<std::vector<std::pair<int, int>>> ownCutawayDiagonalTiles;
    if (!animating) ownCutawayDiagonalTiles.emplace();
    std::optional<std::vector<std::pair<int, int>>>& cutawayDiagonalTiles = animating ? kept.CutawayDiagonalTiles : ownCutawayDiagonalTiles;
    decltype(Kept::ObjectStyles) ownObjectStyles;
    decltype(Kept::ObjectStyles)& objectStyles = animating ? kept.ObjectStyles : ownObjectStyles;
    decltype(Kept::WallObjectKinds) ownWallObjectKinds;
    decltype(Kept::WallObjectKinds)& wallObjectKinds = animating ? kept.WallObjectKinds : ownWallObjectKinds;

    [[maybe_unused]] const auto MarkCutawaySensitiveNeighborhood = [&](int centerX, int centerY) {
        if (!wallAdjacentTiles) return;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                const int nx = centerX + dx;
                const int ny = centerY + dy;
                if (static_cast<std::uint32_t>(nx) < static_cast<std::uint32_t>(lotSize) && static_cast<std::uint32_t>(ny) < static_cast<std::uint32_t>(lotSize))
                    (*wallAdjacentTiles)[static_cast<std::size_t>(ny * lotSize + nx)] = true;
            }
    };

    int totalLotStories = 0;
    std::optional<Base::Dictionary<int, RoofGrid>> prebuiltRoofGrids;
    std::optional<LotRoofCoverage::Levels> prebuiltRoofCoverage;
    float thumbFootprintMinX = std::numeric_limits<float>::max();
    float thumbFootprintMaxX = std::numeric_limits<float>::lowest();
    float thumbFootprintMinY = std::numeric_limits<float>::max();
    float thumbFootprintMaxY = std::numeric_limits<float>::lowest();

    std::optional<WallTextures> exportedWallTextures;
    std::optional<decltype(Kept::WallJunctionTextures)> exportedWallJunctionTextures;
    std::optional<decltype(Kept::WallJunctionDepthTextures)> exportedWallJunctionDepthTextures;
    std::optional<decltype(Kept::WallDepthTextureIds)> exportedWallDepthTextures;
    std::optional<decltype(Kept::WallStripTextures)> exportedWallStripTextures;
    std::optional<decltype(Kept::WallSplitTextureIds)> exportedWallSplitTextures;
    std::optional<std::size_t> exportedStaticMeshCount;  // the meshes of no object, which come first
    int wallSpriteStart = 0;
    int wallSpriteEnd = 0;

    if (!animating) {
        const auto wallArtwork = FloorCatalog::TryOpenCoreIff(gameRoot, "walls.iff");
        const auto& dynamicWallFiles = DynamicWallEntries(gameRoot);
        const auto lotWallMap = ReadLotMaterialMap(lot, WalmType);
        std::map<std::uint16_t, std::shared_ptr<const Sprite>> wallSprites;
        std::map<std::pair<const IffFile*, int>, std::vector<PaletteColor>> wallPalettes;
        exportedWallTextures.emplace(prevStatic != nullptr ? std::move(prevStatic->WallTextureIds) : WallTextures{});
        exportedWallJunctionTextures.emplace(prevStatic != nullptr ? std::move(prevStatic->WallJunctionTextures) : decltype(Kept::WallJunctionTextures){});
        exportedWallJunctionDepthTextures.emplace(prevStatic != nullptr ? std::move(prevStatic->WallJunctionDepthTextures) : decltype(Kept::WallJunctionDepthTextures){});
        exportedWallDepthTextures.emplace(prevStatic != nullptr ? std::move(prevStatic->WallDepthTextureIds) : decltype(Kept::WallDepthTextureIds){});
        exportedWallStripTextures.emplace(prevStatic != nullptr ? std::move(prevStatic->WallStripTextures) : decltype(Kept::WallStripTextures){});
        exportedWallSplitTextures.emplace(prevStatic != nullptr ? std::move(prevStatic->WallSplitTextureIds) : decltype(Kept::WallSplitTextureIds){});
        auto& wallTextures = *exportedWallTextures;
        auto& wallJunctionTextures = *exportedWallJunctionTextures;
        auto& wallJunctionDepthTextures = *exportedWallJunctionDepthTextures;
        auto& wallDepthTextures = *exportedWallDepthTextures;
        auto& wallStripTextures = *exportedWallStripTextures;
        auto& wallSplitTextures = *exportedWallSplitTextures;

        [[maybe_unused]] const auto WallStrip = [&](int texture, int width, bool right) -> int {
            const std::tuple<int, int, bool> key{texture, width, right};
            {
                int cached;
                if (wallStripTextures.TryGetValue(key, cached)) return cached;
            }
            const Texture source = textures[static_cast<std::size_t>(texture)];
            width = std::min(width, source.Width);
            const int channels = source.Encoding == "depth8" ? 1 : 4;
            std::vector<std::uint8_t> bytes(static_cast<std::size_t>(width) * static_cast<std::size_t>(source.Height) * static_cast<std::size_t>(channels));
            const ByteArray sourceBytes = FullArt(source, ReadGeneratedOrStoredTextureBytes(files, directory, source.File));
            const int sourceX = right ? source.Width - width : 0;
            for (int row = 0; row < source.Height; row++)
                std::copy_n(sourceBytes->begin() + (row * source.Width + sourceX) * channels, width * channels,
                            bytes.begin() + row * width * channels);
            const std::string name = "cap-" + Base::Path::GetFileNameWithoutExtension(source.File) + "-" + (right ? "right" : "left") + "-" +
                                     std::to_string(width) + "." + source.Encoding;
            const int result = static_cast<int>(textures.size());
            textures.push_back(StoreArt(files, name, width, source.Height, source.Encoding, std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes))));
            wallStripTextures.Set(key, result);
            return result;
        };

        [[maybe_unused]] const auto ArchitectureDepthFn = [&](int configuration, int colorTexture) -> int {
            const Texture dimensions = textures[static_cast<std::size_t>(colorTexture)];
            return ResolveArchitectureDepthTexture(configuration, dimensions.Width, dimensions.Height, textures, files, wallDepthTextures);
        };
        const auto Colors = [&](const IffFile& sourceFile, const Sprite& sprite) -> const std::vector<PaletteColor>& {
            const int paletteId = WallPaletteId(sprite.PaletteId());
            const std::pair<const IffFile*, int> key{&sourceFile, paletteId};
            if (const auto found = wallPalettes.find(key); found != wallPalettes.end()) return found->second;
            const IffChunk* palette = sourceFile.Find(ResourceType::Palt, static_cast<std::uint16_t>(paletteId));
            if (palette == nullptr) {
                const auto all = sourceFile.OfType(ResourceType::Palt);
                if (!all.empty()) palette = all.front();
            }
            if (palette == nullptr) return wallPalettes[key] = {};
            return wallPalettes[key] = Palette::Read(sourceFile, *palette).Colors();
        };
        [[maybe_unused]] const auto JunctionTexture = [&](int zoom, int frame, bool loweredSheet = false) -> int {
            if (!wallArtwork) {
                missingResources.Add("GameData/walls.iff");
                return -1;
            }
            const std::tuple<int, int, bool> key{zoom, frame, loweredSheet};
            {
                int cached;
                if (wallJunctionTextures.TryGetValue(key, cached)) return cached;
            }
            const auto upperId = static_cast<std::uint16_t>(zoom == 0 ? 4096 : zoom == 2 ? 4098 : 4097);
            const auto loweredId = static_cast<std::uint16_t>(zoom == 0 ? 5120 : zoom == 2 ? 5122 : 5121);
            const IffChunk* chunk = loweredSheet ? wallArtwork->Find(ResourceType::Spr1, loweredId) : nullptr;
            const std::uint16_t artworkId = chunk != nullptr ? loweredId : upperId;
            if (chunk == nullptr) chunk = wallArtwork->Find(ResourceType::Spr1, upperId);
            if (chunk == nullptr) {
                missingResources.Add("wall-junction:" + std::to_string(artworkId));
                return -1;
            }
            std::shared_ptr<const Sprite> sprite;
            if (const auto found = wallSprites.find(chunk->Id); found != wallSprites.end()) {
                sprite = found->second;
            } else {
                sprite = std::make_shared<const Sprite>(Sprite::Read(*wallArtwork, *chunk));
                wallSprites[chunk->Id] = sprite;
            }
            if (frame < 0 || frame >= static_cast<int>(sprite->Frames().size())) {
                missingResources.Add("wall-junction:" + std::to_string(artworkId) + ":frame:" + std::to_string(frame));
                return -1;
            }
            const IndexedFrame& art = sprite->Frames()[static_cast<std::size_t>(frame)];
            const std::vector<PaletteColor>& colors = Colors(*wallArtwork, *sprite);
            if (colors.empty()) {
                missingResources.Add("wall-junction-palette:" + std::to_string(artworkId));
                return -1;
            }
            std::vector<std::uint8_t> bytes(static_cast<std::size_t>(art.Width) * static_cast<std::size_t>(art.Height) * 4);
            for (std::size_t pixel = 0; pixel < art.Indices.size(); pixel++) {
                if (!art.Opaque[pixel]) continue;
                const PaletteColor color = colors.at(art.Indices[pixel]);
                const std::size_t at = pixel * 4;
                bytes[at] = color.Red;
                bytes[at + 1] = color.Green;
                bytes[at + 2] = color.Blue;
                bytes[at + 3] = 255;
            }
            const std::string name = std::string("wall-junction-") + (loweredSheet ? "down-" : "") + std::to_string(zoom) + "-" + std::to_string(frame) + ".rgba";
            const int result = static_cast<int>(textures.size());
            textures.push_back(StoreArt(files, name, art.Width, art.Height, "rgba", std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes))));
            wallJunctionTextures.Set(key, result);
            return result;
        };
        [[maybe_unused]] const auto LoweredJunctionDepth = [&](int zoom, int frame, bool loweredSheet, int fallbackConfiguration, int colorTexture) -> int {
            if (!wallArtwork) return ArchitectureDepthFn(fallbackConfiguration, colorTexture);
            const std::tuple<int, int, bool> key{zoom, frame, loweredSheet};
            {
                int cached;
                if (wallJunctionDepthTextures.TryGetValue(key, cached)) return cached;
            }
            const auto maskId = static_cast<std::uint16_t>(zoom == 0 ? 6144 : zoom == 2 ? 6146 : 6145);
            const IffChunk* maskChunk = wallArtwork->Find(ResourceType::Spr1, maskId);
            if (maskChunk == nullptr) return ArchitectureDepthFn(fallbackConfiguration, colorTexture);
            std::shared_ptr<const Sprite> maskSprite;
            if (const auto found = wallSprites.find(maskChunk->Id); found != wallSprites.end()) {
                maskSprite = found->second;
            } else {
                maskSprite = std::make_shared<const Sprite>(Sprite::Read(*wallArtwork, *maskChunk));
                wallSprites[maskChunk->Id] = maskSprite;
            }
            if (frame < 0 || frame >= static_cast<int>(maskSprite->Frames().size())) return ArchitectureDepthFn(fallbackConfiguration, colorTexture);
            const auto upperId = static_cast<std::uint16_t>(zoom == 0 ? 4096 : zoom == 2 ? 4098 : 4097);
            const auto loweredId = static_cast<std::uint16_t>(zoom == 0 ? 5120 : zoom == 2 ? 5122 : 5121);
            const IffChunk* artChunk = loweredSheet ? wallArtwork->Find(ResourceType::Spr1, loweredId) : nullptr;
            if (artChunk == nullptr) artChunk = wallArtwork->Find(ResourceType::Spr1, upperId);
            if (artChunk == nullptr) return ArchitectureDepthFn(fallbackConfiguration, colorTexture);
            std::shared_ptr<const Sprite> artSprite;
            if (const auto found = wallSprites.find(artChunk->Id); found != wallSprites.end()) {
                artSprite = found->second;
            } else {
                artSprite = std::make_shared<const Sprite>(Sprite::Read(*wallArtwork, *artChunk));
                wallSprites[artChunk->Id] = artSprite;
            }
            const Texture colorDimensions = textures[static_cast<std::size_t>(colorTexture)];
            const IndexedFrame& maskFrame = maskSprite->Frames()[static_cast<std::size_t>(frame)];
            if (frame >= static_cast<int>(artSprite->Frames().size()) || maskFrame.Width != colorDimensions.Width ||
                maskFrame.Height != colorDimensions.Height)
                return ArchitectureDepthFn(fallbackConfiguration, colorTexture);
            const ByteArray depths = ResolveLoweredJunctionDepthBytes(*wallArtwork, zoom, frame, loweredSheet,
                                                                      artSprite->Frames()[static_cast<std::size_t>(frame)], maskFrame);
            const std::string name = std::string("wall-junction-depth-") + (loweredSheet ? "down-" : "") + std::to_string(zoom) + "-" + std::to_string(frame) + ".depth8";
            const int result = static_cast<int>(textures.size());
            textures.push_back(StoreArt(files, name, colorDimensions.Width, colorDimensions.Height, "depth8", depths));
            wallJunctionDepthTextures.Set(key, result);
            return result;
        };
        if (prevStatic != nullptr) {
            exportedStaticMeshCount = *prevStatic->StaticMeshCount;
            const float x = prevStatic->ShiftX, y = prevStatic->ShiftY;
            const std::size_t first = meshes.size();
            const auto count = static_cast<std::ptrdiff_t>(*exportedStaticMeshCount);
            if (last) {
                if (meshes.empty()) {
                    meshes = std::move(last->Meshes);
                    meshes.erase(meshes.begin() + count, meshes.end());
                } else {
                    meshes.insert(meshes.end(), std::make_move_iterator(last->Meshes.begin()),
                                  std::make_move_iterator(last->Meshes.begin() + count));
                }
            } else {
                const auto& stored = prevStatic->Exported->Meshes;
                meshes.insert(meshes.end(), stored.begin(), stored.begin() + count);
            }
            for (std::size_t i = first; i < meshes.size(); i++) {
                for (auto& vertex : meshes[i].Vertices) {
                    vertex.X -= x;
                    vertex.Y -= y;
                }
                for (auto* shadow : {&meshes[i].FloorShadow, &meshes[i].FloorShadowNear, &meshes[i].FloorShadowFar})
                    if (*shadow) {
                        (*shadow)->X -= x;
                        (*shadow)->Y -= y;
                    }
            }
        } else {
            const auto grass = ReadGrass(lot);
            const auto& dynamicFloorFiles = DynamicFloorEntries(gameRoot);
            const auto lotFloorMap = ReadLotMaterialMap(lot, FlrmType);
            Base::Dictionary<std::tuple<std::uint16_t, int>, int, TupleHash> floorTextures;
            Base::Dictionary<std::tuple<std::uint16_t, int, int>, int, TupleHash> waterTextures;
            const int terrainType = TerrainType(house);
            constexpr float sunLatitude = 0.31415927f;
            constexpr float Pi = 3.14159265358979323846f;
            const float sunLongitude = (camera.Orientation() & 3) == 0 ? Pi * 0.25f : (camera.Orientation() & 3) == 2 ? Pi * 0.75f : Pi * 1.25f;
            const float sunZ = std::cos(sunLatitude);
            const float sunX = std::sin(sunLongitude) * std::sin(sunLatitude);
            const float sunY = -std::cos(sunLongitude) * std::sin(sunLatitude);
            const auto SlopeDotSq = [&](int dx, int dy) {
                dx = std::clamp(dx, -5, 5);
                dy = std::clamp(dy, -5, 5);
                const float dot = (2.82842712f * sunZ + static_cast<float>(dx) * sunX + static_cast<float>(dy) * sunY) /
                                  std::sqrt(8.f + static_cast<float>(dx * dx) + static_cast<float>(dy * dy));
                return dot * dot;
            };
            const auto RawHeightInner = [&](int tx, int ty) {
                return static_cast<int>(std::nearbyint(
                    HeightAt(std::clamp(tx, 1, std::max(1, lotSize - 1)), std::clamp(ty, 1, std::max(1, lotSize - 1))) / 10.f));
            };
            const auto RawHeightStep = [&](int tx, int ty) -> int {
                if (terrainType == 7 || lotSize <= 2) return static_cast<int>(std::nearbyint(HeightAt(tx, ty) / 10.f));
                const int cx = tx < 1 ? 2 * RawHeightInner(1, ty) - RawHeightInner(std::min(2, lotSize - 1), ty)
                                      : (tx > lotSize - 1 ? 2 * RawHeightInner(lotSize - 1, ty) - RawHeightInner(std::max(1, lotSize - 2), ty)
                                                          : RawHeightInner(tx, ty));
                if (ty < 1) return cx + (RawHeightInner(tx, 1) - RawHeightInner(tx, std::min(2, lotSize - 1)));
                if (ty > lotSize - 1) return cx + (RawHeightInner(tx, lotSize - 1) - RawHeightInner(tx, std::max(1, lotSize - 2)));
                return cx;
            };
            const auto TileTri0 = [&](int tx, int ty) {
                const int h00 = RawHeightStep(tx, ty);
                const int h01 = RawHeightStep(tx, ty + 1);
                const int h10 = RawHeightStep(tx + 1, ty);
                return SlopeDotSq(h00 - h10, h01 - h00);
            };
            const auto TileTri1 = [&](int tx, int ty) {
                const int h01 = RawHeightStep(tx, ty + 1);
                const int h11 = RawHeightStep(tx + 1, ty + 1);
                const int h10 = RawHeightStep(tx + 1, ty);
                return SlopeDotSq(h01 - h11, h10 - h11);
            };
            const auto GrassCell = [&](int tx, int ty) -> int {
                return grass[static_cast<std::size_t>(std::clamp(tx, 1, lotSize - 1) * Size + std::clamp(ty, 1, lotSize - 1))];
            };
            const auto terrainPoint = [&](float x, float y) -> TerrainVertex {
                const int cellX = std::clamp(static_cast<int>(x), 1, lotSize - 1);
                const int cellY = std::clamp(static_cast<int>(y), 1, lotSize - 1);
                // Cloud lots (terrainType 7) force the outer 2-tile border to sky blue.
                const std::uint8_t grassState =
                    terrainType == 7 && (x <= 2 || y <= 2 || x >= static_cast<float>(lotSize - 2) || y >= static_cast<float>(lotSize - 2))
                        ? std::uint8_t{255}
                        : static_cast<std::uint8_t>((GrassCell(cellX, cellY) + GrassCell(cellX - 1, cellY) + GrassCell(cellX - 1, cellY - 1) +
                                                     GrassCell(cellX, cellY - 1)) / 4);
                const float blend = static_cast<float>(grassState) / 255.f;
                const TerrainColor light = TerrainColors::LightGreen[static_cast<std::size_t>(terrainType)];
                const TerrainColor lightBrown = TerrainColors::LightBrown[static_cast<std::size_t>(terrainType)];
                TerrainColor lightColor = TerrainColor::Lerp(light, lightBrown, blend);
                const TerrainColor darkGreen = TerrainColors::DarkGreen[static_cast<std::size_t>(terrainType)];
                const TerrainColor darkBrown = TerrainColors::DarkBrown[static_cast<std::size_t>(terrainType)];
                TerrainColor darkColor = TerrainColor::Lerp(darkGreen, darkBrown, blend);
                if (fanGround && terrainType != 7) std::tie(lightColor, darkColor) = fanGround->Colors(blend, static_cast<int>(x), static_cast<int>(y));
                const float avgDotSq = (TileTri0(cellX - 1, cellY - 1) + TileTri1(cellX - 1, cellY - 1) + TileTri0(cellX, cellY - 1) +
                                        TileTri1(cellX - 1, cellY) + TileTri0(cellX, cellY) + TileTri1(cellX, cellY)) / 6.f;
                std::uint32_t hash = static_cast<std::uint32_t>(cellX * 0x40de9 + cellY * 0x10dcd) ^ 0x40de9u;
                hash ^= hash >> 16;
                hash *= 0x7feb352du;
                hash ^= hash >> 15;
                int jitter = static_cast<int>(std::min(hash % 3u, (hash >> 8) % 3u));
                if ((hash & 0x10000u) != 0) jitter = -jitter;
                const int vertexShade = std::clamp(static_cast<int>((1.f - avgDotSq) * 127.f) + jitter, 0, 127);
                lightColor = TerrainColor::Lerp(lightColor, darkColor, static_cast<float>(vertexShade) / 128.f);
                if (viewingBasement) {
                    const auto soil = camera.Project(x, y, Elevation(x, y));
                    const float soilShade = 0.82f + static_cast<float>(vertexShade) / 127.f * 0.18f;
                    const auto dirt = [soilShade](int c) { return static_cast<std::uint8_t>(static_cast<float>(c) * soilShade); };
                    return TerrainVertex{soil.X, soil.Y, dirt(62), dirt(48), dirt(38), dirt(44), dirt(33), dirt(26), 255};
                }
                const auto point = camera.Project(x, y, Elevation(x, y));
                const auto byte = [](auto c) { return static_cast<std::uint8_t>(c); };
                return TerrainVertex{point.X, point.Y, byte(lightColor.R), byte(lightColor.G), byte(lightColor.B),
                                     byte(darkColor.R), byte(darkColor.G), byte(darkColor.B), byte(grassState)};
            };
            Lap("terrain");
            // Studio Town lots (except 86 on the green park) sit over unpainted grey/pink slabs on the base map.
            const bool keepAllThumbnailTerrain = (house >= 81 && house <= 89 && house != 86) || house == 99;
            // At once: doubling it asked for one and a half times its final size.
            for (int y = 0; y < lotSize; y++)
                for (int x = 0; x < lotSize; x++) {
                    if (!IsInThumbnailLot(x, y)) continue;
                    TerrainVertex top = terrainPoint(static_cast<float>(x), static_cast<float>(y));
                    if (stairwells && stairwells->Contains({x, y})) {
                        for (int corner = 0; corner < 6; corner++) terrain.push_back(top);
                        continue;
                    }
                    TerrainVertex right = terrainPoint(static_cast<float>(x + 1), static_cast<float>(y));
                    TerrainVertex bottom = terrainPoint(static_cast<float>(x + 1), static_cast<float>(y + 1));
                    TerrainVertex left = terrainPoint(static_cast<float>(x), static_cast<float>(y + 1));
                    if (foundation && foundation->IsWholeFoundation(x, y)) {
                        const float raisedTerrain = TileTop(x, y);
                        if (raisedTerrain > 0) {
                            top.Y = top.Y - raisedTerrain;
                            right.Y = right.Y - raisedTerrain;
                            bottom.Y = bottom.Y - raisedTerrain;
                            left.Y = left.Y - raisedTerrain;
                        }
                    }
                    if (lotThumbnail) {
                        const float cMinX = std::min(std::min(top.X, right.X), std::min(bottom.X, left.X));
                        const float cMaxX = std::max(std::max(top.X, right.X), std::max(bottom.X, left.X));
                        const float cMinY = std::min(std::min(top.Y, right.Y), std::min(bottom.Y, left.Y));
                        const float cMaxY = std::max(std::max(top.Y, right.Y), std::max(bottom.Y, left.Y));
                        if (cMinX < thumbFootprintMinX) thumbFootprintMinX = cMinX;
                        if (cMaxX > thumbFootprintMaxX) thumbFootprintMaxX = cMaxX;
                        if (cMinY < thumbFootprintMinY) thumbFootprintMinY = cMinY;
                        if (cMaxY > thumbFootprintMaxY) thumbFootprintMaxY = cMaxY;
                        if (!keepAllThumbnailTerrain) continue;
                    }
                    terrain.Append({top, right, bottom, bottom, left, top});
                }

            // Keep lower-story floors visible through upper-story cutouts and for object depth.
            Lap("preFloors");
            // FloorTexture and WaterTexture are local functions the C# declares after the floor loop that calls them; a C++
            // lambda must exist first, so they are defined here (they have no effects until called).
            const auto FloorTexture = [&](std::uint16_t pattern, int zoom = 1) -> int {
                const std::tuple<std::uint16_t, int> key{pattern, zoom};
                {
                    int cached;
                    if (floorTextures.TryGetValue(key, cached)) return cached;
                }
                std::shared_ptr<const IffFile> art = floorArtwork;
                auto spriteId = static_cast<std::uint16_t>(pattern + zoom * 256);
                if (pattern >= 256) {
                    std::shared_ptr<const IffFile> dynamicFloorArt;
                    std::string lotFloorFile;
                    std::shared_ptr<const IffFile> mappedFloor;
                    DynamicMaterialEntry dynamicFloorEntry;
                    if (lotFloorMap.TryGetValue(pattern, lotFloorFile) && FloorCatalog::TryOpenFloorIffByName(gameRoot, lotFloorFile, mappedFloor)) {
                        dynamicFloorArt = mappedFloor;
                    } else if (dynamicFloorFiles.TryGetValue(pattern, dynamicFloorEntry)) {
                        try {
                            dynamicFloorArt = dynamicFloorEntry.Open();
                        } catch (...) {
                            dynamicFloorArt = nullptr;
                        }
                    }
                    if (!dynamicFloorArt) {
                        if (zoom == 1) missingResources.Add("floor:" + std::to_string(pattern) + ":resource");
                        return -1;
                    }
                    art = dynamicFloorArt;
                    spriteId = static_cast<std::uint16_t>(1 + zoom * 256);
                }
                if (!art) {
                    if (zoom == 1) missingResources.Add("GameData/floors.iff");
                    return -1;
                }
                const IffChunk* chunk = art->Find(ResourceType::Spr2, spriteId);
                if (chunk == nullptr) {
                    if (zoom == 1) missingResources.Add("floor:" + std::to_string(pattern));
                    return -1;
                }
                const std::string name = zoom == 1 ? "floor-" + std::to_string(pattern) + ".rgba"
                                                   : "floor-" + std::to_string(pattern) + "-z" + std::to_string(zoom) + ".rgba";
                const bool road = pattern == 10 || pattern == 11;
                if (HalfArt && zoom == 2) {
                    if (auto made = ArtPictures::Find(gameRoot, ArtPictures::Name('f', art->Source(), spriteId), road)) {
                        const int result = static_cast<int>(textures.size());
                        textures.push_back(Texture{name, made->Width, made->Height, "rgba", true, true});
                        files.Set(name, std::move(made->Gs));
                        floorTextures.Add(key, result);
                        return result;
                    }
                }
                const DepthSprite sprite = DepthSprite::Read(*art, *chunk);
                if (sprite.Frames().empty()) {
                    if (zoom == 1) missingResources.Add("floor:" + std::to_string(pattern) + ":frame:0");
                    return -1;
                }
                const DepthFrame& frame = sprite.Frames()[0];
                if (frame.Width <= 0 || frame.Height <= 0 || static_cast<int>(frame.Indices.size()) != frame.Width * frame.Height ||
                    frame.Alpha.size() != frame.Indices.size()) {
                    if (zoom == 1) missingResources.Add("floor:" + std::to_string(pattern) + ":frame:0");
                    return -1;
                }
                const int paletteId = sprite.PaletteId();
                const auto colors = PaletteFor(*art, paletteId);
                if (!colors) {
                    if (zoom == 1) missingResources.Add("floor-palette:" + std::to_string(pattern));
                    return -1;
                }
                std::vector<std::uint8_t> bytes = ComposeFloor(frame, *colors, road);
                if (bytes.empty()) {
                    if (zoom == 1) missingResources.Add("floor-palette:" + std::to_string(pattern));
                    return -1;
                }
                const int result = static_cast<int>(textures.size());
                textures.push_back(StoreArt(files, name, frame.Width, frame.Height, "rgba", std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes))));
                floorTextures.Add(key, result);
                return result;
            };

            const auto WaterTexture = [&](std::uint16_t pattern, int variant, int cornerMask, int zoom = 1) -> int {
                const auto mediumSprite = static_cast<std::uint16_t>((pattern == 65535 ? 0x410 : 0x800) + variant);
                const std::tuple<std::uint16_t, int, int> key{mediumSprite, cornerMask, zoom};
                {
                    int cached;
                    if (waterTextures.TryGetValue(key, cached)) return cached;
                }
                const std::shared_ptr<const IffFile> art = floorArtwork;
                if (!art) {
                    if (zoom == 1) missingResources.Add("GameData/floors.iff");
                    return -1;
                }
                const auto spriteId = pattern == 65535 ? static_cast<std::uint16_t>(0x400 + zoom * 0x10 + variant)
                                                       : static_cast<std::uint16_t>(0x800 + variant);
                const int frameIndex = pattern == 65535 ? 0 : 2 - zoom;

                struct WaterSprite {
                    int Width, Height, OffsetX, OffsetY;
                    std::vector<std::uint8_t> Rgba;
                };
                const auto ReadWaterSprite = [&](std::uint16_t id, int frameIdx) -> std::optional<WaterSprite> {
                    if (const IffChunk* spr2Chunk = art->Find(ResourceType::Spr2, id)) {
                        const DepthSprite spr2 = DepthSprite::Read(*art, *spr2Chunk);
                        if (frameIdx < 0 || frameIdx >= static_cast<int>(spr2.Frames().size())) return std::nullopt;
                        const DepthFrame& f = spr2.Frames()[static_cast<std::size_t>(frameIdx)];
                        if (f.Width <= 0 || f.Height <= 0 || static_cast<int>(f.Indices.size()) != f.Width * f.Height || f.Alpha.size() != f.Indices.size())
                            return std::nullopt;
                        const auto colors = PaletteFor(*art, spr2.PaletteId());
                        if (!colors) return std::nullopt;
                        std::vector<std::uint8_t> rgba(static_cast<std::size_t>(f.Width) * static_cast<std::size_t>(f.Height) * 4);
                        for (std::size_t p = 0; p < f.Indices.size(); p++) {
                            if (f.Alpha[p] == 0 || f.Indices[p] == f.TransparentIndex || f.Indices[p] >= colors->size()) continue;
                            const PaletteColor c = (*colors)[f.Indices[p]];
                            const std::size_t at = p * 4;
                            rgba[at] = c.Red;
                            rgba[at + 1] = c.Green;
                            rgba[at + 2] = c.Blue;
                            rgba[at + 3] = static_cast<std::uint8_t>(std::clamp((f.Alpha[p] * 255 + 15) / 31, 0, 255));
                        }
                        return WaterSprite{f.Width, f.Height, f.X, f.Y, std::move(rgba)};
                    }
                    if (const IffChunk* spr1Chunk = art->Find(ResourceType::Spr1, id)) {
                        const Sprite spr1 = Sprite::Read(*art, *spr1Chunk);
                        if (frameIdx < 0 || frameIdx >= static_cast<int>(spr1.Frames().size())) return std::nullopt;
                        const IndexedFrame& f = spr1.Frames()[static_cast<std::size_t>(frameIdx)];
                        if (f.Width <= 0 || f.Height <= 0 || static_cast<int>(f.Indices.size()) != f.Width * f.Height || f.Opaque.size() != f.Indices.size())
                            return std::nullopt;
                        const auto colors = PaletteFor(*art, spr1.PaletteId());
                        if (!colors) return std::nullopt;
                        std::vector<std::uint8_t> rgba(static_cast<std::size_t>(f.Width) * static_cast<std::size_t>(f.Height) * 4);
                        for (std::size_t p = 0; p < f.Indices.size(); p++) {
                            if (!f.Opaque[p] || f.Indices[p] >= colors->size()) continue;
                            const PaletteColor c = (*colors)[f.Indices[p]];
                            const std::size_t at = p * 4;
                            rgba[at] = c.Red;
                            rgba[at + 1] = c.Green;
                            rgba[at + 2] = c.Blue;
                            rgba[at + 3] = 255;
                        }
                        return WaterSprite{f.Width, f.Height, f.BoundsLeft, f.BoundsTop, std::move(rgba)};
                    }
                    return std::nullopt;
                };

                const auto baseArt = ReadWaterSprite(spriteId, frameIndex);
                if (!baseArt) {
                    if (zoom == 1) missingResources.Add("water:" + std::to_string(spriteId) + ":frame:" + std::to_string(frameIndex));
                    return -1;
                }
                const WaterSprite& loaded = *baseArt;
                std::vector<std::uint8_t> bytes = loaded.Rgba;
                if (pattern == 65534) {
                    const auto SmoothStepPond = [](float e0, float e1, float v) {
                        const float t = std::clamp((v - e0) / (e1 - e0), 0.f, 1.f);
                        return t * t * (3.f - 2.f * t);
                    };
                    for (int p = 0; p < loaded.Width * loaded.Height; p++) {
                        const auto at = static_cast<std::size_t>(p) * 4;
                        const std::uint8_t a = bytes[at + 3];
                        if (a == 0) continue;
                        const float r = bytes[at];
                        const float g = bytes[at + 1];
                        const float b = bytes[at + 2];
                        if (b >= r - 2.f) continue;
                        const float waterLike = 1.f - SmoothStepPond(16.f, 26.f, g - b);
                        const float warmLand = SmoothStepPond(4.f, 16.f, r - b);
                        const float grassFrac = (1.f - waterLike) * warmLand * SmoothStepPond(-6.f, 22.f, g - r);
                        if (grassFrac <= 0.005f) continue;
                        const float pondAlpha = (1.f - grassFrac) * (static_cast<float>(a) / 255.f);
                        const int newA = static_cast<int>(std::nearbyint(pondAlpha * 255.f));
                        if (newA < 4) {
                            bytes[at] = 0;
                            bytes[at + 1] = 0;
                            bytes[at + 2] = 0;
                            bytes[at + 3] = 0;
                            continue;
                        }
                        const float keep = std::max(0.14f, 1.f - grassFrac);
                        const float sr = std::clamp((r - 68.f * grassFrac) / keep, 96.f, 172.f);
                        float sg = std::clamp((g - 102.f * grassFrac) / keep, 82.f, 150.f);
                        const float sb = std::clamp((b - 42.f * grassFrac) / keep, 48.f, 96.f);
                        if (sg > sr - 4.f) sg = sr - 4.f;
                        bytes[at] = static_cast<std::uint8_t>(std::nearbyint(sr));
                        bytes[at + 1] = static_cast<std::uint8_t>(std::nearbyint(sg));
                        bytes[at + 2] = static_cast<std::uint8_t>(std::nearbyint(sb));
                        bytes[at + 3] = static_cast<std::uint8_t>(std::min(255, newA));
                    }
                }
                if (pattern == 65535 && cornerMask != 0) {
                    for (int cornerIndex = 0; cornerIndex < 4; cornerIndex++) {
                        if ((cornerMask & (1 << cornerIndex)) == 0) continue;
                        const auto cornerSpriteId = static_cast<std::uint16_t>(0x430 + zoom * 4 + cornerIndex);
                        const auto cornerArt = ReadWaterSprite(cornerSpriteId, 0);
                        if (!cornerArt) continue;
                        const int dx = cornerArt->OffsetX - loaded.OffsetX;
                        const int dy = cornerArt->OffsetY - loaded.OffsetY;
                        for (int cy = 0; cy < cornerArt->Height; cy++)
                            for (int cx = 0; cx < cornerArt->Width; cx++) {
                                const auto srcAt = static_cast<std::size_t>((cy * cornerArt->Width + cx) * 4);
                                const int alpha = cornerArt->Rgba[srcAt + 3];
                                if (alpha == 0) continue;
                                const int bx = cx + dx;
                                const int by = cy + dy;
                                if (bx < 0 || bx >= loaded.Width || by < 0 || by >= loaded.Height) continue;
                                const auto dstAt = static_cast<std::size_t>((by * loaded.Width + bx) * 4);
                                bytes[dstAt] = static_cast<std::uint8_t>((cornerArt->Rgba[srcAt] * alpha + bytes[dstAt] * (255 - alpha) + 127) / 255);
                                bytes[dstAt + 1] = static_cast<std::uint8_t>((cornerArt->Rgba[srcAt + 1] * alpha + bytes[dstAt + 1] * (255 - alpha) + 127) / 255);
                                bytes[dstAt + 2] = static_cast<std::uint8_t>((cornerArt->Rgba[srcAt + 2] * alpha + bytes[dstAt + 2] * (255 - alpha) + 127) / 255);
                                bytes[dstAt + 3] = static_cast<std::uint8_t>(std::max<int>(bytes[dstAt + 3], alpha));
                            }
                    }
                }
                const auto IsOutsideDiamond = [&](int px, int py) {
                    const double hw = loaded.Width * 0.5;
                    const double hh = loaded.Height * 0.5;
                    return std::fabs(px + 0.5 - hw) / hw + std::fabs(py + 0.5 - hh) / hh > 1.0;
                };
                const auto IsAtDiamondBoundary = [&](int px, int py) {
                    const double hw = loaded.Width * 0.5;
                    const double hh = loaded.Height * 0.5;
                    return std::fabs(px + 0.5 - hw) / hw + std::fabs(py + 0.5 - hh) / hh > 0.94;
                };
                int firstOpaqueRow = -1;
                int lastOpaqueRow = -1;
                for (int py = 0; py < loaded.Height; py++) {
                    const int rowStart = py * loaded.Width;
                    int firstX = -1;
                    int lastX = -1;
                    for (int px = 0; px < loaded.Width; px++) {
                        if (bytes[static_cast<std::size_t>((rowStart + px) * 4 + 3)] == 0) continue;
                        if (firstX < 0) firstX = px;
                        lastX = px;
                    }
                    if (firstX < 0) continue;
                    if (firstOpaqueRow < 0) firstOpaqueRow = py;
                    lastOpaqueRow = py;
                    if (IsAtDiamondBoundary(firstX - 1, py)) {
                        const auto leftAt = static_cast<std::size_t>((rowStart + firstX) * 4);
                        const std::uint8_t leftA = bytes[leftAt + 3];
                        for (int px = 0; px < firstX; px++) {
                            if (!IsOutsideDiamond(px, py)) continue;
                            const auto dst = static_cast<std::size_t>((rowStart + px) * 4);
                            bytes[dst] = bytes[leftAt];
                            bytes[dst + 1] = bytes[leftAt + 1];
                            bytes[dst + 2] = bytes[leftAt + 2];
                            bytes[dst + 3] = leftA;
                        }
                    }
                    if (IsAtDiamondBoundary(lastX + 1, py)) {
                        const auto rightAt = static_cast<std::size_t>((rowStart + lastX) * 4);
                        const std::uint8_t rightA = bytes[rightAt + 3];
                        for (int px = lastX + 1; px < loaded.Width; px++) {
                            if (!IsOutsideDiamond(px, py)) continue;
                            const auto dst = static_cast<std::size_t>((rowStart + px) * 4);
                            bytes[dst] = bytes[rightAt];
                            bytes[dst + 1] = bytes[rightAt + 1];
                            bytes[dst + 2] = bytes[rightAt + 2];
                            bytes[dst + 3] = rightA;
                        }
                    }
                }
                if (firstOpaqueRow > 0)
                    for (int py = 0; py < firstOpaqueRow; py++)
                        for (int px = 0; px < loaded.Width; px++) {
                            if (!IsOutsideDiamond(px, py)) continue;
                            const auto src = static_cast<std::size_t>((firstOpaqueRow * loaded.Width + px) * 4);
                            if (bytes[src + 3] == 0) continue;
                            const auto dst = static_cast<std::size_t>((py * loaded.Width + px) * 4);
                            bytes[dst] = bytes[src];
                            bytes[dst + 1] = bytes[src + 1];
                            bytes[dst + 2] = bytes[src + 2];
                            bytes[dst + 3] = bytes[src + 3];
                        }
                if (lastOpaqueRow >= 0 && lastOpaqueRow < loaded.Height - 1)
                    for (int py = lastOpaqueRow + 1; py < loaded.Height; py++)
                        for (int px = 0; px < loaded.Width; px++) {
                            if (!IsOutsideDiamond(px, py)) continue;
                            const auto src = static_cast<std::size_t>((lastOpaqueRow * loaded.Width + px) * 4);
                            if (bytes[src + 3] == 0) continue;
                            const auto dst = static_cast<std::size_t>((py * loaded.Width + px) * 4);
                            bytes[dst] = bytes[src];
                            bytes[dst + 1] = bytes[src + 1];
                            bytes[dst + 2] = bytes[src + 2];
                            bytes[dst + 3] = bytes[src + 3];
                        }
                char hex[16];
                std::snprintf(hex, sizeof hex, "%04x", mediumSprite);
                char maskHex[16];
                std::snprintf(maskHex, sizeof maskHex, "%x", cornerMask);
                const std::string suffix = cornerMask == 0 ? "" : std::string("-c") + maskHex;
                const std::string waterName = zoom == 1 ? std::string("water-") + hex + suffix + ".rgba"
                                                        : std::string("water-") + hex + suffix + "-z" + std::to_string(zoom) + ".rgba";
                const int waterResult = static_cast<int>(textures.size());
                textures.push_back(StoreArt(files, waterName, loaded.Width, loaded.Height, "rgba", std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes))));
                waterTextures.Add(key, waterResult);
                return waterResult;
            };
            for (const int floorLevel : EntityTransform::DrawnLevels(viewLevel, buriedBasement)) {
                const std::vector<std::uint16_t> floors = ReadFloors(lot, floorLevel);
                const std::optional<LotArray> floorWalls = ReadWalls(lot, floorLevel);
                std::shared_ptr<RoomMap> floorRooms;
                world.LotRoomMaps.TryGetValue(floorLevel, floorRooms);
                const float levelOffset = EntityTransform::StoryBase(floorLevel) * 40;
                const auto Corner = [&](float cornerX, float cornerY, float u, float v, std::uint16_t pattern, float lift) -> Vertex {
                    const float elevation = Elevation(cornerX, cornerY) + levelOffset + lift;
                    const auto point = camera.Project(cornerX, cornerY, elevation);
                    const float depth = floorLevel == 1 && pattern != 65535 && lift == 0
                                            ? 1.f
                                            : camera.Depth(cornerX, cornerY, elevation / 40) + (pattern < 65534 ? SceneDepth::FloorBias : 0.f);
                    Base::Vector2 rotatedUv = camera.TexturePoint(u, v);
                    if (pattern >= 9 && pattern <= 11) {
                        rotatedUv = camera.Orientation() % 2 == 0 ? Base::Vector2{u, v} : Base::Vector2{1 - v, 1 - u};
                    } else if (pattern >= 65534) {
                        switch (camera.Orientation()) {
                            case 0: rotatedUv = {u, v}; break;
                            case 1: rotatedUv = {1 - v, u}; break;
                            case 2: rotatedUv = {1 - u, 1 - v}; break;
                            default: rotatedUv = {v, 1 - u}; break;
                        }
                    }
                    return Vertex{point.X, point.Y - (floorLevel != 1 ? 0.5f : 0.f), depth, rotatedUv.X, rotatedUv.Y, 0, 1, 0};
                };
                struct FloorCorner {
                    int Dx, Dy;
                    float U, V;
                };
                const auto EmitFloor = [&](int tileX, int tileY, std::uint16_t pattern, int half, const std::vector<FloorCorner>& corners,
                                           std::optional<int> room) {
                    if (!HasFloorArtwork(pattern)) return;
                    if (floorLevel == 1 && foundation && foundation->IsSteps(tileX, tileY)) return;
                    int texture;
                    int nearTexture;
                    int farTexture;
                    std::optional<WaterSurface> water;
                    if (pattern == 65534 || pattern == 65535) {
                        static const std::array<std::pair<int, int>, 8> neighbourOffsets{
                            {{0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}}};
                        int adjacency = 0;
                        for (std::size_t i = 0; i < neighbourOffsets.size(); i++) {
                            const auto offset = camera.SourceVector(static_cast<float>(neighbourOffsets[i].first), static_cast<float>(neighbourOffsets[i].second));
                            int nx = tileX + static_cast<int>(std::nearbyint(offset.X));
                            int ny = tileY + static_cast<int>(std::nearbyint(offset.Y));
                            if (pattern == 65534 && lotSize > 2) {
                                nx = std::clamp(nx, 1, lotSize - 2);
                                ny = std::clamp(ny, 1, lotSize - 2);
                            }
                            if (nx >= 0 && nx < Size && ny >= 0 && ny < Size && floors[static_cast<std::size_t>(nx * Size + ny)] == pattern)
                                adjacency |= 1 << i;
                        }
                        const int variant = ((adjacency & 1) != 0 ? 1 : 0) | ((adjacency & 64) != 0 ? 2 : 0) | ((adjacency & 16) != 0 ? 4 : 0) |
                                            ((adjacency & 4) != 0 ? 8 : 0);
                        const auto sprite = static_cast<std::uint16_t>((pattern == 65535 ? 0x410 : 0x800) + variant);
                        std::vector<std::uint16_t> cornerSprites;
                        int cornerMask = 0;
                        if (pattern == 65535) {
                            static const int pairs[4] = {65, 80, 20, 5};
                            static const int diagonals[4] = {128, 32, 8, 2};
                            for (int i = 0; i < 4; i++) {
                                if ((adjacency & pairs[i]) == pairs[i] && (adjacency & diagonals[i]) == 0) {
                                    cornerSprites.push_back(static_cast<std::uint16_t>(0x434 + i));
                                    cornerMask |= 1 << i;
                                }
                            }
                        }
                        water = WaterSurface{adjacency, sprite, std::move(cornerSprites)};
                        texture = WaterTexture(pattern, variant, cornerMask, 1);
                        if (texture < 0) return;
                        nearTexture = NearArt ? WaterTexture(pattern, variant, cornerMask, 2) : -1;
                        farTexture = FarArt ? WaterTexture(pattern, variant, cornerMask, 0) : -1;
                    } else {
                        texture = FloorTexture(pattern, 1);
                        if (texture < 0) return;
                        nearTexture = NearArt ? FloorTexture(pattern, 2) : -1;
                        farTexture = FarArt ? FloorTexture(pattern, 0) : -1;
                    }
                    const LotFoundation* storyFoundation = StoryFoundation(floorLevel);
                    const float lift = storyFoundation != nullptr ? storyFoundation->HalfLift(tileX, tileY, half) : 0.f;
                    std::vector<Vertex> vertices;
                    vertices.reserve(corners.size());
                    for (const FloorCorner& c : corners) vertices.push_back(Corner(static_cast<float>(tileX + c.Dx), static_cast<float>(tileY + c.Dy), c.U, c.V, pattern, lift));
                    const float depth = camera.DepthOrder(static_cast<float>(tileX) + 0.5f, static_cast<float>(tileY) + 0.5f);
                    Mesh mesh;
                    mesh.Texture = texture;
                    mesh.ObjectID = 0;
                    mesh.Depth = depth;
                    mesh.Vertices = vertices;
                    mesh.Level = floorLevel;
                    mesh.Room = room;
                    mesh.Unlit = true;
                    mesh.Floor = FloorSurface{tileX, tileY, pattern, half, floorLevel, std::move(water)};
                    if (nearTexture >= 0) mesh.NearTexture = nearTexture;
                    if (farTexture >= 0) mesh.FarTexture = farTexture;
                    mesh.Layer = 0;
                    if (floorLevel == 1 && lift > 0) mesh.Raised = true;
                    meshes.push_back(std::move(mesh));
                    for (const Vertex& vertex : vertices) meshVertices.emplace_back(vertex, tileX, tileY);
                };
                for (int y = 0; y < lotSize; y++)
                    for (int x = 0; x < lotSize; x++) {
                        if (!IsInThumbnailLot(x, y)) continue;
                        const FloorCorner c0{0, 0, 0.5f, 0.f};
                        const FloorCorner c1{1, 0, 1.f, 0.5f};
                        const FloorCorner c2{1, 1, 0.5f, 1.f};
                        const FloorCorner c3{0, 1, 0.f, 0.5f};
                        const int wallDiag = floorWalls && x < floorWalls->Rows() && y < floorWalls->Width() ? floorWalls->Element(x, y)[0] & 0x30 : 0;
                        const auto roomAtPosition = [&](int worldX, int worldY) -> std::optional<int> {
                            return floorRooms ? std::optional<int>(floorRooms->RoomAtPosition(worldX, worldY)) : std::nullopt;
                        };
                        if (wallDiag == 0x20) {
                            const auto wallTile = floorWalls->Element(x, y);
                            const std::uint16_t basePattern = floors[static_cast<std::size_t>(x * Size + y)] == 255 ? std::uint16_t{0} : floors[static_cast<std::size_t>(x * Size + y)];
                            const std::uint16_t diagA = WallStyle0(wallTile);
                            const std::uint16_t diagB = WallPattern(wallTile, 4);
                            const std::uint16_t pat1 = diagA == 0 && diagB == 0 ? basePattern : diagB;
                            const std::uint16_t pat2 = diagA == 0 && diagB == 0 ? basePattern : diagA;
                            EmitFloor(x, y, pat1, 1, {c0, c1, c2}, roomAtPosition(x * 16 + 12, y * 16 + 4));
                            EmitFloor(x, y, pat2, 2, {c2, c3, c0}, roomAtPosition(x * 16 + 4, y * 16 + 12));
                        } else if (wallDiag == 0x10) {
                            const auto wallTile = floorWalls->Element(x, y);
                            const std::uint16_t basePattern = floors[static_cast<std::size_t>(x * Size + y)] == 255 ? std::uint16_t{0} : floors[static_cast<std::size_t>(x * Size + y)];
                            const std::uint16_t diagA = WallStyle0(wallTile);
                            const std::uint16_t diagB = WallPattern(wallTile, 4);
                            const std::uint16_t pat3 = diagA == 0 && diagB == 0 ? basePattern : diagA;
                            const std::uint16_t pat4 = diagA == 0 && diagB == 0 ? basePattern : diagB;
                            EmitFloor(x, y, pat3, 3, {c0, c1, c3}, roomAtPosition(x * 16 + 4, y * 16 + 4));
                            EmitFloor(x, y, pat4, 4, {c1, c2, c3}, roomAtPosition(x * 16 + 12, y * 16 + 12));
                        } else {
                            const std::uint16_t pattern = floors[static_cast<std::size_t>(x * Size + y)];
                            EmitFloor(x, y, pattern, 0, {c0, c1, c2, c2, c3, c0},
                                      floorRooms ? std::optional<int>(floorRooms->RoomAt(x, y)) : std::nullopt);
                        }
                    }
            }
            if (foundation) {
                Base::Dictionary<std::tuple<std::uint16_t, bool>, std::optional<FoundationSide>, TupleHash> foundationSides;
                const auto FoundationSideTexture = [&](std::uint16_t pattern, bool descending) -> std::optional<FoundationSide> {
                    {
                        std::optional<FoundationSide> cached;
                        if (foundationSides.TryGetValue({pattern, descending}, cached)) return cached;
                    }
                    std::optional<FoundationSide> result;
                    for (int attempt = 0; attempt < 4 && !result; attempt++) {
                        const int art = ResolveWallTexture(wallArtwork.get(), gameRoot, lotWallMap, dynamicWallFiles, pattern, WallStyleArt::Base(1),
                                                           attempt & 1, false, 2, textures, files, wallTextures, &missingResources);
                        ByteArray rgba;
                        if (art < 0 || !TryGetFullArt(files, textures[static_cast<std::size_t>(art)], rgba)) continue;
                        const auto flat = FlattenWallFace(*rgba, textures[static_cast<std::size_t>(art)].Width, textures[static_cast<std::size_t>(art)].Height,
                                                          attempt < 2 ? std::optional<bool>(descending) : std::nullopt);
                        if (!flat) continue;
                        const std::string name = "foundation-side-" + std::to_string(pattern) + "-" + std::to_string(descending ? 1 : 0) + ".rgba";
                        result = FoundationSide{static_cast<int>(textures.size()), EntityTransform::StoryHeight * flat->StoryFraction};
                        textures.push_back(StoreArt(files, name, flat->Width, flat->Height, "rgba", std::make_shared<const std::vector<std::uint8_t>>(flat->Bytes)));
                    }
                    foundationSides.Set({pattern, descending}, result);
                    return result;
                };
                std::shared_ptr<RoomMap> groundRooms;
                world.LotRoomMaps.TryGetValue(1, groundRooms);
                const std::optional<LotArray> groundWalls = ReadWalls(lot, 1);
                const auto Walled = [&](int x, int y, int direction) -> bool {
                    if (!groundWalls || x < 0 || y < 0 || x >= lotSize || y >= lotSize) return false;
                    if (direction < 0) return (groundWalls->Element(x, y)[0] & 0x30) != 0 && IsSolidWallStyle(WallStyle1(groundWalls->Element(x, y)));
                    const auto [dx, dy] = LotFoundation::Directions[static_cast<std::size_t>(direction)];
                    const auto [ownerX, ownerY, side] = EdgeOwner(x, y, x + dx, y + dy);
                    if (ownerX < 0 || ownerY < 0 || ownerX >= lotSize || ownerY >= lotSize) return false;
                    const auto owner = groundWalls->Element(ownerX, ownerY);
                    return (owner[0] & (side == 0 ? 1 : 2)) != 0 && IsSolidWallStyle(side == 0 ? WallStyle0(owner) : WallStyle1(owner));
                };
                const int nearTop = NearArt ? FloorTexture(FoundationTopPattern, 2) : -1;
                const int farTop = FarArt ? FloorTexture(FoundationTopPattern, 0) : -1;
                FoundationTop topTextures;
                topTextures.Texture = FloorTexture(FoundationTopPattern, 1);
                if (nearTop >= 0) topTextures.Near = nearTop;
                if (farTop >= 0) topTextures.Far = farTop;
                EmitFoundations(
                    *foundation, camera, lotSize, Elevation, topTextures, FoundationSideTexture,
                    [&](int x, int y) -> std::optional<int> { return groundRooms ? std::optional<int>(groundRooms->RoomAt(x, y)) : std::nullopt; },
                    [&](int x, int y) -> std::optional<int> { return groundRooms ? std::optional<int>(groundRooms->RoomAtPosition(x, y)) : std::nullopt; },
                    IsInThumbnailLot, Walled, meshes, meshVertices);
            }
            if (stairwells) {
                int soilTextures[2];
                for (int face = 0; face < 2; face++) {
                    const std::string name = "stairwell-soil-" + std::to_string(face) + ".rgba";
                    soilTextures[face] = static_cast<int>(textures.size());
                    textures.push_back(StoreArt(files, name, StairwellSoilSize, StairwellSoilSize, "rgba", std::make_shared<const std::vector<std::uint8_t>>(StairwellSoil(face == 0 ? 1.f : 0.74f))));
                }
                const float shaftDepth = EntityTransform::StoryBase(LotGeometry::BasementLevel) * 40;
                const auto Shaft = [&](float cornerX, float cornerY, float drop, float u, float v) {
                    const float elevation = Elevation(cornerX, cornerY) + drop;
                    const auto point = camera.Project(cornerX, cornerY, elevation);
                    return Vertex{point.X, point.Y, std::clamp(camera.Depth(cornerX, cornerY, elevation / 40), 0.001f, 0.999f), u, v, 0, 1, 0};
                };
                std::vector<std::tuple<int, int>> orderedStairwells;
                for (const auto& tile : *stairwells) orderedStairwells.push_back(tile);
                std::sort(orderedStairwells.begin(), orderedStairwells.end());
                for (const auto& [x, y] : orderedStairwells) {
                    const auto centre = camera.Project(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, 0);
                    struct Edge {
                        int Ax, Ay, Bx, By, Nx, Ny;
                    };
                    const Edge edges[4] = {{x, y, x, y + 1, x - 1, y}, {x, y, x + 1, y, x, y - 1},
                                           {x + 1, y, x + 1, y + 1, x + 1, y}, {x, y + 1, x + 1, y + 1, x, y + 1}};
                    for (const Edge& e : edges) {
                        if (stairwells->Contains({e.Nx, e.Ny})) continue;
                        if (camera.Project(static_cast<float>(e.Ax + e.Bx) * 0.5f, static_cast<float>(e.Ay + e.By) * 0.5f, 0).Y >= centre.Y) continue;
                        const float rows = EntityTransform::StoryHeight;
                        const float ax = static_cast<float>(e.Ax), ay = static_cast<float>(e.Ay), bx = static_cast<float>(e.Bx), by = static_cast<float>(e.By);
                        const std::vector<Vertex> vertices = {Shaft(ax, ay, 0, 0, 0),           Shaft(bx, by, 0, 1, 0),
                                                              Shaft(bx, by, shaftDepth, 1, rows), Shaft(bx, by, shaftDepth, 1, rows),
                                                              Shaft(ax, ay, shaftDepth, 0, rows), Shaft(ax, ay, 0, 0, 0)};
                        Mesh mesh;
                        mesh.Texture = soilTextures[e.Ax == e.Bx ? 0 : 1];
                        mesh.ObjectID = 0;
                        mesh.Depth = camera.DepthOrder(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
                        mesh.Vertices = vertices;
                        mesh.Level = LotGeometry::BasementLevel;
                        mesh.Unlit = true;
                        mesh.Layer = 0;
                        mesh.Raised = true;
                        meshes.push_back(std::move(mesh));
                        for (const Vertex& vertex : vertices) meshVertices.emplace_back(vertex, x, y);
                    }
                }
            }
            exportedStaticMeshCount = meshes.size();
        }

        const ObjectTypeTable typeTable = ObjectTypeTable::Read(lot, *lot.OfType(ResourceType::Parse("objt")).front());
        std::vector<SavedDoor> savedDoorsList;
        Lap("floors");
        if (!hasLiveObjects && world.SavedLotObjects) {
            for (const LotObject& saved : world.SavedLotObjects->Objects()) {
                if (!saved.Decoded) continue;
                const ObjectState& state = *saved.Decoded;
                const ObjectTypeEntry* type = nullptr;
                for (const auto& candidateType : typeTable.Entries())
                    if (candidateType.TypeIndex == saved.TypeIndex) {
                        type = &candidateType;
                        break;
                    }
                if (type == nullptr) continue;
                const auto entry = registry.Find(type->Guid);
                if (!entry) continue;
                const auto entryType = entry->Definition[ObjdField::Type];
                if (!(entryType == 8 || entryType == 9)) continue;
                if (Hidden(state.Value0x110 & 0xff)) continue;
                const float tileX = static_cast<float>(state.Values0x108[4]) / 16.f;
                const float tileY = static_cast<float>(state.Values0x108[5]) / 16.f;
                if (world.ObjectById(saved.ObjectId) != nullptr) continue;
                SavedDoor door;
                door.Entry = entry.get();
                door.Guid = type->Guid;
                door.Id = saved.ObjectId;
                door.X = tileX;
                door.Y = tileY;
                door.TileX = state.Values0x108[4] >> 4;
                door.TileY = state.Values0x108[5] >> 4;
                door.Level = state.Value0x110 & 0xff;
                door.Direction = state.Data[static_cast<std::size_t>(ObjectData::Direction)];
                door.Flags1 = static_cast<std::uint16_t>(state.Data[static_cast<std::size_t>(ObjectData::Flags)]);
                door.Flags2 = static_cast<std::uint16_t>(state.Data[static_cast<std::size_t>(ObjectData::FlagField2)]);
                door.WallPlacement = state.Data[static_cast<std::size_t>(ObjectData::WallPlacementFlags)];
                door.Graphic = state.Data[static_cast<std::size_t>(ObjectData::Graphic)];
                door.DynamicSpriteFlags = state.Values0x34;
                savedDoorsList.push_back(std::move(door));
            }
        }
        savedDoors = std::move(savedDoorsList);
        // objectStyles and wallObjectKinds start empty here (the C# replaces them with new dictionaries).
        const auto AddObjectStyle = [&](int level, int tileX, int tileY, int flags2, int wallPlacement, int direction, int wallStyle,
                                        const std::shared_ptr<const IffFile>& file, const Objd& definition) {
            if ((flags2 & 0xc000) == 0 || wallStyle == 0) return;
            const int kind = (flags2 & 0x8000) != 0 ? 1 : (flags2 & 0x4000) != 0 ? 2 : 0;
            WallStyleArt art;
            if (wallStyle > 21 && wallStyle < 256) {
                // OBJD field 81 holds the base SPR# ID for custom door/window wall mask cutouts (up/down x 3 zooms).
                if (definition.Fields().size() <= 81) return;
                const std::uint16_t spriteBase = definition.Fields()[81];
                if (spriteBase == 0) return;
                art = WallStyleArt{file, spriteBase, 0};
            } else {
                art = WallStyleArt::Base(static_cast<std::uint16_t>(wallStyle));
            }
            const int dir = (direction & 7) >> 1;
            const auto Apply = [&](int side) {
                switch (side & 3) {
                    case 0:
                        objectStyles.Set({level, tileX, tileY, 1}, art);
                        if (kind != 0) wallObjectKinds.Set({level, tileX, tileY, 1}, kind);
                        break;
                    case 1:
                        if (tileX + 1 < Size) {
                            objectStyles.TryAdd({level, tileX + 1, tileY, 0}, art);
                            if (kind != 0) wallObjectKinds.TryAdd({level, tileX + 1, tileY, 0}, kind);
                        }
                        break;
                    case 2:
                        if (tileY + 1 < Size) {
                            objectStyles.TryAdd({level, tileX, tileY + 1, 1}, art);
                            if (kind != 0) wallObjectKinds.TryAdd({level, tileX, tileY + 1, 1}, kind);
                        }
                        break;
                    case 3:
                        objectStyles.Set({level, tileX, tileY, 0}, art);
                        if (kind != 0) wallObjectKinds.Set({level, tileX, tileY, 0}, kind);
                        break;
                }
            };
            if ((wallPlacement & 1) != 0) Apply(dir);
            if ((wallPlacement & 2) != 0) Apply(dir + 1);
            if ((wallPlacement & 4) != 0) Apply(dir + 2);
            if ((wallPlacement & 8) != 0) Apply(dir + 3);
        };
        Lap("savedObjects");
        for (XObject* item : world.WalkOrder) {
            if (dynamic_cast<XPerson*>(item) != nullptr || Hidden(item->Position.Height)) continue;
            const auto itemFlags1 = static_cast<std::uint16_t>((*item)[ObjectData::Flags]);
            const auto itemFlags = static_cast<std::uint16_t>((*item)[ObjectData::FlagField2]);
            const int itemStyle = item->Definition.at(static_cast<std::size_t>(ObjdField::WallStyle));
            const auto itemGuid = static_cast<std::uint32_t>(item->TypeRecord ? item->TypeRecord->Key : 0);
            const auto itemEntry = registry.Find(itemGuid);
            const int itemTileX = item->Position.X >> 4;
            const int itemTileY = item->Position.Y >> 4;
            const int itemWallPlacement = (*item)[ObjectData::WallPlacementFlags];
            const int itemDirection = (*item)[ObjectData::Direction];
            if (itemEntry)
                AddObjectStyle(item->Position.Height, itemTileX, itemTileY, itemFlags, itemWallPlacement, itemDirection, itemStyle, itemEntry->File,
                               itemEntry->Definition);
            if (IsWallObjectLowered(item->Position.Height, itemTileX, itemTileY, itemFlags1, itemFlags, itemWallPlacement, itemDirection,
                                    world.ChangedCodeTypeGuids.Contains(itemGuid)))
                wallObjectIds.Add(item->Id);
        }
        if (!hasLiveObjects && world.SavedLotObjects) {
            for (const LotObject& saved : world.SavedLotObjects->Objects()) {
                if (!saved.Decoded || Hidden(saved.Decoded->Value0x110 & 0xff)) continue;
                const ObjectState& state = *saved.Decoded;
                if (world.ObjectById(saved.ObjectId) != nullptr) continue;
                const ObjectTypeEntry* type = nullptr;
                for (const auto& candidate : typeTable.Entries())
                    if (candidate.TypeIndex == saved.TypeIndex) {
                        type = &candidate;
                        break;
                    }
                const auto entry = type == nullptr ? nullptr : registry.Find(type->Guid);
                if (!entry) continue;
                const int savedLevel = state.Value0x110 & 0xff;
                const int savedTileX = state.Values0x108[4] >> 4;
                const int savedTileY = state.Values0x108[5] >> 4;
                if (savedLevel == viewLevel && ((state.Data[static_cast<std::size_t>(ObjectData::Flags)] & 0x400) != 0 ||
                                                (state.Data[static_cast<std::size_t>(ObjectData::FlagField2)] & 0xc000) != 0))
                    MarkCutawaySensitiveNeighborhood(savedTileX, savedTileY);
                AddObjectStyle(savedLevel, savedTileX, savedTileY, state.Data[static_cast<std::size_t>(ObjectData::FlagField2)],
                               state.Data[static_cast<std::size_t>(ObjectData::WallPlacementFlags)], state.Data[static_cast<std::size_t>(ObjectData::Direction)],
                               entry->Definition[ObjdField::WallStyle], entry->File, entry->Definition);
            }
        }
        Lap("walkorder");
        totalLotStories = roofsVisible ? Stories(lot, &world) : 0;
        if (roofsVisible && totalLotStories > 0) {
            prebuiltRoofGrids.emplace();
            const RoofGrid* upperRoof = nullptr;
            for (int buildLevel = totalLotStories; buildLevel >= 1; buildLevel--) {
                prebuiltRoofGrids->Set(buildLevel, LotRoofGrid::Build(lot, buildLevel, world.WalkOrder, upperRoof));
                upperRoof = prebuiltRoofGrids->Find(buildLevel);
            }
            prebuiltRoofCoverage = LotRoofCoverage::Build(lot, totalLotStories, world.WalkOrder, &*prebuiltRoofGrids);
        }
        [[maybe_unused]] const auto IsJunctionCoveredByRoof = [&](const LotRoofCoverage* rGrid, int sx, int sy, int srcFlags) {
            if (rGrid == nullptr || srcFlags == 0) return false;
            const auto Cell = [&](int r, int c) {
                return static_cast<std::uint32_t>(r) < static_cast<std::uint32_t>(rGrid->Size()) &&
                       static_cast<std::uint32_t>(c) < static_cast<std::uint32_t>(rGrid->Size()) && rGrid->Has(r, c);
            };
            const bool nw = Cell(2 * sy - 1, 2 * sx - 1);
            const bool ne = Cell(2 * sy - 1, 2 * sx);
            const bool sw = Cell(2 * sy, 2 * sx - 1);
            const bool se = Cell(2 * sy, 2 * sx);
            if ((srcFlags & 1) != 0 && !(nw && ne)) return false;
            if ((srcFlags & 2) != 0 && !(nw && sw)) return false;
            if ((srcFlags & 4) != 0 && !(sw && se)) return false;
            if ((srcFlags & 8) != 0 && !(ne && se)) return false;
            if ((srcFlags & 16) != 0 && !nw) return false;
            if ((srcFlags & 32) != 0 && !sw) return false;
            if ((srcFlags & 64) != 0 && !se) return false;
            if ((srcFlags & 128) != 0 && !ne) return false;
            return true;
        };
        wallSpriteStart = static_cast<int>(sprites.size());
        for (const int wallLevel : EntityTransform::DrawnLevels(viewLevel, buriedBasement)) {
            std::optional<LotArray> ownLevelWalls;
            if (wallLevel != viewLevel) ownLevelWalls = ReadWalls(lot, wallLevel);
            const std::optional<LotArray>& wallsOpt = wallLevel == viewLevel ? viewLevelWalls : ownLevelWalls;
            if (!wallsOpt) continue;
            const LotArray* walls = &*wallsOpt;
            std::shared_ptr<RoomMap> wallRooms;
            world.LotRoomMaps.TryGetValue(wallLevel, wallRooms);
            std::vector<int> upJunctions(static_cast<std::size_t>(Size * Size));
            std::vector<int> topUpStorage;
            const bool wallLevelBelowView = EntityTransform::Below(wallLevel, viewLevel);
            if (wallLevelBelowView) topUpStorage.assign(static_cast<std::size_t>(Size * Size), 0);
            std::vector<int>& topUpJunctions = wallLevelBelowView ? topUpStorage : upJunctions;
            std::vector<int> downJunctions(static_cast<std::size_t>(Size * Size));
            const bool levelForcedDown = wallMode == "down" && wallLevel == viewLevel;
            const bool levelCutaway = wallMode == "cutaway" && wallLevel == viewLevel;
            const int upperLevel = LotGeometry::OffsetLevel(wallLevel, 1);
            std::optional<LotArray> ownUpperWalls;
            if (wallLevelBelowView && upperLevel != viewLevel) ownUpperWalls = ReadWalls(lot, upperLevel);
            const std::optional<LotArray>& upperWallsOpt = !wallLevelBelowView ? ownUpperWalls : upperLevel == viewLevel ? viewLevelWalls : ownUpperWalls;
            const LotArray* upperWalls = upperWallsOpt ? &*upperWallsOpt : nullptr;
            std::optional<std::vector<std::uint16_t>> upperFloors;
            if (wallLevelBelowView) upperFloors = ReadFloors(lot, upperLevel);
            const bool upperForcedDown = wallMode == "down" && upperLevel == viewLevel;
            const bool upperCutaway = wallMode == "cutaway" && upperLevel == viewLevel;
            const auto IsDoorEdge = [&](int ownerX, int ownerY, int side, std::uint16_t storedStyle) {
                int kind = 0;
                wallObjectKinds.TryGetValue({wallLevel, ownerX, ownerY, side}, kind);
                return kind == 1 || (!hasLiveObjects && (storedStyle == 3 || storedStyle == 5 || storedStyle == 6 || storedStyle == 15 || storedStyle == 23));
            };
            const auto IsUpperDoorEdge = [&](int ownerX, int ownerY, int side, std::uint16_t storedStyle) {
                int kind = 0;
                wallObjectKinds.TryGetValue({upperLevel, ownerX, ownerY, side}, kind);
                return kind == 1 || (!hasLiveObjects && (storedStyle == 3 || storedStyle == 5 || storedStyle == 6 || storedStyle == 15 || storedStyle == 23));
            };
            const auto UpperFloorTouchesSide = [&](int tx, int ty, int edgeSide) -> bool {
                if (!upperFloors || static_cast<std::uint32_t>(tx) >= static_cast<std::uint32_t>(lotSize) ||
                    static_cast<std::uint32_t>(ty) >= static_cast<std::uint32_t>(lotSize))
                    return false;
                const auto& uf = *upperFloors;
                const int uDiag = upperWalls != nullptr && tx < upperWalls->Rows() && ty < upperWalls->Width() ? upperWalls->Element(tx, ty)[0] & 0x30 : 0;
                if (uDiag == 0x20) {
                    const auto wTile = upperWalls->Element(tx, ty);
                    const std::uint16_t basePat = uf[static_cast<std::size_t>(tx * Size + ty)] == 255 ? std::uint16_t{0} : uf[static_cast<std::size_t>(tx * Size + ty)];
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
                    const std::uint16_t basePat = uf[static_cast<std::size_t>(tx * Size + ty)] == 255 ? std::uint16_t{0} : uf[static_cast<std::size_t>(tx * Size + ty)];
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
                return HasFloorArtwork(uf[static_cast<std::size_t>(tx * Size + ty)]);
            };
            const auto CoveredByUpperSide0 = [&](int x, int y) -> bool {
                if (!EntityTransform::Below(wallLevel, viewLevel)) return false;
                if (upperWalls != nullptr && x < upperWalls->Rows() && y < upperWalls->Width()) {
                    const auto uTile = upperWalls->Element(x, y);
                    const std::uint16_t uStyle0 = WallStyle0(uTile);
                    if ((uTile[0] & 1) != 0 && NormalizedWallStyle(uStyle0) == 1 &&
                        !((upperForcedDown || (upperCutaway && IsCutawayPair(x, y, x - 1, y))) && IsUpperDoorEdge(x, y, 0, uStyle0)))
                        return true;
                }
                return UpperFloorTouchesSide(x, y, 0) || UpperFloorTouchesSide(x - 1, y, 2);
            };
            const auto CoveredByUpperSide1 = [&](int x, int y) -> bool {
                if (!EntityTransform::Below(wallLevel, viewLevel)) return false;
                if (upperWalls != nullptr && x < upperWalls->Rows() && y < upperWalls->Width()) {
                    const auto uTile = upperWalls->Element(x, y);
                    const std::uint16_t uStyle1 = WallStyle1(uTile);
                    if ((uTile[0] & 2) != 0 && NormalizedWallStyle(uStyle1) == 1 &&
                        !((upperForcedDown || (upperCutaway && IsCutawayPair(x, y, x, y - 1))) && IsUpperDoorEdge(x, y, 1, uStyle1)))
                        return true;
                }
                return UpperFloorTouchesSide(x, y, 1) || UpperFloorTouchesSide(x, y - 1, 3);
            };
            std::optional<Base::HashSet<std::tuple<int, int, int>, TupleHash>> gableWallEdges;
            if (roofsVisible && prebuiltRoofCoverage) {
                std::shared_ptr<LotRoofCoverage> wallLevelRoofCoverage;
                if (prebuiltRoofCoverage->TryGetValue(wallLevel, wallLevelRoofCoverage) && !wallLevelRoofCoverage->Roofs().empty()) {
                    const float wallLevelPitch = LotRoof::Read(lot).Pitch();
                    gableWallEdges.emplace();
                    for (const DrawnRoof& roof : wallLevelRoofCoverage->Roofs()) {
                        if (roof.Shape == RoofShape::Dormer) continue;
                        for (const auto& face : wallLevelRoofCoverage->Shape(roof, wallLevelPitch).Walls) {
                            if (face.Vertices.empty()) continue;
                            if (face.OutwardX != 0)
                                for (int along = face.From; along < face.To; along++) gableWallEdges->Add({0, face.Line, along});
                            else if (face.OutwardY != 0)
                                for (int along = face.From; along < face.To; along++) gableWallEdges->Add({1, along, face.Line});
                        }
                    }
                }
            }
            const auto CoveredByGableSide = [&](int side, int x, int y) { return gableWallEdges && gableWallEdges->Contains({side, x, y}); };
            const auto CoveredByUpperDiagonal = [&](int x, int y, int diag) -> bool {
                if (!EntityTransform::Below(wallLevel, viewLevel)) return false;
                if (upperWalls != nullptr && x < upperWalls->Rows() && y < upperWalls->Width()) {
                    const auto uTile = upperWalls->Element(x, y);
                    const std::uint16_t uStyle1 = WallStyle1(uTile);
                    if ((uTile[0] & 0x30) == diag && IsSolidWallStyle(uStyle1) &&
                        !((upperForcedDown || (upperCutaway && cutawayMask && (*cutawayMask)[static_cast<std::size_t>(y * lotSize + x)])) &&
                          IsUpperDoorEdge(x, y, 1, uStyle1)))
                        return true;
                }
                return UpperFloorTouchesSide(x, y, 4);
            };
            const auto UpperWallMeetsVertex = [&](int vx, int vy) -> bool {
                if (upperWalls == nullptr) return false;
                const auto Segments = [&](int tx, int ty) -> int {
                    return tx >= 0 && ty >= 0 && tx < upperWalls->Rows() && ty < upperWalls->Width() && tx < lotSize && ty < lotSize
                               ? upperWalls->Element(tx, ty)[0]
                               : 0;
                };
                return (Segments(vx, vy) & 0x23) != 0 || (Segments(vx, vy - 1) & 0x11) != 0 || (Segments(vx - 1, vy) & 0x12) != 0 ||
                       (Segments(vx - 1, vy - 1) & 0x20) != 0;
            };
            Lap("wallsLevel");
            for (int y = 0; y < lotSize; y++)
                for (int x = 0; x < lotSize; x++) {
                    if (x >= walls->Rows() || y >= walls->Width()) continue;
                    const auto tile = walls->Element(x, y);
                    const int segments = tile[0];
                    if (wallLevel == viewLevel && segments != 0) MarkCutawaySensitiveNeighborhood(x, y);
                    if (segments == 0) continue;

                    const std::uint16_t style0 = WallStyle0(tile);
                    const std::uint16_t style1 = WallStyle1(tile);
                    if ((segments & 1) != 0 && NormalizedWallStyle(style0) == 1 && (IsInThumbnailLot(x, y) || IsInThumbnailLot(x - 1, y))) {
                        if (wallLevel == viewLevel && x > 0) cutawayWallPairs->emplace_back(x, y, x - 1, y);
                        const bool segDown = levelForcedDown || (levelCutaway && IsCutawayPair(x, y, x - 1, y));
                        if (!segDown || !IsDoorEdge(x, y, 0, style0)) {
                            std::vector<int>& targetJunctions = segDown ? downJunctions : upJunctions;
                            targetJunctions[static_cast<std::size_t>(y * Size + x)] |= 4;
                            if (y + 1 < lotSize) targetJunctions[static_cast<std::size_t>((y + 1) * Size + x)] |= 1;
                            if (!segDown && &topUpJunctions != &upJunctions && !CoveredByUpperSide0(x, y) && !CoveredByGableSide(0, x, y)) {
                                topUpJunctions[static_cast<std::size_t>(y * Size + x)] |= 4;
                                if (y + 1 < lotSize) topUpJunctions[static_cast<std::size_t>((y + 1) * Size + x)] |= 1;
                            }
                        }
                    }
                    if ((segments & 2) != 0 && NormalizedWallStyle(style1) == 1 && (IsInThumbnailLot(x, y) || IsInThumbnailLot(x, y - 1))) {
                        if (wallLevel == viewLevel && y > 0) cutawayWallPairs->emplace_back(x, y, x, y - 1);
                        const bool segDown = levelForcedDown || (levelCutaway && IsCutawayPair(x, y, x, y - 1));
                        if (!segDown || !IsDoorEdge(x, y, 1, style1)) {
                            std::vector<int>& targetJunctions = segDown ? downJunctions : upJunctions;
                            targetJunctions[static_cast<std::size_t>(y * Size + x)] |= 8;
                            if (x + 1 < lotSize) targetJunctions[static_cast<std::size_t>(y * Size + x + 1)] |= 2;
                            if (!segDown && &topUpJunctions != &upJunctions && !CoveredByUpperSide1(x, y) && !CoveredByGableSide(1, x, y)) {
                                topUpJunctions[static_cast<std::size_t>(y * Size + x)] |= 8;
                                if (x + 1 < lotSize) topUpJunctions[static_cast<std::size_t>(y * Size + x + 1)] |= 2;
                            }
                        }
                    }

                    const int diag = segments & 0x30;
                    if ((diag == 0x20 || diag == 0x10) && IsSolidWallStyle(style1) && IsInThumbnailLot(x, y)) {
                        if (wallLevel == viewLevel) cutawayDiagonalTiles->emplace_back(x, y);
                        const bool diagDown = levelForcedDown || (levelCutaway && cutawayMask && (*cutawayMask)[static_cast<std::size_t>(y * lotSize + x)]);
                        if (!diagDown || !IsDoorEdge(x, y, 1, style1)) {
                            std::vector<int>& targetJunctions = diagDown ? downJunctions : upJunctions;
                            if (diag == 0x20) {
                                targetJunctions[static_cast<std::size_t>(y * Size + x)] |= 64;
                                if (x + 1 < lotSize && y + 1 < lotSize) targetJunctions[static_cast<std::size_t>((y + 1) * Size + x + 1)] |= 16;
                                if (!diagDown && &topUpJunctions != &upJunctions && !CoveredByUpperDiagonal(x, y, diag)) {
                                    topUpJunctions[static_cast<std::size_t>(y * Size + x)] |= 64;
                                    if (x + 1 < lotSize && y + 1 < lotSize) topUpJunctions[static_cast<std::size_t>((y + 1) * Size + x + 1)] |= 16;
                                }
                            } else {
                                if (x + 1 < lotSize) targetJunctions[static_cast<std::size_t>(y * Size + x + 1)] |= 32;
                                if (y + 1 < lotSize) targetJunctions[static_cast<std::size_t>((y + 1) * Size + x)] |= 128;
                                if (!diagDown && &topUpJunctions != &upJunctions && !CoveredByUpperDiagonal(x, y, diag)) {
                                    if (x + 1 < lotSize) topUpJunctions[static_cast<std::size_t>(y * Size + x + 1)] |= 32;
                                    if (y + 1 < lotSize) topUpJunctions[static_cast<std::size_t>((y + 1) * Size + x)] |= 128;
                                }
                            }
                        }
                    }
                }
            Lap("wallTiles");
            for (int v = 0; v < lotSize; v++)
                for (int u = 0; u < lotSize; u++) {
                    const auto [sourceX, sourceY] = camera.SourceTile(u, v);
                    if (sourceX < 0 || sourceY < 0 || sourceX >= lotSize || sourceY >= lotSize) continue;
                    const auto WallTexture = [&](std::uint16_t pattern, const WallStyleArt& styleArt, int frame, bool isDownFace, int zoom, bool sealTop = false) {
                        return ResolveWallTexture(wallArtwork.get(), gameRoot, lotWallMap, dynamicWallFiles, pattern, styleArt, frame, isDownFace, zoom, textures,
                                                  files, wallTextures, &missingResources, sealTop);
                    };
                    const auto Cutaway = [&](int otherX, int otherY) {
                        return wallLevel == viewLevel && cutawayMask && otherX >= 0 && otherY >= 0 && otherX < lotSize && otherY < lotSize &&
                               (*cutawayMask)[static_cast<std::size_t>(sourceY * lotSize + sourceX)] &&
                               (*cutawayMask)[static_cast<std::size_t>(otherY * lotSize + otherX)];
                    };
                    const bool down = wallMode == "down" && wallLevel == viewLevel;
                    const auto IsWindowEdge = [&](int ownerX, int ownerY, int side, std::uint16_t storedStyle) {
                        int kind = 0;
                        wallObjectKinds.TryGetValue({wallLevel, ownerX, ownerY, side}, kind);
                        return kind == 2 || (!hasLiveObjects && (storedStyle == 4 || storedStyle == 9 || storedStyle == 10 || storedStyle == 11 ||
                                                                 (storedStyle >= 16 && storedStyle <= 22)));
                    };
                    const auto Zoom = [&](std::uint16_t pattern, const WallStyleArt& wallStyle, int zoom, float scale,
                                          const std::array<std::array<int, 4>, 4>& rectangles, int configuration, int artFace, bool isDown2,
                                          bool sealTop = false) -> std::optional<ZoomImage> {
                        if ((zoom == 2 && !NearArt) || (zoom == 0 && !FarArt)) return std::nullopt;
                        const int art = WallTexture(pattern, wallStyle, artFace, isDown2, zoom, sealTop);
                        if (art < 0) return std::nullopt;
                        const auto& medium = WallRectangles()[static_cast<std::size_t>(artFace)];
                        const auto& zoomed = rectangles[static_cast<std::size_t>(artFace)];
                        return ZoomImage{art, static_cast<float>(zoomed[0]) / scale - static_cast<float>(medium[0]),
                                         static_cast<float>(zoomed[1]) / scale - static_cast<float>(medium[1]), static_cast<float>(zoomed[2]) / scale,
                                         static_cast<float>(zoomed[3]) / scale, ArchitectureDepthFn(configuration, art)};
                    };
                    const auto RoomFor = [&](int tileX, int tileY, int subX, int subY) -> std::optional<int> {
                        if (!wallRooms) return std::nullopt;
                        if (tileX >= 0 && tileY >= 0 && tileX < wallRooms->Width && tileY < wallRooms->Height)
                            return wallRooms->RoomAtPosition(tileX * 16 + subX, tileY * 16 + subY);
                        return wallRooms->RoomAt(tileX, tileY);
                    };
                    const auto AddFace = [&](int face, int neighbourX, int neighbourY) {
                        if (!IsInThumbnailLot(sourceX, sourceY) && !IsInThumbnailLot(neighbourX, neighbourY)) return;
                        // ARRY wall tiles store structural styles on the edge-owning tile, while each side's wallpaper lives on the facing tile.
                        const auto [ownerX, ownerY, side] = EdgeOwner(sourceX, sourceY, neighbourX, neighbourY);
                        if (ownerX < 0 || ownerY < 0 || ownerX >= lotSize || ownerY >= lotSize) return;
                        const auto owner = walls->Element(ownerX, ownerY);
                        // ARRY wall cell bytes: [0]=segment flags, [2..3]=wall styles, [4..7]=wallpaper patterns per face.
                        if ((owner[0] & (side == 0 ? 1 : 2)) == 0) return;
                        const auto sourceTile = walls->Element(sourceX, sourceY);
                        const int patternSlot = neighbourX < sourceX ? 4 : neighbourX > sourceX ? 7 : neighbourY < sourceY ? 5 : 6;
                        const std::uint16_t pattern = WallPattern(sourceTile, patternSlot);
                        const std::uint16_t storedStyle = side == 0 ? WallStyle0(owner) : WallStyle1(owner);
                        const std::uint16_t style = NormalizedWallStyle(storedStyle);
                        const bool faceDown = style != ScaffoldWallStyle && (down || (style == 1 && Cutaway(neighbourX, neighbourY)));
                        if (faceDown && IsDoorEdge(ownerX, ownerY, side, storedStyle)) return;
                        const bool sealTop = !faceDown && style == 1 &&
                                             (side == 0 ? CoveredByUpperSide0(ownerX, ownerY) || CoveredByGableSide(0, ownerX, ownerY)
                                                        : CoveredByUpperSide1(ownerX, ownerY) || CoveredByGableSide(1, ownerX, ownerY));
                        std::optional<WallStyleArt> objectStyle;
                        {
                            WallStyleArt found;
                            if (objectStyles.TryGetValue({wallLevel, ownerX, ownerY, side}, found)) objectStyle = found;
                        }
                        const WallStyleArt wallStyle = faceDown && IsWindowEdge(ownerX, ownerY, side, storedStyle) ? WallStyleArt::Base(1)
                                                                                                                    : ResolveWallStyle(style, objectStyle);
                        const int texture = WallTexture(pattern, wallStyle, face, faceDown, 1, sealTop);
                        if (texture < 0) return;
                        const float altitude = (Elevation(static_cast<float>(sourceX), static_cast<float>(sourceY)) +
                                                EdgeLift(sourceX, sourceY, neighbourX, neighbourY, wallLevel)) / 40.f +
                                               EntityTransform::StoryBase(wallLevel);
                        const auto interval = camera.SpriteDepthCamera(static_cast<float>(u), static_cast<float>(v), altitude);
                        const auto point = camera.ProjectCamera(static_cast<float>(u), static_cast<float>(v), altitude * 40);
                        const auto& rectangle = WallRectangles()[static_cast<std::size_t>(face)];
                        const int sourceDirection = camera.SourceWallDirection(face);
                        int faceSubX, faceSubY;
                        switch (sourceDirection) {
                            case 0: faceSubX = 2; faceSubY = 8; break;
                            case 1: faceSubX = 8; faceSubY = 2; break;
                            case 2: faceSubX = 13; faceSubY = 8; break;
                            default: faceSubX = 8; faceSubY = 13; break;
                        }
                        const std::optional<int> faceRoom = wallRooms && sourceX >= 0 && sourceY >= 0 && sourceX < wallRooms->Width && sourceY < wallRooms->Height
                                                                ? std::optional<int>(wallRooms->RoomAtPosition(sourceX * 16 + faceSubX, sourceY * 16 + faceSubY))
                                                                : (wallRooms ? std::optional<int>(wallRooms->RoomAt(sourceX, sourceY)) : std::nullopt);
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
                        sprite.DepthTexture = ArchitectureDepthFn(face + 4, texture);
                        sprite.DepthNear = interval.first;
                        sprite.DepthFar = interval.second;
                        if (style == 1) sprite.Wall = WallSide{sourceX, sourceY, wallLevel, sourceDirection, 0, std::nullopt, std::nullopt};
                        sprite.Level = wallLevel;
                        sprite.Room = faceRoom;
                        sprite.ArchitectureDepth = WallDepth{sourceX, sourceY, wallLevel, face + 4};
                        sprite.Near = Zoom(pattern, wallStyle, 2, 2.f, NearWallRectangles(), face, face, faceDown, sealTop);
                        sprite.Far = Zoom(pattern, wallStyle, 0, 0.5f, FarWallRectangles(), face + 8, face, faceDown, sealTop);
                        sprites.push_back(std::move(sprite));
                    };
                    // ARRY segment bits 0x10 (horizontal) and 0x20 (vertical) encode diagonal walls.
                    const auto AddDiagonal = [&]() {
                        if (!IsInThumbnailLot(sourceX, sourceY)) return;
                        const auto owner = walls->Element(sourceX, sourceY);
                        const int sourceDiag = owner[0] & 0x30;
                        if (!(sourceDiag == 0x10 || sourceDiag == 0x20)) return;
                        const int cameraDiag = camera.Orientation() % 2 == 0 ? sourceDiag : sourceDiag ^ 0x30;
                        const int face = cameraDiag == 0x10 ? 2 : 3;
                        const auto [primarySlot, facingSide] = DiagonalFacingSlotAndSide(sourceDiag, camera.Orientation());
                        const int secondarySlot = primarySlot == 6 ? 7 : 6;
                        const std::uint16_t primaryPattern = WallPattern(owner, primarySlot);
                        const std::uint16_t secondaryPattern = WallPattern(owner, secondarySlot);
                        const std::uint16_t pattern = primaryPattern != 0 ? primaryPattern : secondaryPattern;
                        const std::uint16_t leftPattern = secondaryPattern != 0 ? secondaryPattern : primaryPattern;
                        const std::uint16_t storedStyle = WallStyle1(owner);
                        const std::uint16_t style = storedStyle;
                        const bool diagDown = style != ScaffoldWallStyle &&
                                              (down || (wallLevel == viewLevel && IsSolidWallStyle(style) && cutawayMask &&
                                                        (*cutawayMask)[static_cast<std::size_t>(sourceY * lotSize + sourceX)]));
                        if (diagDown && IsDoorEdge(sourceX, sourceY, 1, storedStyle)) return;
                        const bool sealTop = !diagDown && IsSolidWallStyle(style) && CoveredByUpperDiagonal(sourceX, sourceY, sourceDiag);
                        const int extraDiagTop = face == 3 && sealTop ? 2 : 0;
                        std::optional<WallStyleArt> objectStyle;
                        {
                            WallStyleArt found;
                            if (objectStyles.TryGetValue({wallLevel, sourceX, sourceY, 1}, found)) objectStyle = found;
                        }
                        const WallStyleArt wallStyle = diagDown && IsWindowEdge(sourceX, sourceY, 1, storedStyle) ? WallStyleArt::Base(1)
                                                                                                                  : ResolveWallStyle(style, objectStyle);
                        const auto DiagTexture = [&](int zoom) -> int {
                            if (face == 3 && leftPattern != pattern) {
                                const int leftTexture = WallTexture(leftPattern, wallStyle, face, diagDown, zoom, sealTop);
                                const int rightTexture = WallTexture(pattern, wallStyle, face, diagDown, zoom, sealTop);
                                return SplitVerticalWallTexture(leftTexture, rightTexture, textures, files, wallSplitTextures, directory);
                            }
                            return WallTexture(pattern, wallStyle, face, diagDown, zoom, sealTop);
                        };
                        const auto DiagZoom = [&](int zoom, float scale, const std::array<std::array<int, 4>, 4>& rectangles, int configuration) -> std::optional<ZoomImage> {
                            if ((zoom == 2 && !NearArt) || (zoom == 0 && !FarArt)) return std::nullopt;
                            const int art = DiagTexture(zoom);
                            if (art < 0) return std::nullopt;
                            const auto& medium = WallRectangles()[static_cast<std::size_t>(face)];
                            const auto& zoomed = rectangles[static_cast<std::size_t>(face)];
                            return ZoomImage{art, static_cast<float>(zoomed[0]) / scale - static_cast<float>(medium[0]),
                                             static_cast<float>(zoomed[1]) / scale - static_cast<float>(medium[1]), static_cast<float>(zoomed[2]) / scale,
                                             static_cast<float>(zoomed[3]) / scale + static_cast<float>(extraDiagTop), ArchitectureDepthFn(configuration, art)};
                        };
                        const int texture = DiagTexture(1);
                        if (texture < 0) return;
                        const float altitude = (Elevation(static_cast<float>(sourceX), static_cast<float>(sourceY)) + TileTop(sourceX, sourceY, wallLevel)) / 40.f +
                                               EntityTransform::StoryBase(wallLevel);
                        const auto interval = camera.SpriteDepthCamera(static_cast<float>(u), static_cast<float>(v), altitude);
                        const auto point = camera.ProjectCamera(static_cast<float>(u), static_cast<float>(v), altitude * 40);
                        const auto& rectangle = WallRectangles()[static_cast<std::size_t>(face)];
                        // Diagonal tiles report RoomMap.NoRoom, so sample the camera-facing sub-tile half for lighting.
                        int diagSubX, diagSubY;
                        if (sourceDiag == 0x10) {
                            diagSubX = primarySlot == 6 ? 4 : 12;
                            diagSubY = primarySlot == 6 ? 4 : 12;
                        } else {
                            diagSubX = primarySlot == 6 ? 4 : 12;
                            diagSubY = primarySlot == 6 ? 12 : 4;
                        }
                        const std::optional<int> diagRoom = wallRooms && sourceX >= 0 && sourceY >= 0 && sourceX < wallRooms->Width && sourceY < wallRooms->Height
                                                                ? std::optional<int>(wallRooms->RoomAtPosition(sourceX * 16 + diagSubX, sourceY * 16 + diagSubY))
                                                                : (wallRooms ? std::optional<int>(wallRooms->RoomAt(sourceX, sourceY)) : std::nullopt);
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
                        sprite.DepthTexture = ArchitectureDepthFn(face + 4, texture);
                        sprite.DepthNear = interval.first;
                        sprite.DepthFar = interval.second;
                        if (NormalizedWallStyle(storedStyle) == 1)
                            sprite.Wall = WallSide{sourceX, sourceY, wallLevel, camera.SourceWallDirection(face), 0, sourceDiag, facingSide};
                        sprite.Level = wallLevel;
                        sprite.Room = diagRoom;
                        sprite.ArchitectureDepth = WallDepth{sourceX, sourceY, wallLevel, face + 4};
                        sprite.Near = DiagZoom(2, 2.f, NearWallRectangles(), face);
                        sprite.Far = DiagZoom(0, 0.5f, FarWallRectangles(), face + 8);
                        sprites.push_back(std::move(sprite));
                    };
                    const auto AddVertexCap = [&](int flags, bool isDown3, bool mixedDown, int requiredArmMask) {
                        if (flags == 0) return;
                        const auto corner = camera.CameraPoint(static_cast<float>(sourceX), static_cast<float>(sourceY));
                        const int vx = static_cast<int>(std::nearbyint(corner.X));
                        const int vy = static_cast<int>(std::nearbyint(corner.Y));
                        struct Spec {
                            int ArmBit = 0, EndU = 0, EndV = 0, ArtFace = 0;
                            bool Right = false;
                            int FarW = 0, MedW = 0, NearW = 0, PatKind = 0, PatU = 0, PatV = 0;
                        };
                        Spec spec;
                        switch (flags & 0xff) {
                            case 0x01: spec = {0x01, vx - 1, vy, 1, true, 2, 5, 11, 0, vx, vy - 1}; break;
                            case 0x02: spec = {0x02, vx, vy - 1, 0, false, 2, 6, 12, 1, vx - 1, vy}; break;
                            case 0x04: case 0x06: spec = {0x04, vx, vy - 1, 0, false, 3, 6, 12, 0, vx, vy}; break;
                            case 0x08: case 0x09: spec = {0x08, vx - 1, vy, 1, true, 2, 5, 11, 1, vx, vy}; break;
                            case 0x14: spec = {0x04, vx, vy - 1, 0, false, 2, 4, 8, 0, vx, vy}; break;
                            case 0x18: spec = {0x08, vx - 1, vy, 1, true, 2, 4, 8, 1, vx, vy}; break;
                            case 0x30: spec = {0x20, vx, vy - 1, 2, false, 2, 4, 8, 2, vx - 1, vy}; break;
                            case 0x90: spec = {0x80, vx - 1, vy, 2, true, 2, 4, 8, 2, vx, vy - 1}; break;
                            default: break;
                        }
                        if (spec.ArmBit == 0 || (requiredArmMask & spec.ArmBit) == 0) return;
                        const auto [patTileX, patTileY] = camera.SourceTile(spec.PatU, spec.PatV);
                        if (patTileX < 0 || patTileY < 0 || patTileX >= lotSize || patTileY >= lotSize || patTileX >= walls->Rows() || patTileY >= walls->Width()) return;
                        std::uint16_t pattern;
                        std::optional<int> capRoom;
                        bool sealCapTop = false;
                        float capLift = TileTop(patTileX, patTileY, wallLevel);
                        if (spec.PatKind == 2) {
                            const auto diagOwner = walls->Element(patTileX, patTileY);
                            const int sourceDiag = diagOwner[0] & 0x30;
                            if (!(sourceDiag == 0x10 || sourceDiag == 0x20)) return;
                            sealCapTop = !isDown3 && CoveredByUpperDiagonal(patTileX, patTileY, sourceDiag);
                            const int primarySlot = DiagonalFacingSlotAndSide(sourceDiag, camera.Orientation()).first;
                            const int secondarySlot = primarySlot == 6 ? 7 : 6;
                            const std::uint16_t primaryPattern = WallPattern(diagOwner, primarySlot);
                            const std::uint16_t secondaryPattern = WallPattern(diagOwner, secondarySlot);
                            pattern = primaryPattern != 0 ? primaryPattern : secondaryPattern;
                            int diagSubX, diagSubY;
                            if (sourceDiag == 0x10) {
                                diagSubX = primarySlot == 6 ? 4 : 12;
                                diagSubY = primarySlot == 6 ? 4 : 12;
                            } else {
                                diagSubX = primarySlot == 6 ? 4 : 12;
                                diagSubY = primarySlot == 6 ? 12 : 4;
                            }
                            capRoom = RoomFor(patTileX, patTileY, diagSubX, diagSubY);
                        } else {
                            const auto [neighX, neighY] = spec.PatKind == 0 ? camera.SourceTile(spec.PatU - 1, spec.PatV) : camera.SourceTile(spec.PatU, spec.PatV - 1);
                            const auto [ownerX, ownerY, side] = EdgeOwner(patTileX, patTileY, neighX, neighY);
                            if (ownerX < 0 || ownerY < 0 || ownerX >= lotSize || ownerY >= lotSize || ownerX >= walls->Rows() || ownerY >= walls->Width()) return;
                            capLift = EdgeLift(patTileX, patTileY, neighX, neighY, wallLevel);
                            const auto edgeOwner = walls->Element(ownerX, ownerY);
                            if ((edgeOwner[0] & (side == 0 ? 1 : 2)) == 0) return;
                            sealCapTop = !isDown3 && (side == 0 ? CoveredByUpperSide0(ownerX, ownerY) || CoveredByGableSide(0, ownerX, ownerY)
                                                                : CoveredByUpperSide1(ownerX, ownerY) || CoveredByGableSide(1, ownerX, ownerY));
                            const auto patTile = walls->Element(patTileX, patTileY);
                            const int patternSlot = neighX < patTileX ? 4 : neighX > patTileX ? 7 : neighY < patTileY ? 5 : 6;
                            pattern = WallPattern(patTile, patternSlot);
                            const int sourceDirection = camera.SourceWallDirection(spec.PatKind);
                            int faceSubX, faceSubY;
                            switch (sourceDirection) {
                                case 0: faceSubX = 2; faceSubY = 8; break;
                                case 1: faceSubX = 8; faceSubY = 2; break;
                                case 2: faceSubX = 13; faceSubY = 8; break;
                                default: faceSubX = 8; faceSubY = 13; break;
                            }
                            capRoom = wallRooms && patTileX < wallRooms->Width && patTileY < wallRooms->Height
                                          ? std::optional<int>(wallRooms->RoomAtPosition(patTileX * 16 + faceSubX, patTileY * 16 + faceSubY))
                                          : (wallRooms ? std::optional<int>(wallRooms->RoomAt(patTileX, patTileY)) : std::nullopt);
                        }
                        const WallStyleArt capStyle = WallStyleArt::Base(1);
                        const int fullTexture = WallTexture(pattern, capStyle, spec.ArtFace, isDown3, 1, sealCapTop);
                        if (fullTexture < 0) return;
                        const int endTexture = WallStrip(fullTexture, spec.MedW, spec.Right);
                        const int depthSource = ArchitectureDepthFn(spec.ArtFace + 4, fullTexture);
                        const int depthTexture = WallStrip(depthSource, spec.MedW, spec.Right);
                        const float endAltitude = (Elevation(static_cast<float>(sourceX), static_cast<float>(sourceY)) + capLift) / 40.f + EntityTransform::StoryBase(wallLevel);
                        const auto endPoint = camera.ProjectCamera(static_cast<float>(spec.EndU), static_cast<float>(spec.EndV), endAltitude * 40);
                        const auto& rect = WallRectangles()[static_cast<std::size_t>(spec.ArtFace)];
                        const int stripX = spec.Right ? rect[2] - spec.MedW : 0;
                        const float spriteX = endPoint.X - 34 + static_cast<float>(rect[0]) + static_cast<float>(stripX);
                        const float spriteY = endPoint.Y - 158 + static_cast<float>(rect[1]);
                        const float depthBias = 0.01f + ((flags & 0xa0) != 0 ? 0.02f : 0.f) + (mixedDown ? 0.02f : 0.f);
                        const auto interval = camera.SpriteDepthCamera(static_cast<float>(spec.EndU) + depthBias, static_cast<float>(spec.EndV) + depthBias, endAltitude);
                        const auto CapZoom = [&](int zoom, float scale, int widthPx, const std::array<std::array<int, 4>, 4>& rects, int config) -> std::optional<ZoomImage> {
                            if ((zoom == 2 && !NearArt) || (zoom == 0 && !FarArt)) return std::nullopt;
                            const int full = WallTexture(pattern, capStyle, spec.ArtFace, isDown3, zoom, sealCapTop);
                            if (full < 0) return std::nullopt;
                            const auto& r = rects[static_cast<std::size_t>(spec.ArtFace)];
                            const float x = endPoint.X - 34 + static_cast<float>(r[0] + (spec.Right ? r[2] - widthPx : 0)) / scale;
                            const float y = endPoint.Y - 158 + static_cast<float>(r[1]) / scale;
                            const int strip = WallStrip(full, widthPx, spec.Right);
                            const int depthFull = ArchitectureDepthFn(config, full);
                            const int depthStrip = WallStrip(depthFull, widthPx, spec.Right);
                            return ZoomImage{strip, x - spriteX, y - spriteY, static_cast<float>(widthPx) / scale, static_cast<float>(r[3]) / scale, depthStrip};
                        };
                        SceneSprite sprite;
                        sprite.Texture = endTexture;
                        sprite.X = spriteX;
                        sprite.Y = spriteY;
                        sprite.Width = spec.MedW;
                        sprite.Height = rect[3];
                        sprite.Flip = false;
                        sprite.ObjectID = 0;
                        sprite.Depth = camera.DepthOrderCamera(static_cast<float>(spec.EndU) + depthBias, static_cast<float>(spec.EndV) + depthBias) - 0.5f;
                        sprite.Layer = 1;
                        sprite.DepthTexture = depthTexture;
                        sprite.DepthNear = interval.first;
                        sprite.DepthFar = interval.second;
                        sprite.Level = wallLevel;
                        sprite.Room = capRoom;
                        sprite.ArchitectureDepth = WallDepth{patTileX, patTileY, wallLevel, spec.ArtFace + 4};
                        sprite.Near = CapZoom(2, 2.f, spec.NearW, NearWallRectangles(), spec.ArtFace);
                        sprite.Far = CapZoom(0, 0.5f, spec.FarW, FarWallRectangles(), spec.ArtFace + 8);
                        sprites.push_back(std::move(sprite));
                    };
                    const auto AddJunction = [&](int sourceFlags, bool isDown4) {
                        if (sourceFlags == 0) return;
                        const int flags = camera.CameraJunction(sourceFlags);
                        const int rawFrame = JunctionFrames()[static_cast<std::size_t>(flags & 0xff)];
                        const int frameIndex = rawFrame == 0 || rawFrame == 255 ? -1 : rawFrame - 1;
                        if (frameIndex < 0) return;
                        const bool useDownSheet = isDown4 && (flags & 0x50) == 0;
                        const int texture = JunctionTexture(1, frameIndex, useDownSheet);
                        if (texture < 0) return;
                        const LotFoundation* wallStory = StoryFoundation(wallLevel);
                        const float floorAltitude = (Elevation(static_cast<float>(sourceX), static_cast<float>(sourceY)) +
                                                     (wallStory != nullptr ? wallStory->VertexLift(sourceX, sourceY) : 0.f)) / 40.f +
                                                    EntityTransform::StoryBase(wallLevel);
                        const float altitude = floorAltitude + (isDown4 ? 0.3f : EntityTransform::StoryHeight);
                        const auto corner = camera.CameraPoint(static_cast<float>(sourceX), static_cast<float>(sourceY));
                        const bool hasQuadrantMask = isDown4 && wallArtwork && wallArtwork->Find(ResourceType::Spr1, 6145) != nullptr;
                        const float depthBias = !hasQuadrantMask && (flags & 0x40) != 0 ? 0.5f : -0.5f;
                        const auto interval = camera.SpriteDepthCamera(corner.X + depthBias, corner.Y + depthBias, altitude);
                        const auto point = camera.ProjectCamera(corner.X, corner.Y, altitude * 40);
                        const auto JunctionDepth = [&](int zoom, int configuration, int art) -> int {
                            return isDown4 ? LoweredJunctionDepth(zoom, frameIndex, useDownSheet, configuration, art) : ArchitectureDepthFn(configuration, art);
                        };
                        const auto JunctionZoom = [&](int zoom, float scale, std::pair<int, int> destination, int configuration) -> std::optional<ZoomImage> {
                            if ((zoom == 2 && !NearArt) || (zoom == 0 && !FarArt)) return std::nullopt;
                            const int art = JunctionTexture(zoom, frameIndex, useDownSheet);
                            if (art < 0) return std::nullopt;
                            return ZoomImage{art, static_cast<float>(destination.first) / scale - static_cast<float>(JunctionOrigin.first),
                                             static_cast<float>(destination.second) / scale - static_cast<float>(JunctionOrigin.second), 64, 32,
                                             JunctionDepth(zoom, configuration, art)};
                        };
                        const int junctionRoom = wallRooms && sourceX >= 0 && sourceY >= 0 && sourceX < wallRooms->Width && sourceY < wallRooms->Height
                                                     ? static_cast<int>(wallRooms->RoomAt(sourceX, sourceY))
                                                     : (wallRooms ? static_cast<int>(RoomMap::NoRoom) : 1);
                        bool roofedJunction = false;
                        if (!isDown4 && prebuiltRoofCoverage) {
                            std::shared_ptr<LotRoofCoverage> levelRoofGrid;
                            if (prebuiltRoofCoverage->TryGetValue(wallLevel, levelRoofGrid)) roofedJunction = IsJunctionCoveredByRoof(levelRoofGrid.get(), sourceX, sourceY, sourceFlags);
                        }
                        SceneSprite sprite;
                        sprite.Texture = texture;
                        sprite.X = point.X - 32;
                        sprite.Y = point.Y - (isDown4 ? 15.f : 13.f);
                        sprite.Width = 64;
                        sprite.Height = 32;
                        sprite.Flip = false;
                        sprite.ObjectID = 0;
                        sprite.Depth = camera.DepthOrderCamera(corner.X, corner.Y) - 0.5f;
                        sprite.Layer = 1;
                        sprite.DepthTexture = JunctionDepth(1, 19, texture);
                        sprite.DepthNear = interval.first;
                        sprite.DepthFar = interval.second;
                        sprite.Level = wallLevel;
                        sprite.Room = junctionRoom;
                        sprite.Junction = WallJunction{sourceX, sourceY, wallLevel, sourceFlags, frameIndex, isDown4, roofedJunction};
                        sprite.Near = JunctionZoom(2, 2.f, {4, isDown4 ? 318 : 317}, 18);
                        sprite.Far = JunctionZoom(0, 0.5f, {1, 80}, 20);
                        sprites.push_back(std::move(sprite));
                    };
                    const auto [leftX, leftY] = camera.SourceTile(u - 1, v);
                    const auto [upX, upY] = camera.SourceTile(u, v - 1);
                    AddFace(0, leftX, leftY);
                    AddFace(1, upX, upY);
                    AddDiagonal();
                    const int rawDownJunction = downJunctions[static_cast<std::size_t>(sourceY * Size + sourceX)];
                    const int rawUpJunction = upJunctions[static_cast<std::size_t>(sourceY * Size + sourceX)];
                    const int downJunctionFlags = rawDownJunction != 0 ? camera.CameraJunction(rawDownJunction) : 0;
                    const int upJunctionFlags = rawUpJunction != 0 ? camera.CameraJunction(rawUpJunction) : 0;
                    AddVertexCap(upJunctionFlags, false, false, upJunctionFlags);
                    if (downJunctionFlags != 0) AddVertexCap(downJunctionFlags | upJunctionFlags, true, upJunctionFlags != 0, downJunctionFlags);
                    AddJunction(rawDownJunction, true);
                    const int rawTopJunction = topUpJunctions[static_cast<std::size_t>(sourceY * Size + sourceX)];
                    if (!(std::has_single_bit(static_cast<unsigned>(rawTopJunction)) && UpperWallMeetsVertex(sourceX, sourceY))) AddJunction(rawTopJunction, false);
                }
        }
        wallSpriteEnd = static_cast<int>(sprites.size());
    }
    if (cutawayDeltaOnly) {
        const std::function<Base::Json(const ExportedLotScene&)> buildJsonScene = [](const ExportedLotScene& scene) { return BuildJsonScene(scene); };
        auto delta = CommitCutawayDelta(kept, *retain, revision, directory, sprites, wallSpriteStart, wallSpriteEnd, textures, files, cutawayMask,
                                        wallAdjacentTiles, viewLevelWalls, cutawayWallPairs, cutawayDiagonalTiles, objectStyles, wallObjectKinds,
                                        wallObjectIds, savedDoors, cutawayTile, cutawayRooms, cutawaySim, cutawayZoom, raiseHoveredWalls,
                                        *exportedWallTextures, *exportedWallJunctionTextures, *exportedWallJunctionDepthTextures,
                                        *exportedWallDepthTextures, *exportedWallStripTextures, *exportedWallSplitTextures, buildJsonScene);
        if (!delta) return std::monostate{};
        return *delta;
    }

    [[maybe_unused]] const float mediumUnitHeight = static_cast<float>(std::sqrt(64 * 64 / 2.0) * std::cos(std::numbers::pi / 6));
    self->avatarGeometry = AvatarSceneGeometry::For(gameRoot, &registry);
    AvatarSceneGeometry& avatarGeometry = *self->avatarGeometry;
    [[maybe_unused]] auto& avatarParts = self->avatarParts;
    self->avatarVertexArena = animating && directAnimation && retain != nullptr ? &retain->AvatarVertices : nullptr;
    if (self->avatarVertexArena != nullptr) self->avatarVertexArena->BeginFrame();
    XPerson*& selectedPerson = self->selectedPerson;
    if (allowPlumbbob && world[SimulationGlobal::SimlessBuildMode] == 0) {
        const std::int16_t effectiveSelectedId = authoritativeSelectedPersonId ? *authoritativeSelectedPersonId : world[SimulationGlobal::SelectedPersonID];
        XPerson* byId = effectiveSelectedId > 0 ? dynamic_cast<XPerson*>(world.ObjectById(effectiveSelectedId)) : nullptr;
        if (byId != nullptr) {
            selectedPerson = byId;
        } else if (!authoritativeSelectedPersonId) {
            for (XObject* candidate : world.WalkOrder) {
                auto* flagged = dynamic_cast<XPerson*>(candidate);
                if (flagged != nullptr && (flagged->Flags & 2u) != 0) {
                    selectedPerson = flagged;
                    break;
                }
            }
        }
    }
    for (XObject* walkItem : world.WalkOrder) {
        if (dynamic_cast<XPerson*>(walkItem) != nullptr || (*walkItem)[ObjectData::Hidden] != 0) continue;
        if ((*walkItem)[ObjectData::ContainerId] == 0 && (*walkItem)[ObjectData::ParentId] == 0) continue;
        const std::uint32_t walkGuid = static_cast<std::uint32_t>(walkItem->TypeRecord ? walkItem->TypeRecord->Key : 0);
        if (walkGuid == 0 || !avatarGeometry.HasHandPropMesh(walkGuid)) continue;
        XObject* holderObject = SceneExporter::ContainmentParent(world, *walkItem);
        if (holderObject == nullptr && (*walkItem)[ObjectData::ContainerId] != 0) holderObject = world.ObjectById((*walkItem)[ObjectData::ContainerId]);
        auto* holder = dynamic_cast<XPerson*>(holderObject);
        if (holder == nullptr) continue;
        if (!self->heldPropGuidsByPerson) self->heldPropGuidsByPerson.emplace();
        auto* list = self->heldPropGuidsByPerson->Find(holder->Id);
        if (list == nullptr) {
            self->heldPropGuidsByPerson->Set(holder->Id, std::vector<std::uint32_t>{});
            list = self->heldPropGuidsByPerson->Find(holder->Id);
        }
        list->push_back(walkGuid);
    }
    if (!lotThumbnail) {
        for (XObject* walkEntry : world.WalkOrder) {
            auto* person = dynamic_cast<XPerson*>(walkEntry);
            if (person == nullptr) continue;
            if (world.OffLotTransit.IsHiddenVehiclePassenger(person->Id)) continue;
            const bool visibleOnStairs = person->Position.Height == LotGeometry::OffsetLevel(viewLevel, 1) && (*person)[PersonData::WalkingUpStairs] != 0;
            if (person->Position.X < 0 || person->Position.Y < 0 || person->Position.Height < 1 ||
                (Hidden(person->Position.Height) && !visibleOnStairs) || (*person)[ObjectData::Hidden] != 0)
                continue;
            if (hideInteriorPeople && SceneExporter::IsPersonHiddenBehindClosedRoof(world, *person)) continue;
            self->BuildAvatar(*person);
        }
    }
    world.HeadSeekGeometryResolver = [st](XPerson* actor, XObject* target) -> std::optional<HeadSeekGeometry> {
        HeadSeekClosure& c = *st;
        AvatarSceneGeometry& geometry = *c.avatarGeometry;
        if (actor->AnimatorHeadSeekRegistrationsAvailable.has_value() && !*actor->AnimatorHeadSeekRegistrationsAvailable) return std::nullopt;
        try {
            c.BuildAvatar(*actor, true, true);
        } catch (const Base::InvalidDataException&) {
            geometry.ClearHeadSeekRegistrations(actor);
            c.missingResources.Add("sim:" + std::to_string(actor->Id) + ":head-seek-pose");
            return std::nullopt;
        } catch (const SimsEngine::Formats::ResourceFormatException&) {
            geometry.ClearHeadSeekRegistrations(actor);
            c.missingResources.Add("sim:" + std::to_string(actor->Id) + ":head-seek-pose");
            return std::nullopt;
        } catch (const Base::ArgumentException&) {
            geometry.ClearHeadSeekRegistrations(actor);
            c.missingResources.Add("sim:" + std::to_string(actor->Id) + ":head-seek-pose");
            return std::nullopt;
        }
        if ((actor->AnimatorHeadSeekRegistrationsAvailable.has_value() && !*actor->AnimatorHeadSeekRegistrationsAvailable)) return std::nullopt;
        const auto actorRegistration = geometry.HeadSeekRegistration(actor);
        if (!actorRegistration) return std::nullopt;
        const auto headFakeRegistration = geometry.HeadFakeRegistration(actor);
        if (!headFakeRegistration) return std::nullopt;

        Base::Vector2 targetPoint;
        if (auto* targetPerson = dynamic_cast<XPerson*>(target)) {
            if (actor != targetPerson) {
                try {
                    c.BuildAvatar(*targetPerson, true, true);
                } catch (const Base::InvalidDataException&) {
                    geometry.ClearHeadSeekRegistrations(targetPerson);
                    c.missingResources.Add("sim:" + std::to_string(targetPerson->Id) + ":head-seek-pose");
                    return std::nullopt;
                } catch (const SimsEngine::Formats::ResourceFormatException&) {
                    geometry.ClearHeadSeekRegistrations(targetPerson);
                    c.missingResources.Add("sim:" + std::to_string(targetPerson->Id) + ":head-seek-pose");
                    return std::nullopt;
                } catch (const Base::ArgumentException&) {
                    geometry.ClearHeadSeekRegistrations(targetPerson);
                    c.missingResources.Add("sim:" + std::to_string(targetPerson->Id) + ":head-seek-pose");
                    return std::nullopt;
                }
            }
            const auto targetRegistration = geometry.HeadSeekRegistration(targetPerson);
            if (!targetRegistration) return std::nullopt;
            targetPoint = Base::Vector2(targetRegistration->X, targetRegistration->Z);
        } else {
            // HeadSeekGeometry uses avatar (X, Z) = lot (Y, X).
            c.objectPositions.clear();
            c.resolvingContainment.clear();
            const Base::Vector3 targetPosition = c.ObjectPosition(*target);
            targetPoint = Base::Vector2(targetPosition.Y, targetPosition.X);
        }
        return HeadSeekGeometry{Base::Vector2(actorRegistration->X, actorRegistration->Z), Base::Vector2(headFakeRegistration->X, headFakeRegistration->Z),
                                targetPoint};
    };
    ShadowedObjectTiles shadowedObjectTiles;
    const std::uint32_t traceSpriteGuid = [] {
        const char* text = std::getenv("SIMS_NATIVE_TRACE_SPRITE_GUID");
        if (text == nullptr) return 0u;
        char* end = nullptr;
        const unsigned long parsed = std::strtoul(text, &end, 16);
        return end != text && *end == '\0' ? static_cast<std::uint32_t>(parsed) : 0u;
    }();
    std::set<std::tuple<std::int16_t, std::uint16_t, int>> tracedSpriteResources;
    const auto Hex8 = [](std::uint32_t value) {
        char text[16];
        std::snprintf(text, sizeof text, "%08x", value);
        return std::string(text);
    };

    const bool useSubTickCache = animating && directAnimation && subTickAlpha > 0.f && updates == kept.LastAnimatedUpdates &&
                                 kept.CachedNonCarriedObjectSprites && kept.CachedSubTickLights && kept.CachedSubTickWindows;
    std::optional<std::vector<VoxelStamp>> voxelStampsStore;
    if (!useSubTickCache && includeVoxelMap && !lotThumbnail) {
        voxelStampsStore.emplace();
        voxelStampsStore->reserve(kept.CachedVoxelStamps ? kept.CachedVoxelStamps->size() : 64);
    }
    std::vector<VoxelStamp>* const voxelStamps = voxelStampsStore ? &*voxelStampsStore : nullptr;
    Base::HashSet<std::int16_t> ownDynamicShadowIds;
    Base::HashSet<std::int16_t>& dynamicShadowIds = animating ? kept.DynamicShadowObjectIds : ownDynamicShadowIds;
    const Base::Dictionary<std::int16_t, std::tuple<int, int, int>>* const prevObjectPositions = animating ? &kept.LastObjectPositions : nullptr;
    std::optional<Base::Dictionary<std::int16_t, std::tuple<int, int, int>>> nextObjectPositions;
    if (!useSubTickCache) nextObjectPositions.emplace();
    const int spriteVariant = animating ? cachedSpriteVariant : (spriteModifier ? spriteModifier->SpriteVariant() : 0);
    std::optional<PluginSpriteOverrides> ownSpriteOverrides;
    if (!animating && spriteVariant != 0) {
        ownSpriteOverrides = BuildPluginSpriteOverrides(
            lot, world, registry, camera, lotSize, spriteModifier.get(), [self](XObject& entity) { return self->ObjectPosition(entity); },
            [](const XObject* entity) { return IsHierarchyContained(entity); });
    }
    const PluginSpriteOverrides* spriteOverrides =
        !animating ? (ownSpriteOverrides ? &*ownSpriteOverrides : nullptr) : (spriteVariant != 0 && kept.SpriteOverrides ? &*kept.SpriteOverrides : nullptr);
    std::optional<Base::HashSet<std::int16_t>> ownModifiedSpriteIds;
    const Base::HashSet<std::int16_t>* modifiedSpriteIds = nullptr;
    if (!animating && spriteOverrides != nullptr) {
        ownModifiedSpriteIds.emplace();
        for (const auto& [key, unused] : *spriteOverrides) {
            (void)unused;
            ownModifiedSpriteIds->Add(std::get<0>(key));
        }
        modifiedSpriteIds = &*ownModifiedSpriteIds;
    } else if (animating && spriteVariant != 0) {
        modifiedSpriteIds = kept.ModifiedSpriteObjectIds ? &*kept.ModifiedSpriteObjectIds : nullptr;
    }

    const auto ResolveSubtileRoom = [&](const RoomMap* map, float tileX, float tileY, const XObject* entity = nullptr) -> std::optional<int> {
        if (tileX < 1.f || tileY < 1.f || tileX >= static_cast<float>(lotSize) - 1.f || tileY >= static_cast<float>(lotSize) - 1.f) return RoomMap::NoRoom;
        if (map == nullptr) return std::nullopt;
        const int room = map->RoomAtPosition(std::clamp(static_cast<int>(tileX * 16.f), 0, map->Width * 16 - 1),
                                             std::clamp(static_cast<int>(tileY * 16.f), 0, map->Height * 16 - 1));
        if (room == RoomMap::NoRoom && entity != nullptr && entity->RoomWord84() >= 0 && entity->RoomWord84() != RoomMap::NoRoom) return entity->RoomWord84();
        return room;
    };
    const auto RoomMapAt = [&](int level) -> const RoomMap* {
        std::shared_ptr<RoomMap> map;
        return world.LotRoomMaps.TryGetValue(level, map) ? map.get() : nullptr;
    };

    const auto EmitObject = [&](const ObjectEntry& entry, std::uint32_t guid, std::int16_t id, float tileX, float tileY, int level, int direction,
                                std::int16_t graphic = 0, const std::vector<std::int16_t>* dynamicSpriteFlags = nullptr, XObject* source = nullptr,
                                bool isDynamicShadow = false, bool suppressVoxelStamp = false,
                                const std::optional<Base::Vector3>& explicitOrigin = std::nullopt, bool visualHidden = false) {
        const Base::Vector3 origin =
            explicitOrigin ? *explicitOrigin
            : source == nullptr
                ? Base::Vector3(tileX, tileY, EntityTransform::StoryBase(level) + (ClampedElevation(tileX + 0.5f, tileY + 0.5f) + Lift(tileX, tileY, level)) / 40)
                : self->ObjectPosition(*source);
        const bool contained = IsHierarchyContained(source);
        const RoomMap* objectRooms = RoomMapAt(level);
        const std::optional<int> subtileRoom = ResolveSubtileRoom(objectRooms, origin.X, origin.Y, source);
        const int shadowLightByte = TileSpriteLightByte(subtileRoom);
        const bool shadowHidden = source != nullptr && ((*source)[ObjectData::Flags] & 4) != 0;
        const int effectiveSpriteVariant = modifiedSpriteIds != nullptr && modifiedSpriteIds->Contains(id) ? spriteVariant : 0;
        int effectiveBuildModeType = entry.Definition[ObjdField::BuildModeType];
        if ((effectiveBuildModeType == 0 || effectiveBuildModeType == 0xffff) && entry.Definition[ObjdField::MasterId] != 0) {
            const auto alternative = registry.FindAlternativeType(entry);
            effectiveBuildModeType = alternative ? alternative->Definition[ObjdField::BuildModeType] : 0;
        }
        const bool isPortalOrWindow = effectiveBuildModeType == 1 || effectiveBuildModeType == 2 || effectiveBuildModeType == 7 ||
                                      entry.Definition[ObjdField::WallStyle] != 0 || (source != nullptr && SceneLighting::IsWindow(*source));
        if (voxelStamps != nullptr && !shadowHidden && !suppressVoxelStamp && LotGeometry::IsBasement(level) == viewingBasement &&
            entry.Definition[ObjdField::Type] != 2 && !isPortalOrWindow) {
            const std::uint16_t selGraphic = SelectedGraphic(static_cast<std::uint16_t>(entry.Definition[ObjdField::BaseGraphic]), graphic);
            const bool isBuildFoliage = effectiveBuildModeType == 4;
            const bool isBuyPlant = !isBuildFoliage && entry.Definition[ObjdField::RoomSort] != 0 &&
                                    (entry.Definition[ObjdField::FunctionFlags] & 0x20) != 0 && (entry.Definition[ObjdField::FunctionSubsort] & 0x04) != 0;
            const float groundAoScale = FanSeasons::IsSnowDrift(entry.Guid()) ? 0.f : isBuildFoliage ? 0.90f : isBuyPlant ? 0.65f : 1.f;
            VoxelStamp stamp;
            stamp.File = entry.File.get();
            stamp.GroupId = selGraphic;
            stamp.Definition = &entry.Definition;
            stamp.Direction = direction;
            if (dynamicSpriteFlags != nullptr) stamp.DynamicSpriteFlags = *dynamicSpriteFlags;
            stamp.OriginX = origin.X;
            stamp.OriginY = origin.Y;
            stamp.OriginZ = origin.Z;
            stamp.Level = level;
            stamp.GroundAoScale = groundAoScale;
            stamp.IsFoliage = isBuildFoliage;
            voxelStamps->push_back(std::move(stamp));
        }
        if (visualHidden) return;
        const bool litLightSource = source != nullptr && (*source)[ObjectData::LightingContribution0100] != 0;
        ObjectSpriteCacheKey cacheKey;
        const bool canCacheObject = source != nullptr && !explicitOrigin && traceSpriteGuid == 0 && (animating || retain != nullptr);
        const std::optional<std::vector<std::int16_t>> flagsOptional =
            dynamicSpriteFlags != nullptr ? std::optional<std::vector<std::int16_t>>(*dynamicSpriteFlags) : std::nullopt;
        if (canCacheObject) {
            cacheKey.Guid = guid;
            cacheKey.OriginX = origin.X;
            cacheKey.OriginY = origin.Y;
            cacheKey.OriginZ = origin.Z;
            cacheKey.Level = level;
            cacheKey.Direction = direction;
            cacheKey.Graphic = graphic;
            cacheKey.Contained = contained;
            cacheKey.ShadowHidden = shadowHidden;
            cacheKey.Lit = litLightSource;
            cacheKey.SubtileRoom = subtileRoom.value_or(-1);
            cacheKey.RoomLightByte = shadowLightByte;
            cacheKey.CameraOrientation = camera.Orientation();
            cacheKey.SpriteVariant = effectiveSpriteVariant;
            cacheKey.DynamicShadow = isDynamicShadow;
            const CachedObjectSprites* cachedObj = kept.ObjectSprites.Find(id);
            if (cachedObj != nullptr && cachedObj->Key == cacheKey && DynamicFlagsSequenceEqual(cachedObj->DynamicFlags, flagsOptional)) {
                const auto& cachedSprites = cachedObj->Sprites;
                bool hasCachedShadow = false;
                for (const auto& cached : cachedSprites) {
                    if (cached.FloorShadow) {
                        hasCachedShadow = true;
                        break;
                    }
                }
                if (!hasCachedShadow ||
                    shadowedObjectTiles.Add(std::make_tuple(level, static_cast<int>(std::floor(origin.X)), static_cast<int>(std::floor(origin.Y))))) {
                    sprites.insert(sprites.end(), cachedSprites.begin(), cachedSprites.end());
                } else {
                    for (const auto& cs : cachedSprites) {
                        sprites.push_back(cs);
                        if (cs.FloorShadow) {
                            sprites.back().FloorShadow.reset();
                            sprites.back().FloorShadowNear.reset();
                            sprites.back().FloorShadowFar.reset();
                        }
                    }
                }
                return;
            }
        }
        const std::size_t emitStart = sprites.size();
        const std::uint16_t baseGraphic = static_cast<std::uint16_t>(entry.Definition[ObjdField::BaseGraphic]);
        const std::uint16_t selectedGraphic = SelectedGraphic(baseGraphic, graphic);
        const auto* groupChunk = entry.File->Find(ResourceType::Dgrp, selectedGraphic);
        if (groupChunk == nullptr) {
            missingResources.Add("object:" + std::to_string(id) + ":guid:" + Hex8(guid) + ":dgrp:" + std::to_string(selectedGraphic));
            return;
        }
        std::shared_ptr<const DrawGroup> group;
        try {
            group = CachedGroup(*entry.File, *groupChunk);
        } catch (const SimsEngine::Formats::ResourceFormatException&) {
            missingResources.Add("object:" + std::to_string(id) + ":guid:" + Hex8(guid) + ":dgrp-read:" + std::to_string(selectedGraphic));
            return;
        }
        const DrawGroupImage* image = SelectedImage(*group, direction, camera.Orientation());
        if (image == nullptr) {
            missingResources.Add("object:" + std::to_string(id) + ":guid:" + Hex8(guid) + ":image:" + std::to_string(selectedGraphic) + ":direction:" +
                                 std::to_string(direction) + ":rotation:" + std::to_string(camera.Orientation()));
            return;
        }
        const DrawGroupImage* nearImage = NearArt ? SelectedImage(*group, direction, camera.Orientation(), 3) : nullptr;
        const DrawGroupImage* farImage = FarArt ? SelectedImage(*group, direction, camera.Orientation(), 1) : nullptr;
        // Sizes only: the pixels are read where a texture has yet to be made from them.
        const auto ReadPart = [&](const DrawGroupSprite& part, bool report) {
            return ReadDgrpPart(*entry.File, part, id, report ? &missingResources : nullptr, true);
        };
        const auto PartTexture = [&](const DrawGroupSprite& part, int width, int height, int paletteId,
                                     const std::vector<std::uint8_t>* overrideRgba = nullptr, int stageTag = 0) -> int {
            const bool doubleAlpha = (part.Flags & 0x10) != 0;
            const int spriteKey = part.SpriteId | (doubleAlpha ? 0x1000000 : 0) | (stageTag << 25);
            const SpriteKey key{guid, spriteKey, part.Frame};
            int existing = 0;
            if (FindSpriteTexture(spriteTextures, &Kept::SpriteTextures, &Kept::RetiredTextures, key, existing)) return existing;
            ByteArray bytes;
            if (overrideRgba != nullptr) {
                bytes = std::make_shared<const std::vector<std::uint8_t>>(*overrideRgba);
            } else {
                const DgrpPart pixels = ReadDgrpPart(*entry.File, part, id, nullptr);
                bytes = GetPartRgbaBytes(*entry.File, part, pixels.Frame, pixels.Legacy, width, height, paletteId);
            }
            if (!bytes) return -1;
            const std::string stageSuffix = stageTag > 0 ? "-f" + std::to_string(stageTag) : "";
            const std::string baseName = "sprite-" + Hex8(guid) + "-" + std::to_string(part.SpriteId) + "-" + std::to_string(part.Frame) + stageSuffix + ".rgba";
            const std::string name = doubleAlpha && (files.ContainsKey(baseName) || carried.Contains(baseName))
                                         ? "sprite-" + Hex8(guid) + "-" + std::to_string(part.SpriteId) + "-" + std::to_string(part.Frame) + stageSuffix + "-a2.rgba"
                                         : baseName;
            const int texture = static_cast<int>(textures.size());
            textures.push_back(StoreArt(files, name, width, height, "rgba", bytes, PaletteArt && overrideRgba == nullptr));
            spriteTextures.Set(key, texture);
            return texture;
        };
        const auto PartDepth = [&](const DrawGroupSprite& part, const DepthFrame* frame, int width, int height,
                                   const std::vector<std::uint8_t>* overrideDepth = nullptr, int stageTag = 0, float zoom = 1.f) -> std::optional<int> {
            if (frame == nullptr) return std::nullopt;
            const SpriteKey key{guid, part.SpriteId | (stageTag << 25), part.Frame};
            int existing = 0;
            if (FindSpriteTexture(spriteDepthTextures, &Kept::SpriteDepthTextures, &Kept::RetiredDepthTextures, key, existing)) return existing;
            const bool drift = FanSeasons::IsSnowDrift(guid);
            const DgrpPart pixels = overrideDepth == nullptr || drift ? ReadDgrpPart(*entry.File, part, id, nullptr) : DgrpPart{};
            ByteArray depthBytes = overrideDepth != nullptr ? std::make_shared<const std::vector<std::uint8_t>>(*overrideDepth)
                                                            : GetPartDepthBytes(*entry.File, part, *pixels.Frame);
            if (drift)
                depthBytes = std::make_shared<const std::vector<std::uint8_t>>(
                    FanSeasons::LevelSnowDrift(*depthBytes, pixels.Frame->Alpha, width, height, zoom));
            const std::string stageSuffix = stageTag > 0 ? "-f" + std::to_string(stageTag) : "";
            const std::string depthName =
                "sprite-depth-" + Hex8(guid) + "-" + std::to_string(part.SpriteId) + "-" + std::to_string(part.Frame) + stageSuffix + ".depth8";
            const int depthIndex = static_cast<int>(textures.size());
            textures.push_back(StoreArt(files, depthName, width, height, "depth8", depthBytes));
            spriteDepthTextures.Set(key, depthIndex);
            return depthIndex;
        };
        bool emittedAnySprite = false;
        bool objectEmittedShadow = false;
        for (std::size_t index = 0; index < image->Sprites.size(); index++) {
            const DrawGroupSprite& sprite = image->Sprites[index];
            if (!DynamicSpriteVisible(sprite.SpriteId, entry.Definition[ObjdField::DynamicSpritesBaseId], entry.Definition[ObjdField::NumDynamicSprites],
                                      dynamicSpriteFlags))
                continue;
            const DgrpPart part = ReadPart(sprite, true);
            const DepthFrame* frame = part.Frame;
            const IndexedFrame* legacy = part.Legacy;
            const int width = part.Width, height = part.Height, paletteId = part.PaletteId;
            if (frame == nullptr && legacy == nullptr) continue;
            if (!FrameHasPixels(width, height)) continue;
            const SimsNative::Plugins::PluginObjectSpriteOverride* spriteOverride = nullptr;
            if (spriteOverrides != nullptr) spriteOverride = spriteOverrides->Find({id, static_cast<int>(index)});
            const int stageTag = spriteOverride != nullptr ? spriteVariant : 0;
            const int texture = PartTexture(sprite, width, height, paletteId, spriteOverride != nullptr ? &spriteOverride->MediumRgba : nullptr, stageTag);
            if (texture < 0) continue;
            const std::optional<int> depthTexture =
                PartDepth(sprite, frame, width, height,
                          spriteOverride != nullptr && spriteOverride->MediumDepth ? &*spriteOverride->MediumDepth : nullptr, stageTag);
            const auto [offsetX, offsetY] = RotateCardinalOffset(direction, sprite.Offset2, sprite.Offset3);
            const Base::Vector3 offset(offsetX, offsetY, sprite.Offset1);
            const auto point = camera.Project(origin.X + offset.X / 16, origin.Y + offset.Y / 16, origin.Z * 40);
            // Omit SPR2 frame origin offsets here; DGRP sprite.X/Y already include the part pivot.
            const int spriteX = static_cast<int>(point.X + static_cast<float>(sprite.X));
            const int spriteY = static_cast<int>(point.Y - offset.Z / 5 * mediumUnitHeight - static_cast<float>(height) + static_cast<float>(sprite.Y));
            // DGRP zoom part offsets (other.X/Y) are already in zoom-native pixels.
            const auto Zoom = [&](const DrawGroupImage* zoomed, float scale, const std::vector<std::uint8_t>* zoomRgbaOverride,
                                  const std::vector<std::uint8_t>* zoomDepthOverride) -> std::optional<ZoomImage> {
                if (zoomed == nullptr || index >= zoomed->Sprites.size()) return std::nullopt;
                if (zoomed->Sprites.size() != image->Sprites.size() && index != 0) return std::nullopt;
                const DrawGroupSprite& other = zoomed->Sprites[index];
                if ((other.Flags & 1) != (sprite.Flags & 1)) return std::nullopt;
                const DgrpPart otherPart = ReadPart(other, false);
                if (otherPart.Frame == nullptr && otherPart.Legacy == nullptr) return std::nullopt;
                if ((otherPart.Frame != nullptr) != (frame != nullptr)) return std::nullopt;
                if (!FrameHasPixels(otherPart.Width, otherPart.Height)) return std::nullopt;
                const int useStageTag = zoomRgbaOverride != nullptr ? stageTag : 0;
                const int otherTexture = PartTexture(other, otherPart.Width, otherPart.Height, otherPart.PaletteId,
                                                     zoomRgbaOverride, useStageTag);
                if (otherTexture < 0) return std::nullopt;
                const std::optional<int> otherDepth = PartDepth(other, otherPart.Frame, otherPart.Width, otherPart.Height, zoomDepthOverride, useStageTag, scale);
                if (otherDepth.has_value() != depthTexture.has_value()) return std::nullopt;
                const float zoomedX = static_cast<float>(static_cast<int>(scale * point.X + static_cast<float>(other.X))) / scale;
                const float zoomedY =
                    static_cast<float>(static_cast<int>(scale * (point.Y - offset.Z / 5 * mediumUnitHeight) - static_cast<float>(otherPart.Height) +
                                                        static_cast<float>(other.Y))) /
                    scale;
                return ZoomImage{otherTexture, zoomedX - static_cast<float>(spriteX), zoomedY - static_cast<float>(spriteY),
                                 static_cast<float>(otherPart.Width) / scale, static_cast<float>(otherPart.Height) / scale, otherDepth};
            };
            const std::pair<float, float> depth = depthTexture ? SpriteDepth(camera, origin, offset) : std::pair<float, float>{0.f, 0.f};
            const float sortDepth = camera.DepthOrder(origin.X + offset.X / 16, origin.Y + offset.Y / 16) + 0.001f * origin.Z + (contained ? 0.01f : 0.f);
            if (traceSpriteGuid != 0 && guid == traceSpriteGuid && tracedSpriteResources.insert({id, selectedGraphic, direction}).second) {
                std::fprintf(stderr,
                             "SPRITE_TRACE guid=%08x id=%d graphic=%d dgrp=%d direction=%d camera=%d contained=%d origin=%.9g,%.9g,%.9g "
                             "rotatedOffset=%.9g,%.9g,%.9g sortDepth=%.9g near=%.9g far=%.9g\n",
                             guid, id, selectedGraphic, groupChunk->Id, direction, camera.Orientation(), contained ? 1 : 0, origin.X, origin.Y, origin.Z,
                             offset.X, offset.Y, offset.Z, sortDepth, depth.first, depth.second);
            }
            // DGRP flag 0x4 = unlit; BuildModeType 7 = pool attachment (room 65534); house 99 = cloud lot.
            const bool unlitSprite = (sprite.Flags & 4) != 0 || house == 99 || (litLightSource && entry.Definition[ObjdField::Type] != 8);
            const std::optional<int> room = unlitSprite ? std::nullopt : effectiveBuildModeType == 7 ? std::optional<int>(65534) : subtileRoom;
            std::optional<int> shadowId = ShadowId(entry, *shadowParts);
            if (shadowId) {
                const int turns = (((direction & 7) / 2) + camera.Orientation()) & 3;
                shadowId = RotateShadowId(*shadowId, turns);
            }
            const std::int16_t shadowBrightness = static_cast<std::int16_t>(entry.Definition[ObjdField::ShadowBrightness]);
            const bool attachShadow = !emittedAnySprite;
            emittedAnySprite = true;
            const auto FloorShadow = [&](int zoom) -> std::optional<ZoomImage> {
                if (!attachShadow || !shadowId || contained || shadowHidden || entry.Definition[ObjdField::Type] == 2 || entry.Definition[ObjdField::Type] == 9)
                    return std::nullopt;
                const float altitude = EntityTransform::StoryBase(level) + (Elevation(origin.X + 0.5f, origin.Y + 0.5f) + Lift(origin.X, origin.Y, level)) / 40.f;
                auto absolute = FloorShadowAtFn(shadowId, shadowBrightness, shadowLightByte, zoom, origin.X, origin.Y, altitude);
                if (!absolute) return std::nullopt;
                absolute->X = absolute->X - static_cast<float>(spriteX);
                absolute->Y = absolute->Y - static_cast<float>(spriteY);
                return absolute;
            };
            const auto fsMed = FloorShadow(2);
            const auto fsNear = FloorShadow(3);
            const auto fsFar = FloorShadow(1);
            if (fsMed) objectEmittedShadow = true;
            SceneSprite emitted;
            emitted.Texture = texture;
            emitted.X = static_cast<float>(spriteX);
            emitted.Y = static_cast<float>(spriteY);
            emitted.Width = width;
            emitted.Height = height;
            emitted.Flip = (sprite.Flags & 1) != 0;
            emitted.ObjectID = id;
            emitted.Depth = sortDepth;
            emitted.Layer = 1;
            emitted.DepthTexture = depthTexture;
            if (depthTexture) {
                emitted.DepthNear = depth.first;
                emitted.DepthFar = depth.second;
            }
            emitted.Level = level;
            emitted.Room = room;
            if (NearArt)
                emitted.Near = Zoom(nearImage, 2.f, spriteOverride != nullptr && spriteOverride->NearRgba ? &*spriteOverride->NearRgba : nullptr,
                                    spriteOverride != nullptr && spriteOverride->NearDepth ? &*spriteOverride->NearDepth : nullptr);
            if (FarArt)
                emitted.Far = Zoom(farImage, 0.5f, spriteOverride != nullptr && spriteOverride->FarRgba ? &*spriteOverride->FarRgba : nullptr,
                                   spriteOverride != nullptr && spriteOverride->FarDepth ? &*spriteOverride->FarDepth : nullptr);
            emitted.Shadow = shadowId;
            emitted.ShadowBrightness = shadowBrightness;
            emitted.FloorShadow = fsMed;
            emitted.FloorShadowNear = fsNear;
            emitted.FloorShadowFar = fsFar;
            if (isDynamicShadow) emitted.DynamicShadow = true;
            sprites.push_back(std::move(emitted));
        }
        if (canCacheObject) {
            CachedObjectSprites cached;
            cached.Key = cacheKey;
            if (dynamicSpriteFlags != nullptr && !dynamicSpriteFlags->empty()) cached.DynamicFlags = *dynamicSpriteFlags;
            cached.Sprites.assign(sprites.begin() + static_cast<std::ptrdiff_t>(emitStart), sprites.end());
            kept.ObjectSprites.Set(id, std::move(cached));
        }
        if (objectEmittedShadow &&
            !shadowedObjectTiles.Add(std::make_tuple(level, static_cast<int>(std::floor(origin.X)), static_cast<int>(std::floor(origin.Y))))) {
            for (std::size_t k = emitStart; k < sprites.size(); k++) {
                if (sprites[k].FloorShadow) {
                    sprites[k].FloorShadow.reset();
                    sprites[k].FloorShadowNear.reset();
                    sprites[k].FloorShadowFar.reset();
                }
            }
        }
    };
    const auto EmitRuntimeSlotSprites = [&](XObject& owner, const std::optional<Base::Vector3>& attachmentAnchor = std::nullopt) {
        constexpr int FliesSpriteId = 508;
        const auto source = world.GlobalSprites;
        if (!source || owner.RuntimeSlots.empty()) return;
        const std::uint32_t guid = static_cast<std::uint32_t>(owner.TypeRecord ? owner.TypeRecord->Key : 0);
        (void)guid;
        const Base::Vector3 origin = attachmentAnchor ? *attachmentAnchor : self->ObjectPosition(owner);
        const float tileX = origin.X;
        const float tileY = origin.Y;
        const float altitude = origin.Z;
        const bool contained = !attachmentAnchor && IsHierarchyContained(&owner);
        int effectiveLevel;
        if (owner.Position.Height >= 1) {
            effectiveLevel = owner.Position.Height;
        } else {
            XObject* parentOwner = ContainmentParent(world, owner);
            if (parentOwner == nullptr && owner[ObjectData::ContainerId] != 0) parentOwner = world.ObjectById(owner[ObjectData::ContainerId]);
            effectiveLevel = parentOwner != nullptr && parentOwner->Position.Height >= 1 ? parentOwner->Position.Height : 1;
        }
        const auto point = camera.Project(tileX, tileY, altitude * 40);
        const RoomMap* roomMap = RoomMapAt(effectiveLevel);
        const std::optional<int> room = house == 99 ? std::nullopt : ResolveSubtileRoom(roomMap, tileX, tileY, &owner);
        for (std::size_t slotIndex = 0; slotIndex < owner.RuntimeSlots.size(); slotIndex++) {
            const auto& slot = owner.RuntimeSlots[slotIndex];
            if (slot->ReadWord(0x10) == 0) continue;
            if (auto* person = dynamic_cast<XPerson*>(&owner)) {
                const bool isSelectedPerson = (person->Flags & 2u) != 0 || world[SimulationGlobal::SelectedPersonID] == person->Id;
                if (slot->ReadWord(0x38) == 0 && !isSelectedPerson) continue;
            }
            const int spriteId = slot->ReadWord(0x14);
            const float rawSlotX = std::bit_cast<float>(static_cast<std::int32_t>(slot->ReadWord(0x00)));
            const float rawSlotY = std::bit_cast<float>(static_cast<std::int32_t>(slot->ReadWord(0x04)));
            const float rawSlotZ = std::bit_cast<float>(static_cast<std::int32_t>(slot->ReadWord(0x08)));
            const float slotX = Base::IsFinite(rawSlotX) ? rawSlotX : 0.f;
            const float slotY = Base::IsFinite(rawSlotY) ? rawSlotY : 0.f;
            const float slotZ = Base::IsFinite(rawSlotZ) ? rawSlotZ : 0.f;
            const auto [rotSlotX, rotSlotY] =
                attachmentAnchor ? std::pair<float, float>{slotX, slotY} : RotateCardinalOffset(owner[ObjectData::Direction], slotX, slotY);
            const auto slotPoint = rotSlotX == 0.f && rotSlotY == 0.f ? point : camera.Project(tileX + rotSlotX / 16.f, tileY + rotSlotY / 16.f, altitude * 40.f);

            const auto EmitSprite = [&](int resourceId, int frameIndex, const std::string& kind, float depthLayer = 0.f,
                                        std::optional<int> nearFrameIndex = std::nullopt) -> bool {
                if (resourceId <= 0 || resourceId > 0xffff) return false;
                const auto* chunk = source->Find(ResourceType::Spr1, static_cast<std::uint16_t>(resourceId));
                const std::string slotPrefix = "runtime-slot:" + std::to_string(owner.Id) + ":" + kind + ":" + std::to_string(resourceId);
                if (chunk == nullptr) {
                    missingResources.Add(slotPrefix + ":chunk-absent");
                    return false;
                }
                std::shared_ptr<const Sprite> art;
                try {
                    art = CachedSprite(*source, *chunk);
                } catch (const SimsEngine::Formats::ResourceFormatException&) {
                    missingResources.Add(slotPrefix + ":read");
                    return false;
                }
                const auto& artFrames = art->Frames();
                if (frameIndex < 0 || frameIndex >= static_cast<int>(artFrames.size())) {
                    missingResources.Add(slotPrefix + ":frame:" + std::to_string(frameIndex) + ":frames:" + std::to_string(artFrames.size()));
                    return false;
                }
                const IndexedFrame& frame = artFrames[static_cast<std::size_t>(frameIndex)];
                if (!FrameHasPixels(frame.Width, frame.Height)) return false;
                const bool isWorldSprite = resourceId == FliesSpriteId;
                const auto UploadRuntimeSlotFrame = [&](const IndexedFrame& targetFrame, int targetFrameIndex) -> int {
                    const SpriteKey key{0u, resourceId, targetFrameIndex};
                    int cachedTexture = 0;
                    if (FindSpriteTexture(spriteTextures, &Kept::SpriteTextures, &Kept::RetiredTextures, key, cachedTexture)) return cachedTexture;
                    const auto palette = PaletteFor(*source, art->PaletteId());
                    if (!palette) {
                        missingResources.Add(slotPrefix + ":palette:" + std::to_string(art->PaletteId()));
                        return -1;
                    }
                    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(targetFrame.Width) * static_cast<std::size_t>(targetFrame.Height) * 4);
                    for (int pixel = 0; pixel < targetFrame.Width * targetFrame.Height; pixel++) {
                        if (!targetFrame.Opaque[static_cast<std::size_t>(pixel)]) continue;
                        const auto& color = (*palette)[targetFrame.Indices[static_cast<std::size_t>(pixel)]];
                        const std::size_t at = static_cast<std::size_t>(pixel) * 4;
                        rgba[at] = color.Red;
                        rgba[at + 1] = color.Green;
                        rgba[at + 2] = color.Blue;
                        rgba[at + 3] = isWorldSprite ? ((color.Red | color.Green | color.Blue) == 0 ? 255 : 120) : 255;
                    }
                    const std::string name = "runtime-slot-" + std::to_string(resourceId) + "-" + std::to_string(targetFrameIndex) + ".rgba";
                    const int uploaded = static_cast<int>(textures.size());
                    textures.push_back(StoreArt(files, name, targetFrame.Width, targetFrame.Height, "rgba", std::make_shared<const std::vector<std::uint8_t>>(std::move(rgba))));
                    spriteTextures.Set(key, uploaded);
                    return uploaded;
                };
                const auto UploadRuntimeSlotDepth = [&](const IndexedFrame& targetFrame, int targetFrameIndex, int targetScale) -> int {
                    const SpriteKey key{0u, resourceId, targetFrameIndex};
                    int cachedDepth = 0;
                    if (FindSpriteTexture(spriteDepthTextures, &Kept::SpriteDepthTextures, &Kept::RetiredDepthTextures, key, cachedDepth)) return cachedDepth;
                    std::vector<std::uint8_t> depthBytes(static_cast<std::size_t>(targetFrame.Width) * static_cast<std::size_t>(targetFrame.Height));
                    const int rowShift = targetScale == 3 ? 1 : 0;
                    for (int row = 0; row < targetFrame.Height; row++) {
                        const auto rowDepth = static_cast<std::uint8_t>(std::clamp(194 - ((targetFrame.Height - 1 - row) >> rowShift), 1, 254));
                        const int rowOffset = row * targetFrame.Width;
                        for (int col = 0; col < targetFrame.Width; col++) {
                            const int pixel = rowOffset + col;
                            depthBytes[static_cast<std::size_t>(pixel)] = targetFrame.Opaque[static_cast<std::size_t>(pixel)] ? rowDepth : 255;
                        }
                    }
                    const std::string depthName = "runtime-slot-depth-" + std::to_string(resourceId) + "-" + std::to_string(targetFrameIndex) + ".depth8";
                    const int uploaded = static_cast<int>(textures.size());
                    textures.push_back(StoreArt(files, depthName, targetFrame.Width, targetFrame.Height, "depth8", std::make_shared<const std::vector<std::uint8_t>>(std::move(depthBytes))));
                    spriteDepthTextures.Set(key, uploaded);
                    return uploaded;
                };
                const int texture = UploadRuntimeSlotFrame(frame, frameIndex);
                if (texture < 0) return false;
                std::optional<int> depthTexture;
                if (isWorldSprite) depthTexture = UploadRuntimeSlotDepth(frame, frameIndex, 2);
                const auto [x, y] = RuntimeSlotSpritePosition(slotPoint.X, slotPoint.Y, slotZ, frame.Height, frame.BoundsLeft, frame.BoundsTop);
                const auto ZoomRuntimeSlotImage = [&](std::optional<int> zoomFrameIndex, int zoomScale, float zoomFactor) -> std::optional<ZoomImage> {
                    if (!zoomFrameIndex || *zoomFrameIndex < 0 || *zoomFrameIndex >= static_cast<int>(artFrames.size())) return std::nullopt;
                    const int idx = *zoomFrameIndex;
                    const IndexedFrame& zoomFrame = artFrames[static_cast<std::size_t>(idx)];
                    if (!FrameHasPixels(zoomFrame.Width, zoomFrame.Height)) return std::nullopt;
                    const int zoomTexture = UploadRuntimeSlotFrame(zoomFrame, idx);
                    if (zoomTexture < 0) return std::nullopt;
                    std::optional<int> zoomDepth;
                    if (isWorldSprite) zoomDepth = UploadRuntimeSlotDepth(zoomFrame, idx, zoomScale);
                    const auto [zx, zy] = RuntimeSlotSpritePosition(slotPoint.X * zoomFactor, slotPoint.Y * zoomFactor, slotZ, zoomFrame.Height,
                                                                    zoomFrame.BoundsLeft, zoomFrame.BoundsTop, zoomScale);
                    return ZoomImage{zoomTexture, static_cast<float>(zx) / zoomFactor - static_cast<float>(x), static_cast<float>(zy) / zoomFactor - static_cast<float>(y),
                                     static_cast<float>(zoomFrame.Width) / zoomFactor, static_cast<float>(zoomFrame.Height) / zoomFactor, zoomDepth};
                };
                const auto nearImage = NearArt ? ZoomRuntimeSlotImage(nearFrameIndex, 3, 2.f) : std::nullopt;
                if (isWorldSprite) {
                    const Base::Vector3 slotOffset(rotSlotX, rotSlotY, slotZ);
                    const auto spriteDepth = SpriteDepth(camera, origin, slotOffset);
                    const float sortDepth = camera.DepthOrder(tileX + rotSlotX / 16.f, tileY + rotSlotY / 16.f) + 0.001f * (altitude + slotZ / 5.f) +
                                            (contained ? 0.02f : 0.01f) + static_cast<float>(slotIndex) * 0.0001f + depthLayer;
                    SceneSprite emitted;
                    emitted.Texture = texture;
                    emitted.X = static_cast<float>(x);
                    emitted.Y = static_cast<float>(y);
                    emitted.Width = frame.Width;
                    emitted.Height = frame.Height;
                    emitted.ObjectID = owner.Id;
                    emitted.Depth = sortDepth;
                    emitted.Layer = 1;
                    emitted.DepthTexture = depthTexture;
                    emitted.DepthNear = spriteDepth.first;
                    emitted.DepthFar = spriteDepth.second;
                    emitted.Level = EntityTransform::SliceLevel(effectiveLevel, viewLevel);
                    emitted.Room = room;
                    emitted.Near = nearImage;
                    emitted.HideAtFarZoom = true;
                    sprites.push_back(std::move(emitted));
                } else {
                    const float objectDepth = camera.DepthOrder(tileX, tileY);
                    SceneSprite emitted;
                    emitted.Texture = texture;
                    emitted.X = static_cast<float>(x);
                    emitted.Y = static_cast<float>(y);
                    emitted.Width = frame.Width;
                    emitted.Height = frame.Height;
                    emitted.ObjectID = owner.Id;
                    emitted.Depth = objectDepth + 1.5f + static_cast<float>(slotIndex) * 0.0001f + depthLayer;
                    emitted.Layer = 1;
                    emitted.Level = EntityTransform::SliceLevel(effectiveLevel, viewLevel);
                    emitted.Near = nearImage;
                    emitted.HideAtFarZoom = true;
                    sprites.push_back(std::move(emitted));
                }
                return true;
            };

            std::optional<bool> productSpeechBuffersAvailable;
            using SpeechImage = std::tuple<int, int, int>;  // (Texture, Width, Height)
            const auto LoadSelectorSpeechImage = [&](std::uint32_t selectorGuid, const ObjectEntry& selector, bool isPerson, int scale,
                                                     bool recordMissing) -> std::optional<SpeechImage> {
                const int bitmapId = isPerson ? (scale == 2 ? 2005 : 2006) : selector.Definition[ObjdField::CatalogStringsId] + (scale == 2 ? 2000 : 4000);
                if (bitmapId <= 0 || bitmapId > 0xffff) return std::nullopt;
                const std::tuple<std::uint32_t, int> textureKey{selectorGuid, bitmapId};
                {
                    std::tuple<int, int, int> cachedImage;
                    if (speechImageTextures.TryGetValue(textureKey, cachedImage)) return cachedImage;
                }
                const auto* bitmap = selector.File->Find(ResourceType::Parse("BMP_"), static_cast<std::uint16_t>(bitmapId));
                int width = 0, height = 0;
                Base::Bytes rgba;
                bool generated = false;
                const int iconSize = scale == 2 ? 16 : 32;
                std::vector<AvatarSceneGeometry::PosedHeadMesh> headMeshes;
                XPerson* speechPerson = nullptr;
                if (bitmap == nullptr && isPerson) {
                    for (XObject* candidate : world.WalkOrder) {
                        auto* candidatePerson = dynamic_cast<XPerson*>(candidate);
                        if (candidatePerson != nullptr && static_cast<std::uint32_t>(candidatePerson->TypeRecord ? candidatePerson->TypeRecord->Key : 0) == selectorGuid) {
                            speechPerson = candidatePerson;
                            break;
                        }
                    }
                }
                std::optional<ObjectCatalog::Image> generatedIcon;
                if (bitmap == nullptr && !isPerson) {
                    if (!productSpeechBuffersAvailable) productSpeechBuffersAvailable = HasProductSpeechBuffers(gameRoot);
                    if (*productSpeechBuffersAvailable) generatedIcon = ObjectCatalog::GenerateProductSpeechIcon(selector, iconSize);
                }
                if (generatedIcon) {
                    std::tie(width, height, rgba) = *generatedIcon;
                    generated = true;
                } else if (bitmap == nullptr && isPerson && speechPerson != nullptr &&
                           !(headMeshes = avatarGeometry.BuildHeadMeshes(speechPerson, speechPerson->Position.Height, camera.Orientation(),
                                                                         [&](float ex, float ey) { return AvatarElevation(ex, ey, speechPerson->Position.Height); }, camera))
                                .empty()) {
                    std::tie(width, height, rgba) = SimPortrait::SpeechIcon(headMeshes, iconSize);
                    KeySpeechBitmapTransparency(width, height, rgba, true);
                    generated = true;
                } else if (bitmap != nullptr) {
                    try {
                        auto decoded = BitmapCodec::Read(bitmap->Data().ToArray());
                        width = decoded.Width;
                        height = decoded.Height;
                        rgba = std::move(decoded.Rgba);
                    } catch (const Base::InvalidDataException&) {
                        if (recordMissing)
                            missingResources.Add("runtime-slot:" + std::to_string(owner.Id) + ":speech-image:" + Hex8(selectorGuid) + ":bmp:" + std::to_string(bitmapId) + ":read");
                        return std::nullopt;
                    }
                    KeySpeechBitmapTransparency(width, height, rgba, isPerson);
                } else {
                    if (recordMissing)
                        missingResources.Add("runtime-slot:" + std::to_string(owner.Id) + ":speech-image:" + Hex8(selectorGuid) + ":bmp:" + std::to_string(bitmapId) + ":chunk-absent");
                    return std::nullopt;
                }
                if (!FrameHasPixels(width, height)) return std::nullopt;
                const std::string name = "runtime-slot-speech-" + Hex8(selectorGuid) + "-" + std::to_string(bitmapId) + (generated ? "-generated" : "") + ".rgba";
                files.Set(name, std::make_shared<const std::vector<std::uint8_t>>(std::move(rgba)));
                const int texture = static_cast<int>(textures.size());
                textures.push_back(Texture{name, width, height, "rgba"});
                const SpeechImage image{texture, width, height};
                speechImageTextures.Set(textureKey, image);
                return image;
            };

            const auto EmitSelectorSpeechImage = [&](const ObjectRuntimeSlot& runtimeSlot, int depthSlotIndex) {
                if (!runtimeSlot.SelectorTypeKey) return;
                const std::uint32_t selectorGuid = static_cast<std::uint32_t>(*runtimeSlot.SelectorTypeKey);
                const auto selector = registry.Find(selectorGuid);
                if (!selector) return;
                const bool isPerson = selector->Definition[ObjdField::Type] == 2;
                const auto image = LoadSelectorSpeechImage(selectorGuid, *selector, isPerson, 2, true);
                if (!image) return;
                const auto [imageTexture, imageWidth, imageHeight] = *image;
                const auto [x, y] = RuntimeSlotSpeechImagePosition(slotPoint.X, slotPoint.Y, slotZ, imageWidth, imageHeight);
                std::optional<ZoomImage> nearImage;
                if (const auto nearSpeech = NearArt ? LoadSelectorSpeechImage(selectorGuid, *selector, isPerson, 3, false)
                                                  : decltype(image){}) {
                    const auto [nearTexture, nearWidth, nearHeight] = *nearSpeech;
                    const auto [nearX, nearY] = RuntimeSlotSpeechImagePosition(slotPoint.X * 2.f, slotPoint.Y * 2.f, slotZ, nearWidth, nearHeight, 3);
                    nearImage = ZoomImage{nearTexture, static_cast<float>(nearX) / 2.f - static_cast<float>(x), static_cast<float>(nearY) / 2.f - static_cast<float>(y),
                                          static_cast<float>(nearWidth) / 2.f, static_cast<float>(nearHeight) / 2.f, std::nullopt};
                }
                const float objectDepth = camera.DepthOrder(tileX, tileY);
                SceneSprite emitted;
                emitted.Texture = imageTexture;
                emitted.X = static_cast<float>(x);
                emitted.Y = static_cast<float>(y);
                emitted.Width = imageWidth;
                emitted.Height = imageHeight;
                emitted.ObjectID = owner.Id;
                emitted.Depth = objectDepth + 1.5f + static_cast<float>(depthSlotIndex) * 0.0001f + 0.00002f;
                emitted.Layer = 1;
                emitted.Level = EntityTransform::SliceLevel(effectiveLevel, viewLevel);
                emitted.Near = nearImage;
                emitted.HideAtFarZoom = true;
                sprites.push_back(std::move(emitted));
            };

            EmitSprite(slot->ReadWord(0x2c), RuntimeSlotOverlayFrame(2), "balloon", 0.f, RuntimeSlotOverlayFrame(3));
            if (spriteId >= 0)
                EmitSprite(spriteId, RuntimeSlotSpriteFrame(2, slot->ReadWord(0x20)), "sprite", 0.00002f, RuntimeSlotSpriteFrame(3, slot->ReadWord(0x20)));
            else
                EmitSelectorSpeechImage(*slot, static_cast<int>(slotIndex));
            EmitSprite(slot->ReadWord(0x30), RuntimeSlotOverlayFrame(2), "label", 0.00004f, RuntimeSlotOverlayFrame(3));
        }
    };

    Lap("meshes");
    const auto EmitDynamicWorldObject = [&](XObject& item, XPerson* carrier) {
        if (carrier != nullptr) {
            if (!avatarParts.ContainsKey(carrier->Id)) return;
            // SlotHierNumber 2 is reserved for 3D head attachments/plumbbobs; 2D props use 1/5 (hand), 3 (pelvis), 4 (head).
            const int slotHier = item[ObjectData::SlotHierNumber];
            bool hasRegistration;
            switch (slotHier) {
                case 1: case 5: hasRegistration = avatarGeometry.HandPosition(carrier).has_value(); break;
                case 3: hasRegistration = avatarGeometry.PelvisPosition(carrier).has_value(); break;
                case 4: hasRegistration = avatarGeometry.HeadAttachmentPosition(carrier).has_value(); break;
                default: hasRegistration = false; break;
            }
            if (!hasRegistration) return;
        } else {
            if (Hidden(item.Position.Height)) return;
            if (item.Position.X < 0 || item.Position.Y < 0) return;
        }
        if (item[ObjectData::Hidden] != 0) return;
        if (carrier == nullptr && world.OffLotTransit.IsApproachingVehicleMember(item.Id)) return;
        if (item.Definition.at(static_cast<std::size_t>(ObjdField::SubIndex)) < 0 && item.Definition.at(static_cast<std::size_t>(ObjdField::MasterId)) != 0) return;
        const std::uint32_t guid = static_cast<std::uint32_t>(item.TypeRecord ? item.TypeRecord->Key : 0);
        bool lowered = false;
        if (wallMode == "down" || wallMode == "cutaway") {
            lowered = animating ? !Hidden(item.Position.Height) &&
                                      IsWallObjectLowered(item.Position.Height, item.Position.X >> 4, item.Position.Y >> 4,
                                                          static_cast<std::uint16_t>(item[ObjectData::Flags]), static_cast<std::uint16_t>(item[ObjectData::FlagField2]),
                                                          item[ObjectData::WallPlacementFlags], item[ObjectData::Direction], world.ChangedCodeTypeGuids.Contains(guid))
                                : wallObjectIds.Contains(item.Id);
        }
        if (guid == 2179383033u) return;  // Pedestrian portal (no visible artwork).
        const auto entry = registry.Find(guid);
        if (!entry) return;
        if (lotThumbnail) {
            if (lowered) return;
            XObject* rootObj = &item;
            for (int guard = 0; guard < 8; guard++) {
                XObject* parentObj = ContainmentParent(world, *rootObj);
                if (parentObj == nullptr && (*rootObj)[ObjectData::ContainerId] != 0) parentObj = world.ObjectById((*rootObj)[ObjectData::ContainerId]);
                if (parentObj == nullptr || parentObj == rootObj) break;
                if (dynamic_cast<XPerson*>(parentObj) != nullptr) return;
                rootObj = parentObj;
            }
            const int rtx = rootObj->Position.X >> 4;
            const int rty = rootObj->Position.Y >> 4;
            const bool wallMounted = (*rootObj)[ObjectData::WallPlacementFlags] != 0 || ((*rootObj)[ObjectData::FlagField2] & 0xc000) != 0 ||
                                     entry->Definition[ObjdField::WallStyle] != 0;
            if (!IsObjectTileInThumbnailLot(rtx, rty, wallMounted)) return;
        }
        const int itemLevel = item.Position.Height >= 1 ? item.Position.Height : (carrier != nullptr ? carrier->Position.Height : 1);
        const bool isFireFlame = SceneLighting::FireKind(item) == SceneLighting::FireLightKind::Flame;
        const auto EqualsIgnoreCase = [](const std::optional<std::string>& a, const char* b) {
            if (!a) return false;
            const std::string_view left = *a, right = b;
            if (left.size() != right.size()) return false;
            for (std::size_t i = 0; i < left.size(); i++)
                if (std::tolower(static_cast<unsigned char>(left[i])) != std::tolower(static_cast<unsigned char>(right[i]))) return false;
            return true;
        };
        const bool staticDynamicShadow = carrier != nullptr || EqualsIgnoreCase(entry->SemiGlobal, "CarGlobals") || EqualsIgnoreCase(entry->SemiGlobal, "DragonGlobals");
        if (!lowered && carrier == nullptr && nextObjectPositions) {
            const std::tuple<int, int, int> posTuple{item.Position.X, item.Position.Y, item.Position.Height};
            if (animating && prevObjectPositions != nullptr) {
                std::tuple<int, int, int> lastPos;
                if (prevObjectPositions->TryGetValue(item.Id, lastPos) && lastPos != posTuple) dynamicShadowIds.Add(item.Id);
            }
            nextObjectPositions->Set(item.Id, posTuple);
        }
        const bool isDynamicShadow = !isFireFlame && (staticDynamicShadow || dynamicShadowIds.Contains(item.Id));
        EmitObject(*entry, guid, item.Id, static_cast<float>(item.Position.X) / 16.f, static_cast<float>(item.Position.Y) / 16.f, itemLevel, item[ObjectData::Direction],
                   item[ObjectData::Graphic], &item.DynamicSpriteFlags, &item, isDynamicShadow, lotThumbnail || isDynamicShadow || isFireFlame, std::nullopt, lowered);
        if (!lowered && !lotThumbnail) EmitRuntimeSlotSprites(item);
    };

    if (useSubTickCache) {
        sprites.insert(sprites.end(), kept.CachedNonCarriedObjectSprites->begin(), kept.CachedNonCarriedObjectSprites->end());
        for (XObject* item : world.WalkOrder) {
            if (dynamic_cast<XPerson*>(item) != nullptr) continue;
            if ((*item)[ObjectData::ContainerId] == 0 && (*item)[ObjectData::ParentId] == 0) continue;
            XObject* carrierObject = ContainmentParent(world, *item);
            if (carrierObject == nullptr && (*item)[ObjectData::ContainerId] != 0) carrierObject = world.ObjectById((*item)[ObjectData::ContainerId]);
            auto* carrier = dynamic_cast<XPerson*>(carrierObject);
            const std::uint32_t itemGuid = static_cast<std::uint32_t>(item->TypeRecord ? item->TypeRecord->Key : 0);
            if (carrier != nullptr && (itemGuid == 0 || !avatarGeometry.HasHandPropMesh(itemGuid))) EmitDynamicWorldObject(*item, carrier);
        }
    } else {
        std::vector<std::pair<XObject*, XPerson*>> carriedObjects;
        for (XObject* item : world.WalkOrder) {
            if (dynamic_cast<XPerson*>(item) != nullptr) continue;
            XObject* carrierObject = ContainmentParent(world, *item);
            if (carrierObject == nullptr && (*item)[ObjectData::ContainerId] != 0) carrierObject = world.ObjectById((*item)[ObjectData::ContainerId]);
            auto* carrier = dynamic_cast<XPerson*>(carrierObject);
            if (carrier != nullptr) {
                const std::uint32_t itemGuid = static_cast<std::uint32_t>(item->TypeRecord ? item->TypeRecord->Key : 0);
                if (itemGuid == 0 || !avatarGeometry.HasHandPropMesh(itemGuid)) carriedObjects.emplace_back(item, carrier);
                continue;
            }
            EmitDynamicWorldObject(*item, nullptr);
        }
        if (!hasLiveObjects) {
            for (const auto& door : savedDoors) {
                if (animating && world.ObjectById(door.Id) != nullptr) continue;
                if (!IsObjectTileInThumbnailLot(door.TileX, door.TileY, true)) continue;
                if ((wallMode == "down" || wallMode == "cutaway") &&
                    IsWallObjectLowered(door.Level, door.TileX, door.TileY, door.Flags1, door.Flags2 != 0 ? door.Flags2 : 0xc000, door.WallPlacement, door.Direction, true))
                    continue;
                EmitObject(*door.Entry, door.Guid, door.Id, door.X, door.Y, door.Level, door.Direction, door.Graphic, &door.DynamicSpriteFlags, nullptr, false, lotThumbnail,
                           Base::Vector3(door.X, door.Y,
                                         EntityTransform::StoryBase(door.Level) +
                                             (ClampedElevation(door.X + 0.5f, door.Y + 0.5f) + Lift(door.X, door.Y, door.Level) +
                                              WallMountExtra(door.Flags2 != 0 ? door.Flags2 : 0xc000, door.WallPlacement, door.Direction, door.X, door.Y, door.Level)) / 40));
            }
        }
        if (animating && directAnimation) kept.CachedNonCarriedObjectSprites = sprites;
        for (const auto& [item, carrier] : carriedObjects) EmitDynamicWorldObject(*item, carrier);
    }
    const float transitAlpha = animating ? subTickAlpha : 0.f;
    if (!lotThumbnail) {
        for (const auto& appVeh : world.OffLotTransit.ApproachingVehicles()) {
            if (Hidden(appVeh->Level)) continue;
            XObject* leadObj = world.ObjectById(appVeh->LeadId);
            if (leadObj == nullptr) continue;
            const auto interpLead = appVeh->InterpolatedLead(transitAlpha);
            for (XObject* member : world.MultiTileMembers(leadObj)) {
                if ((*member)[ObjectData::Hidden] != 0) continue;
                if (member->Definition.at(static_cast<std::size_t>(ObjdField::SubIndex)) < 0 && member->Definition.at(static_cast<std::size_t>(ObjdField::MasterId)) != 0) continue;
                const std::uint32_t mGuid = static_cast<std::uint32_t>(member->TypeRecord ? member->TypeRecord->Key : 0);
                const auto mEntry = registry.Find(mGuid);
                if (!mEntry) continue;
                const auto memberOffset = appVeh->MemberOffsets.GetValueOrDefault(member->Id);
                const float mx = interpLead.X + memberOffset.Dx;
                const float my = interpLead.Y + memberOffset.Dy;
                const float mz = EntityTransform::StoryBase(appVeh->Level) + ClampedElevation(mx + 0.5f, my + 0.5f) / 40.f;
                if (mx < 1.f || my < 1.f || mx > static_cast<float>(lotSize) - 1.f || my > static_cast<float>(lotSize) - 1.f) nonInteractiveIds.Add(member->Id);
                EmitObject(*mEntry, mGuid, member->Id, mx, my, appVeh->Level, (*member)[ObjectData::Direction], (*member)[ObjectData::Graphic], &member->DynamicSpriteFlags,
                           member, true, true, Base::Vector3(mx, my, mz));
            }
        }
        for (const auto& depVeh : world.OffLotTransit.DepartingVehicles()) {
            if (Hidden(depVeh->Level)) continue;
            const auto interpLead = depVeh->InterpolatedLead(transitAlpha);
            nonInteractiveIds.Add(depVeh->SyntheticObjectId);
            for (const auto& part : depVeh->Parts) {
                const auto pEntry = registry.Find(part.Guid);
                if (!pEntry) continue;
                const float mx = interpLead.X + part.RelTileX;
                const float my = interpLead.Y + part.RelTileY;
                const float mz = EntityTransform::StoryBase(depVeh->Level) + ClampedElevation(mx + 0.5f, my + 0.5f) / 40.f;
                EmitObject(*pEntry, part.Guid, depVeh->SyntheticObjectId, mx, my, depVeh->Level, part.Direction, part.Graphic, &part.DynamicSpriteFlags, nullptr, true, true,
                           Base::Vector3(mx, my, mz));
            }
        }
    }
    Lap("items");
    std::vector<CensorRect> censorRects;
    std::vector<SkillMeterRecord> skillMeters;
    std::map<std::int16_t, std::tuple<float, float, int>> personBasePoints;
    if (!lotThumbnail) {
        for (XObject* walkEntry : world.WalkOrder) {
            auto* person = dynamic_cast<XPerson*>(walkEntry);
            if (person == nullptr) continue;
            if (world.OffLotTransit.IsHiddenVehiclePassenger(person->Id)) continue;
            const bool visibleOnStairs = person->Position.Height == LotGeometry::OffsetLevel(viewLevel, 1) && (*person)[PersonData::WalkingUpStairs] != 0;
            if (person->Position.X < 0 || person->Position.Y < 0 || person->Position.Height < 1 || (Hidden(person->Position.Height) && !visibleOnStairs) ||
                (*person)[ObjectData::Hidden] != 0)
                continue;
            if (hideInteriorPeople && IsPersonHiddenBehindClosedRoof(world, *person)) continue;
            const int personLevel = person->Position.Height;
            const Base::Vector3 avatarRoot = avatarGeometry.RootPosition(person);
            const Base::Vector3 avatarAnchor = avatarGeometry.PelvisPosition(person).value_or(avatarRoot);
            const float tileX = avatarAnchor.X;
            const float tileY = avatarAnchor.Y;
            const float rootTileX = static_cast<float>(person->Position.X) / 16.f;
            const float rootTileY = static_cast<float>(person->Position.Y) / 16.f;
            const float rootAlt = EntityTransform::StoryBase(personLevel) + (Elevation(rootTileX + 0.5f, rootTileY + 0.5f) + Lift(rootTileX, rootTileY, personLevel)) / 40.f;
            const auto basePt = camera.Project(rootTileX, rootTileY, rootAlt * 40.f);
            personBasePoints[person->Id] = {basePt.X, basePt.Y, EntityTransform::SliceLevel(personLevel, viewLevel)};
            if (!person->RuntimeSlots.empty() && person->RuntimeSlots[0]->ReadWord(0x10) != 0 && person->RuntimeSlots[0]->ReadWord(0x14) >= 800 &&
                person->RuntimeSlots[0]->ReadWord(0x14) <= 829) {
                const int meterSpriteId = person->RuntimeSlots[0]->ReadWord(0x14);
                const Base::Vector3 headAnchor = avatarGeometry.HeadAttachmentPosition(person).value_or(avatarRoot);
                const auto headPt = camera.Project(headAnchor.X, headAnchor.Y, headAnchor.Z * 40.f);
                SkillMeterRecord meter;
                meter.ObjectID = person->Id;
                meter.SpriteId = meterSpriteId;
                meter.ProgressTenths = (meterSpriteId - 800) % 10;
                meter.X = headPt.X;
                meter.Y = headPt.Y;
                meter.Level = EntityTransform::SliceLevel(personLevel, viewLevel);
                skillMeters.push_back(meter);
            }
            const RoomMap* personRooms = RoomMapAt(personLevel);
            HeadSeekClosure::PartList personParts;
            avatarParts.TryGetValue(person->Id, personParts);
            const std::vector<AvatarSceneGeometry::Part> noParts;
            const std::vector<AvatarSceneGeometry::Part>& parts = personParts ? *personParts : noParts;
            const bool isGhostOrLivingGhost = ((*person)[PersonData::IsGhost] & 1) != 0 || ((*person)[PersonData::IsLivingGhost] & 1) != 0;
            const int displayFlags = (*person)[PersonData::RenderDisplayFlags];
            std::optional<std::vector<float>> avatarTint;
            if (isGhostOrLivingGhost) avatarTint = std::vector<float>{17.f / 255.f, 1.f, 241.f / 255.f, 128.f / 255.f};
            else if ((displayFlags & 2) != 0) avatarTint = std::vector<float>{17.f / 255.f, 1.f, 128.f / 255.f, 128.f / 255.f};
            else if ((displayFlags & 1) != 0) avatarTint = std::vector<float>{248.f / 255.f, 248.f / 255.f, 1.f, 128.f / 255.f};
            std::optional<ZoomImage> avatarShadow, avatarShadowNear, avatarShadowFar;
            if (house != 99 && !parts.empty() && (*person)[PersonData::Sitting] == 0 && !person->AnimatorPoolTile && ((*person)[ObjectData::Flags] & 4) == 0 &&
                !isGhostOrLivingGhost) {
                const float groundAltitude = EntityTransform::StoryBase(personLevel) + AvatarElevation(tileX, tileY, personLevel) / 40.f;
                const int personShadowLight = TileSpriteLightByte(ResolveSubtileRoom(personRooms, tileX, tileY, person));
                const float shadowScale = (*person)[PersonData::Gender] >= 2 || PersonAgeCategory::IsChild(person) ? 0.78f : 1.f;
                const auto ScaleAvatarShadow = [shadowScale](std::optional<ZoomImage> z) -> std::optional<ZoomImage> {
                    if (!z || shadowScale == 1.f) return z;
                    ZoomImage scaled = *z;
                    scaled.X = z->X + z->Width * (1.f - shadowScale) * 0.5f;
                    scaled.Y = z->Y + z->Height * (1.f - shadowScale) * 0.5f;
                    scaled.Width = z->Width * shadowScale;
                    scaled.Height = z->Height * shadowScale;
                    return scaled;
                };
                avatarShadow = ScaleAvatarShadow(FloorShadowAtFn(0, 75, personShadowLight, 2, tileX, tileY, groundAltitude));
                avatarShadowNear = ScaleAvatarShadow(FloorShadowAtFn(0, 75, personShadowLight, 3, tileX, tileY, groundAltitude));
                avatarShadowFar = ScaleAvatarShadow(FloorShadowAtFn(0, 75, personShadowLight, 1, tileX, tileY, groundAltitude));
            }
            int partIndex = 0;
            for (const auto& part : parts) {
                std::tuple<std::string, std::string, std::string> cachedName;
                const auto nameKey = std::make_tuple(person->Id, partIndex);
                if (!kept.AvatarTextureNames.TryGetValue(nameKey, cachedName) || std::get<0>(cachedName) != part.TextureHash || std::get<1>(cachedName) != part.Encoding) {
                    cachedName = {part.TextureHash, part.Encoding,
                                  "avatar-" + std::to_string(person->Id) + "-" + std::to_string(partIndex) + "-" + part.TextureHash + "." + part.Encoding};
                    kept.AvatarTextureNames.Set(nameKey, cachedName);
                }
                const std::string& name = std::get<2>(cachedName);
                int texture = 0;
                if (!kept.AvatarTextures.TryGetValue(name, texture)) {
                    files.Set(name, part.Texture);
                    texture = static_cast<int>(textures.size());
                    textures.push_back(Texture{name, part.Width, part.Height, part.Encoding});
                    kept.AvatarTextures.Set(name, texture);
                }
                const bool applyTint = avatarTint && !part.IgnoreRoomLighting;
                const std::optional<int> room = part.IgnoreRoomLighting || house == 99 || applyTint ? std::nullopt : ResolveSubtileRoom(personRooms, tileX, tileY, person);
                Mesh mesh;
                mesh.Texture = texture;
                mesh.ObjectID = person->Id;
                mesh.Depth = camera.DepthOrder(tileX, tileY);
                if (part.Vertices) mesh.Vertices = *part.Vertices;
                mesh.Level = EntityTransform::SliceLevel(personLevel, viewLevel);
                mesh.Room = room;
                if (partIndex == 0) {
                    mesh.FloorShadow = avatarShadow;
                    mesh.FloorShadowNear = avatarShadowNear;
                    mesh.FloorShadowFar = avatarShadowFar;
                }
                if (applyTint) mesh.Tint = avatarTint;
                if (part.IgnoreRoomLighting) mesh.Indicator = true;
                meshes.push_back(std::move(mesh));
                partIndex++;
            }
            if (const auto censor = avatarGeometry.Censor(person)) censorRects.push_back(CensorRect{censor->X, censor->Y, censor->Width, censor->Height, censor->Depth});
            EmitRuntimeSlotSprites(*person, avatarGeometry.HeadAttachmentPosition(person).value_or(avatarRoot));
        }
        for (const auto& depPerson : world.OffLotTransit.DepartingPeople()) {
            if (Hidden(depPerson->Level)) continue;
            nonInteractiveIds.Add(depPerson->SyntheticObjectId);
            const auto interpPos = depPerson->InterpolatedTile(transitAlpha);
            const float depAlt = EntityTransform::StoryBase(depPerson->Level) + ClampedElevation(interpPos.X, interpPos.Y) / 40.f;
            const Base::Vector3 depRoot(interpPos.X, interpPos.Y, depAlt);
            std::vector<AvatarSceneGeometry::Part> depParts;
            try {
                AvatarSceneGeometry::BuildOptions depOptions;
                depOptions.AttachmentRoot = depRoot;
                depOptions.InheritedRootDirection = depPerson->RootDirection;
                depOptions.HeadIndicatorKind = 0;
                depOptions.SubTickAlpha = transitAlpha;
                depOptions.Updates = updates;
                depOptions.CareerHost = world.CareerHost;
                depOptions.Arena = self->avatarVertexArena;
                depParts = avatarGeometry.Build(depPerson->Person, depPerson->Level, cameraOrientation, ClampedElevation, camera, depOptions);
            } catch (...) {
                continue;
            }
            if (depParts.empty()) continue;
            const Base::Vector3 depAnchor = avatarGeometry.PelvisPosition(depPerson->Person).value_or(depRoot);
            const float depTileX = depAnchor.X;
            const float depTileY = depAnchor.Y;
            std::optional<ZoomImage> depShadow, depShadowNear, depShadowFar;
            if (house != 99) {
                const int shadowLight = TileSpriteLightByte(std::nullopt);
                const float shadowScale = (*depPerson->Person)[PersonData::Gender] >= 2 || PersonAgeCategory::IsChild(depPerson->Person) ? 0.78f : 1.f;
                const auto ScaleDepShadow = [shadowScale](std::optional<ZoomImage> z) -> std::optional<ZoomImage> {
                    if (!z || shadowScale == 1.f) return z;
                    ZoomImage scaled = *z;
                    scaled.X = z->X + z->Width * (1.f - shadowScale) * 0.5f;
                    scaled.Y = z->Y + z->Height * (1.f - shadowScale) * 0.5f;
                    scaled.Width = z->Width * shadowScale;
                    scaled.Height = z->Height * shadowScale;
                    return scaled;
                };
                depShadow = ScaleDepShadow(FloorShadowAtFn(0, 75, shadowLight, 2, depTileX, depTileY, depAlt));
                depShadowNear = ScaleDepShadow(FloorShadowAtFn(0, 75, shadowLight, 3, depTileX, depTileY, depAlt));
                depShadowFar = ScaleDepShadow(FloorShadowAtFn(0, 75, shadowLight, 1, depTileX, depTileY, depAlt));
            }
            for (std::size_t pIdx = 0; pIdx < depParts.size(); pIdx++) {
                const auto& part = depParts[pIdx];
                const std::string name = "avatar-dep-" + std::to_string(depPerson->TransitId) + "-" + std::to_string(pIdx) + "-" + part.TextureHash + "." + part.Encoding;
                int texture = 0;
                if (!kept.AvatarTextures.TryGetValue(name, texture)) {
                    files.Set(name, part.Texture);
                    texture = static_cast<int>(textures.size());
                    textures.push_back(Texture{name, part.Width, part.Height, part.Encoding});
                    kept.AvatarTextures.Set(name, texture);
                }
                const std::optional<int> depRoom = part.IgnoreRoomLighting || house == 99 ? std::nullopt : std::optional<int>(RoomMap::NoRoom);
                Mesh mesh;
                mesh.Texture = texture;
                mesh.ObjectID = depPerson->SyntheticObjectId;
                mesh.Depth = camera.DepthOrder(depTileX, depTileY);
                if (part.Vertices) mesh.Vertices = *part.Vertices;
                mesh.Level = EntityTransform::SliceLevel(depPerson->Level, viewLevel);
                mesh.Room = depRoom;
                if (pIdx == 0) {
                    mesh.FloorShadow = depShadow;
                    mesh.FloorShadowNear = depShadowNear;
                    mesh.FloorShadowFar = depShadowFar;
                }
                if (part.IgnoreRoomLighting) mesh.Indicator = true;
                meshes.push_back(std::move(mesh));
            }
        }
    }
    if (!animating && roofsVisible) {
        const auto settings = LotRoof::Read(lot);
        const auto styles = LotRoof::Styles(gameRoot);
        const auto EqualsIgnoreCaseStr = [](const std::string& left, const std::string& right) {
            if (left.size() != right.size()) return false;
            for (std::size_t i = 0; i < left.size(); i++)
                if (std::tolower(static_cast<unsigned char>(left[i])) != std::tolower(static_cast<unsigned char>(right[i]))) return false;
            return true;
        };
        int styleIndex = -1;
        for (std::size_t i = 0; i < styles.size(); i++) {
            if (EqualsIgnoreCaseStr(styles[i], settings.Style())) {
                styleIndex = static_cast<int>(i);
                break;
            }
        }
        if (styleIndex < 0 && !styles.empty()) styleIndex = 0;
        const std::string selectedStyle = styleIndex >= 0 && styleIndex < static_cast<int>(styles.size()) ? styles[static_cast<std::size_t>(styleIndex)] : settings.Style();
        const auto roofPath = LotRoof::MaterialPath(gameRoot, selectedStyle);
        if (styleIndex < 0 || !roofPath) {
            missingResources.Add("roof-material:" + settings.Style());
        } else {
            const std::vector<std::uint8_t> roofBytes = Base::ReadAllBytes(*roofPath);
            const auto native = Base::GsImage::Read(roofBytes);  // the PS2's disc has them as the GS draws them
            if (!native && (roofBytes.size() < 54 || roofBytes[0] != 'B' || roofBytes[1] != 'M'))
                throw Base::InvalidDataException("Roof material is not a BMP");
            const auto ReadInt32 = [&](std::size_t at) {
                return static_cast<std::int32_t>(static_cast<std::uint32_t>(roofBytes[at]) | (static_cast<std::uint32_t>(roofBytes[at + 1]) << 8) |
                                                 (static_cast<std::uint32_t>(roofBytes[at + 2]) << 16) | (static_cast<std::uint32_t>(roofBytes[at + 3]) << 24));
            };
            const std::int32_t roofWidth = native ? native->Width : ReadInt32(18);
            const std::int64_t roofHeight = native ? native->Height : std::llabs(static_cast<std::int64_t>(ReadInt32(22)));
            if (roofWidth < 1 || roofWidth > 4096 || roofHeight < 1 || roofHeight > 4096) throw Base::InvalidDataException("Invalid roof texture dimensions");
            const int texture = static_cast<int>(textures.size());
            const std::string textureFile = "roof-" + std::to_string(styleIndex) + ".bmp";
            files.Set(textureFile, std::make_shared<const std::vector<std::uint8_t>>(roofBytes));
            textures.push_back(Texture{textureFile, roofWidth, static_cast<int>(roofHeight), native ? "gsi" : "bmp"});
            const std::string roofFileName = Base::Path::GetFileName(*roofPath);
            RoofSurface material{"surface", static_cast<std::uint32_t>(styleIndex), settings.Pitch(), roofFileName};
            const int totalStories = totalLotStories > 0 ? totalLotStories : Stories(lot, &world);
            Base::Dictionary<int, RoofGrid> ownRoofGrids;
            const Base::Dictionary<int, RoofGrid>* roofGridsPtr;
            if (prebuiltRoofGrids) {
                roofGridsPtr = &*prebuiltRoofGrids;
            } else {
                const RoofGrid* upperRoof = nullptr;
                for (int buildLevel = totalStories; buildLevel >= 1; buildLevel--) {
                    ownRoofGrids.Set(buildLevel, LotRoofGrid::Build(lot, buildLevel, world.WalkOrder, upperRoof));
                    upperRoof = ownRoofGrids.Find(buildLevel);
                }
                roofGridsPtr = &ownRoofGrids;
            }
            const Base::Dictionary<int, RoofGrid>& roofGrids = *roofGridsPtr;
            const auto roofPlan = LotRoofPlan::Read(lot);
            RoofSurface gableMaterial{"gable", static_cast<std::uint32_t>(styleIndex), settings.Pitch(), roofFileName};
            std::map<std::pair<std::uint16_t, bool>, int> gableTextures;
            std::map<int, std::optional<LotArray>> roofWallArrays;
            std::map<int, float> gableWallHeights;
            std::map<int, std::vector<int>> gableFeet;
            std::map<int, int> slantedSidings;
            std::shared_ptr<const IffFile> gableWallArtwork;
            std::optional<Base::Dictionary<std::uint16_t, std::string>> gableWallMap;
            WallTextures ownGableWallTextures;
            WallTextures& gableWallTextures = exportedWallTextures ? *exportedWallTextures : ownGableWallTextures;

            struct PlacedVertex {
                Base::Vector3 Position;
                float U = 0, V = 0;
            };
            const auto EmitRoofTriangles = [&](const std::vector<PlacedVertex>& placed, std::vector<Vertex>& output, int level, float extraBias = 0.f,
                                               bool flushWall = false) {
                for (std::size_t index = 0; index + 2 < placed.size(); index += 3) {
                    Base::Vector3 normal = Base::Cross(placed[index + 1].Position - placed[index].Position, placed[index + 2].Position - placed[index].Position);
                    if (Base::LengthSquared(normal) > 0) normal = Base::Normalize(normal);
                    else normal = Base::Vector3(0.f, 1.f, 0.f);
                    normal = camera.CameraNormal(normal);
                    for (int corner = 0; corner < 3; corner++) {
                        const PlacedVertex& vertex = placed[index + static_cast<std::size_t>(corner)];
                        const auto point = camera.Project(vertex.Position.X, vertex.Position.Z, vertex.Position.Y * 40);
                        const float roofDepthBias = (flushWall ? -0.0002f : (level == totalStories ? 0.0045f : 0.0018f)) + extraBias;
                        const float roofDepth = std::max(0.001f, camera.Depth(vertex.Position.X, vertex.Position.Z, vertex.Position.Y) - roofDepthBias);
                        Vertex output1;
                        output1.X = point.X;
                        output1.Y = point.Y;
                        output1.Z = roofDepth;
                        output1.U = vertex.U;
                        output1.V = vertex.V;
                        output1.Nx = normal.X;
                        output1.Ny = normal.Y;
                        output1.Nz = normal.Z;
                        output.push_back(output1);
                        meshVertices.emplace_back(output1, std::clamp(static_cast<int>(vertex.Position.X), 0, lotSize - 1),
                                                  std::clamp(static_cast<int>(vertex.Position.Z), 0, lotSize - 1));
                    }
                }
            };
            const auto LevelWallsFor = [&](int level) -> const std::optional<LotArray>& {
                auto found = roofWallArrays.find(level);
                if (found == roofWallArrays.end()) found = roofWallArrays.emplace(level, ReadWalls(lot, level)).first;
                return found->second;
            };
            // counts.MaxBy(pair => pair.Value): the first maximum in insertion order.
            const auto MostCommon = [](const Base::Dictionary<std::uint16_t, int>& counts) -> std::optional<std::uint16_t> {
                std::optional<std::uint16_t> best;
                int bestCount = 0;
                for (const auto& [pattern, count] : counts) {
                    if (!best || count > bestCount) {
                        best = pattern;
                        bestCount = count;
                    }
                }
                return best;
            };
            const auto GablePattern = [&](int level, const RoofWallFace& face) -> std::optional<std::uint16_t> {
                const auto& levelWalls = LevelWallsFor(level);
                if (!levelWalls) return std::nullopt;
                Base::Dictionary<std::uint16_t, int> counts;
                for (int along = face.From; along < face.To; along++) {
                    int outsideX, outsideY, insideX, insideY;
                    if (face.OutwardX != 0) {
                        outsideX = face.OutwardX > 0 ? face.Line : face.Line - 1;
                        outsideY = along;
                        insideX = face.OutwardX > 0 ? face.Line - 1 : face.Line;
                        insideY = along;
                    } else {
                        outsideX = along;
                        outsideY = face.OutwardY > 0 ? face.Line : face.Line - 1;
                        insideX = along;
                        insideY = face.OutwardY > 0 ? face.Line - 1 : face.Line;
                    }
                    if (outsideX < 0 || outsideY < 0 || insideX < 0 || insideY < 0 || std::max(outsideX, insideX) >= levelWalls->Rows() ||
                        std::max(outsideY, insideY) >= levelWalls->Width())
                        continue;
                    const auto [ownerX, ownerY, side] = EdgeOwner(outsideX, outsideY, insideX, insideY);
                    if (ownerX < 0 || (levelWalls->Element(ownerX, ownerY)[0] & (side == 0 ? 1 : 2)) == 0) continue;
                    if (NormalizedWallStyle(side == 0 ? WallStyle0(levelWalls->Element(ownerX, ownerY)) : WallStyle1(levelWalls->Element(ownerX, ownerY))) != 1) continue;
                    const int slot = insideX < outsideX ? 4 : insideX > outsideX ? 7 : insideY < outsideY ? 5 : 6;
                    const std::uint16_t pattern = WallPattern(levelWalls->Element(outsideX, outsideY), slot);
                    counts.Set(pattern, counts.GetValueOrDefault(pattern) + 1);
                }
                if (counts.Count() == 0) return std::nullopt;
                return MostCommon(counts);
            };
            const auto ExteriorPattern = [&](int level) -> std::optional<std::uint16_t> {
                const auto& levelWalls = LevelWallsFor(level);
                std::shared_ptr<RoomMap> roomsForLevel;
                if (!levelWalls || !world.LotRoomMaps.TryGetValue(level, roomsForLevel)) return std::nullopt;
                const RoomMap& levelRooms = *roomsForLevel;
                const auto Outside = [&](int x, int y) {
                    if (!(x >= 0 && y >= 0 && x < levelRooms.Width && y < levelRooms.Height)) return false;
                    const int room = levelRooms.RoomAt(x, y);
                    return room == RoomMap::NoRoom || levelRooms.IsOutside(room);
                };
                Base::Dictionary<std::uint16_t, int> counts;
                for (int x = 1; x < levelWalls->Rows(); x++) {
                    for (int y = 1; y < levelWalls->Width(); y++) {
                        const std::pair<int, int> others[2] = {{x - 1, y}, {x, y - 1}};
                        for (const auto& [otherX, otherY] : others) {
                            int outsideX = -1, outsideY = -1, insideX = -1, insideY = -1;
                            if (Outside(x, y) && !Outside(otherX, otherY)) {
                                outsideX = x; outsideY = y; insideX = otherX; insideY = otherY;
                            } else if (Outside(otherX, otherY) && !Outside(x, y)) {
                                outsideX = otherX; outsideY = otherY; insideX = x; insideY = y;
                            }
                            if (outsideX < 0) continue;
                            const auto [ownerX, ownerY, side] = EdgeOwner(outsideX, outsideY, insideX, insideY);
                            if (ownerX < 0 || (levelWalls->Element(ownerX, ownerY)[0] & (side == 0 ? 1 : 2)) == 0) continue;
                            if (NormalizedWallStyle(side == 0 ? WallStyle0(levelWalls->Element(ownerX, ownerY)) : WallStyle1(levelWalls->Element(ownerX, ownerY))) != 1) continue;
                            const int slot = insideX < outsideX ? 4 : insideX > outsideX ? 7 : insideY < outsideY ? 5 : 6;
                            const std::uint16_t pattern = WallPattern(levelWalls->Element(outsideX, outsideY), slot);
                            counts.Set(pattern, counts.GetValueOrDefault(pattern) + 1);
                        }
                    }
                }
                if (counts.Count() == 0) return std::nullopt;
                return MostCommon(counts);
            };
            const auto EnsureGableArtwork = [&] {
                if (!gableWallArtwork) gableWallArtwork = FloorCatalog::TryOpenCoreIff(gameRoot, "walls.iff");
                if (!gableWallMap) gableWallMap = ReadLotMaterialMap(lot, WalmType);
            };
            const auto GableTexture = [&](std::uint16_t pattern, bool descending) -> int {
                {
                    const auto cached = gableTextures.find({pattern, descending});
                    if (cached != gableTextures.end()) return cached->second;
                }
                int result = -1;
                for (int attempt = 0; attempt < 4 && result < 0; attempt++) {
                    const int face = attempt & 1;
                    EnsureGableArtwork();
                    const int art = ResolveWallTexture(gableWallArtwork.get(), gameRoot, *gableWallMap, DynamicWallEntries(gameRoot), pattern, WallStyleArt::Base(1), face,
                                                       false, 2, textures, files, gableWallTextures, &missingResources);
                    ByteArray rgba;
                    if (art < 0 || !TryGetFullArt(files, textures[static_cast<std::size_t>(art)], rgba)) continue;
                    const Texture& artTexture = textures[static_cast<std::size_t>(art)];
                    const auto flat = FlattenWallFace(*rgba, artTexture.Width, artTexture.Height, attempt < 2 ? std::optional<bool>(descending) : std::nullopt);
                    if (!flat) continue;
                    const std::string name = "gable-" + std::to_string(pattern) + "-" + (descending ? "1" : "0") + ".rgba";
                    auto siding = SeamlessSiding(flat->Bytes, flat->Width, flat->Height);
                    const int sidingRows = static_cast<int>(siding.size()) / (flat->Width * 4);
                    result = static_cast<int>(textures.size());
                    textures.push_back(StoreArt(files, name, flat->Width, sidingRows, "rgba", std::make_shared<const std::vector<std::uint8_t>>(std::move(siding))));
                    if (attempt < 2) gableFeet[result] = flat->Feet;
                    gableWallHeights[result] = static_cast<float>(sidingRows) / (EntityTransform::StoryHeight * NearPixelsPerHeight * static_cast<float>(flat->Width) / 64.f);
                }
                gableTextures[{pattern, descending}] = result;
                return result;
            };
            const auto SlantedSiding = [&](int siding, bool descending) -> int {
                {
                    const auto cached = slantedSidings.find(siding);
                    if (cached != slantedSidings.end()) return cached->second;
                }
                const Texture flat = textures[static_cast<std::size_t>(siding)];
                int result = siding;
                const auto feet = gableFeet.find(siding);
                ByteArray sidingBytes;
                if (flat.Width == 64 && feet != gableFeet.end() && TryGetFullArt(files, flat, sidingBytes)) {
                    auto [across, slanted] = SlantSiding(*sidingBytes, flat.Width, flat.Height, feet->second, descending);
                    std::string name = flat.File;
                    const std::size_t at = name.find("gable-");
                    if (at != std::string::npos) name.replace(at, 6, "gable-slant-");
                    result = static_cast<int>(textures.size());
                    textures.push_back(StoreArt(files, name, across, flat.Height, "rgba", std::make_shared<const std::vector<std::uint8_t>>(std::move(slanted))));
                }
                slantedSidings[siding] = result;
                return result;
            };
            const float trimDepth = Depth(roofPlan.Trim());
            const auto selectedRoof = LotRoofPlan::Selection(lot);
            const auto erasingRoofs = LotRoofPlan::Erasing(lot);
            const auto ghostRoof = LotRoofPlan::Ghost(lot);
            const auto EdgeDepth = [&](const DrawnRoof& roof) -> float {
                if (!roof.Edge) return trimDepth;
                if (*roof.Edge == RoofEdge::None) return 0.f;
                return Depth(LotRoofPlan::DefaultTrim);
            };
            const auto EdgeColor = [&](const DrawnRoof& roof) -> RoofTrimColor {
                if (roof.Edge && *roof.Edge == RoofEdge::White) return RoofTrimColor::White;
                if (roof.Edge && *roof.Edge == RoofEdge::Matching) return RoofTrimColor::Matching;
                return roofPlan.TrimColor();
            };
            std::optional<int> selectionFilm;
            const auto SelectionFilm = [&]() -> int {
                if (selectionFilm) return *selectionFilm;
                files.Set(RoofSelectionTexture, std::make_shared<const std::vector<std::uint8_t>>(4 * 4 * 4, std::uint8_t{255}));
                selectionFilm = static_cast<int>(textures.size());
                textures.push_back(Texture{RoofSelectionTexture, 4, 4, "rgba"});
                return *selectionFilm;
            };
            std::vector<std::pair<RoofTrimColor, int>> boardTextures;
            const auto BoardTexture = [&](RoofTrimColor color) -> int {
                for (const auto& known : boardTextures)
                    if (known.first == color) return known.second;
                boardTextures.emplace_back(color, -1);
                std::size_t slot = boardTextures.size() - 1;
                EnsureGableArtwork();
                const int art = ResolveWallTexture(gableWallArtwork.get(), gameRoot, *gableWallMap, DynamicWallEntries(gameRoot), RoofBoardPattern, WallStyleArt::Base(1), 0,
                                                   false, 2, textures, files, gableWallTextures, &missingResources);
                ByteArray rgba;
                if (art >= 0 && TryGetFullArt(files, textures[static_cast<std::size_t>(art)], rgba)) {
                    const Texture artTexture = textures[static_cast<std::size_t>(art)];
                    auto band = RoofBoardBand(*rgba, artTexture.Width, artTexture.Height);
                    if (band) {
                        const bool matching = color == RoofTrimColor::Matching;
                        if (matching) {
                            if (const auto roofColor = AverageBmpColor(roofBytes)) TintRoofBoard(*band, *roofColor);
                        }
                        const std::string name = matching ? "roof-board-" + std::to_string(styleIndex) + ".rgba" : std::string("roof-board-white.rgba");
                        boardTextures[slot].second = static_cast<int>(textures.size());
                        textures.push_back(StoreArt(files, name, artTexture.Width, RoofBoardRows, "rgba", std::make_shared<const std::vector<std::uint8_t>>(std::move(*band))));
                    }
                }
                return boardTextures[slot].second;
            };
            std::map<std::uint32_t, std::optional<FlatImage>> dormerWindowArt;
            std::map<std::pair<int, std::uint32_t>, int> dormerTextures;
            const auto DormerFrontTexture = [&](int siding, std::uint32_t window) -> int {
                {
                    const auto cached = dormerTextures.find({siding, window});
                    if (cached != dormerTextures.end()) return cached->second;
                }
                auto art = dormerWindowArt.find(window);
                if (art == dormerWindowArt.end()) {
                    std::optional<FlatImage> flattened;
                    if (const auto entry = registry.Find(window)) {
                        if (const auto rendered = ObjectCatalog::RenderWallObject(*entry)) {
                            const auto& [renderedWidth, renderedHeight, canvas] = *rendered;
                            flattened = FlattenWallObject(canvas, renderedWidth, renderedHeight);
                        }
                    }
                    art = dormerWindowArt.emplace(window, std::move(flattened)).first;
                }
                int result = siding;
                ByteArray sidingBytes;
                if (art->second && TryGetFullArt(files, textures[static_cast<std::size_t>(siding)], sidingBytes)) {
                    const int width = textures[static_cast<std::size_t>(siding)].Width;
                    const int height = textures[static_cast<std::size_t>(siding)].Height;
                    const float pixelsPerUnit = static_cast<float>(height) / (EntityTransform::StoryHeight * gableWallHeights[siding]);
                    auto [composed, composedHeight] = ComposeDormerFront(*sidingBytes, width, height, *art->second,
                                                                         static_cast<int>(std::nearbyint(RoofShapeMesh::WindowSill * pixelsPerUnit)));
                    const std::string name = "dormer-" + std::to_string(siding) + "-" + Hex8(window) + ".rgba";
                    result = static_cast<int>(textures.size());
                    textures.push_back(StoreArt(files, name, width, composedHeight, "rgba", std::make_shared<const std::vector<std::uint8_t>>(std::move(composed))));
                    gableWallHeights[result] = gableWallHeights[siding] * static_cast<float>(composedHeight) / static_cast<float>(height);
                }
                dormerTextures[{siding, window}] = result;
                return result;
            };
            if (!prebuiltRoofCoverage) prebuiltRoofCoverage = LotRoofCoverage::Build(lot, totalStories, world.WalkOrder, &roofGrids);
            const auto CoverageAt = [&](int level) -> LotRoofCoverage* {
                std::shared_ptr<LotRoofCoverage> found;
                return prebuiltRoofCoverage->TryGetValue(level, found) ? found.get() : nullptr;
            };
            struct RoofShapeEntry {
                DrawnRoof Roof;
                float Base = 0;
                std::shared_ptr<const RoofShapeGeometry> Geometry;
            };
            std::map<int, std::vector<RoofShapeEntry>> shapesByLevel;
            const auto LevelShapes = [&](int level) -> const std::vector<RoofShapeEntry>& {
                const auto known = shapesByLevel.find(level);
                if (known != shapesByLevel.end()) return known->second;
                LotRoofCoverage* levelCoverage = CoverageAt(level);
                std::vector<DrawnRoof> candidates;
                if (levelCoverage != nullptr) {
                    candidates = levelCoverage->Roofs();
                } else {
                    candidates = roofPlan.OnLevel(level);
                    const auto autoRoofs = RoofFootprint::AutoRoofs(lot, level, world.WalkOrder, roofPlan.Auto());
                    candidates.insert(candidates.end(), autoRoofs.begin(), autoRoofs.end());
                }
                std::vector<RoofShapeEntry> built;
                for (const auto& roof : candidates) {
                    if (!(roof.Right() <= lotSize && roof.Bottom() <= lotSize)) continue;
                    const float dormerBase = roof.Shape == RoofShape::Dormer ? (levelCoverage != nullptr ? levelCoverage->DormerBase(roof, settings.Pitch()) : 0.f) : 0.f;
                    RoofShapeEntry entry;
                    entry.Roof = roof;
                    entry.Base = dormerBase;
                    entry.Geometry = levelCoverage != nullptr
                                         ? std::make_shared<const RoofShapeGeometry>(levelCoverage->Shape(roof, settings.Pitch(), dormerBase, EdgeDepth(roof)))
                                         : std::make_shared<const RoofShapeGeometry>(RoofShapeMesh::Build(roof, settings.Pitch(), dormerBase, EdgeDepth(roof)));
                    built.push_back(std::move(entry));
                }
                return shapesByLevel.emplace(level, std::move(built)).first->second;
            };
            const auto Placed = [&](const DrawnRoof& roof, int level, const std::vector<RoofMeshVertex>& surface) {
                const float altitude = static_cast<float>(level) * EntityTransform::StoryHeight +
                                       (Elevation(static_cast<float>(roof.X), static_cast<float>(roof.Y)) + RoofLift(roof)) / 40;
                std::vector<RoofMeshVertex> result = surface;
                for (auto& vertex : result) vertex.Height = altitude + vertex.Height;
                return result;
            };
            RoofShade shade(lotSize);
            const int maxRoofLevel = std::min(LotGeometry::IsBasement(viewLevel) ? 0 : viewLevel, totalStories);
            for (int level = 1; level <= maxRoofLevel; level++) {
                for (const auto& shape : LevelShapes(level))
                    if (!ghostRoof || !shape.Roof.SamePlace(*ghostRoof)) shade.AddSurface(Placed(shape.Roof, level, shape.Geometry->Surface));
                if (level < maxRoofLevel) {
                    if (const LotRoofCoverage* below = CoverageAt(level)) {
                        for (int y = 0; y < lotSize; y++)
                            for (int x = 0; x < lotSize; x++)
                                if (below->UnderUpperFloor(x, y))
                                    shade.AddBlock(x, y, static_cast<float>(level + 1) * EntityTransform::StoryHeight +
                                                             (Elevation(static_cast<float>(x), static_cast<float>(y)) + TileTop(x, y)) / 40);
                    }
                }
            }
            int shadeTexture = -1;
            const auto ShadeFilm = [&]() -> int {
                if (shadeTexture >= 0) return shadeTexture;
                files.Set(RoofShadeTexture, std::make_shared<const std::vector<std::uint8_t>>(RoofShadeBytes()));
                shadeTexture = static_cast<int>(textures.size());
                textures.push_back(Texture{RoofShadeTexture, 2, RoofShadeRows, "rgba"});
                return shadeTexture;
            };
            const auto ToPlaced = [](const std::vector<RoofMeshVertex>& vertices, float altitude) {
                std::vector<PlacedVertex> result;
                result.reserve(vertices.size());
                for (const auto& vertex : vertices) result.push_back({Base::Vector3(vertex.X, altitude + vertex.Height, vertex.Y), vertex.U, vertex.V});
                return result;
            };
            const auto MakeRoofMesh = [&](int meshTexture, std::vector<Vertex> vertices, int level, const RoofSurface& roofSurface,
                                          std::optional<std::vector<float>> tint = std::nullopt) {
                Mesh mesh;
                mesh.Texture = meshTexture;
                mesh.ObjectID = 0;
                mesh.Depth = 0;
                mesh.Vertices = std::move(vertices);
                mesh.Level = level;
                mesh.Room = 0;
                mesh.Unlit = false;
                mesh.Layer = 2;
                mesh.Roof = roofSurface;
                mesh.Tint = std::move(tint);
                meshes.push_back(std::move(mesh));
            };
            const auto TintOf = [](const std::array<float, 4>& tint) { return std::optional<std::vector<float>>(std::vector<float>(tint.begin(), tint.end())); };
            for (int level = 1; level <= maxRoofLevel; level++) {
                std::vector<Vertex> vertices;
                std::vector<std::pair<int, std::vector<Vertex>>> gableVertices;
                std::vector<Vertex> selectedVertices, erasingVertices, ghostWashVertices, outlineVertices, refusedOutlineVertices;
                std::vector<std::pair<std::tuple<int, bool, bool>, std::vector<Vertex>>> ghostVertices;
                const auto GhostList = [&](int ghostTexture, bool erasing, bool gable) -> std::vector<Vertex>& {
                    const std::tuple<int, bool, bool> key{ghostTexture, erasing, gable};
                    for (auto& known : ghostVertices)
                        if (known.first == key) return known.second;
                    ghostVertices.emplace_back(key, std::vector<Vertex>());
                    return ghostVertices.back().second;
                };
                std::vector<Vertex> shadeVertices, edgeVertices;
                std::vector<std::pair<RoofTrimColor, std::vector<Vertex>>> boardVertices;
                const auto EmitTrim = [&](const std::vector<PlacedVertex>& all, float depth, RoofTrimColor color) {
                    std::vector<PlacedVertex> edge, board;
                    for (std::size_t index = 0; index + 2 < all.size(); index += 3) {
                        const PlacedVertex* triangle = &all[index];
                        if (std::max(triangle[0].V, std::max(triangle[1].V, triangle[2].V)) <= RoofShapeMesh::TrimShingleShare + 1e-4f) {
                            for (int k = 0; k < 3; k++) edge.push_back({triangle[k].Position, triangle[k].U * 2.f, triangle[k].V * depth * 2.f});
                        } else {
                            for (int k = 0; k < 3; k++)
                                board.push_back({triangle[k].Position, triangle[k].U,
                                                 (triangle[k].V - RoofShapeMesh::TrimShingleShare) / (1.f - RoofShapeMesh::TrimShingleShare)});
                        }
                    }
                    EmitRoofTriangles(edge, edgeVertices, level, -0.0002f);
                    if (BoardTexture(color) >= 0) {
                        std::vector<Vertex>* list = nullptr;
                        for (auto& known : boardVertices)
                            if (known.first == color) list = &known.second;
                        if (list == nullptr) {
                            boardVertices.emplace_back(color, std::vector<Vertex>());
                            list = &boardVertices.back().second;
                        }
                        EmitRoofTriangles(board, *list, level, -0.0002f);
                    }
                };
                if (roofPlan.Auto() == AutoRoofStyle::Classic) {
                    const RoofGrid& grid = *roofGrids.Find(level);
                    std::optional<std::vector<RoofMeshVertex>> classic;
                    if (trimDepth > 0) classic.emplace();
                    for (int row = 1; row < std::min(grid.Size() - 1, lotSize * 2); row++) {
                        for (int column = 1; column < std::min(grid.Size() - 1, lotSize * 2); column++) {
                            if (!grid.Has(row, column)) continue;
                            // Sample base tile elevation so overhanging eaves do not warp with neighbor terrain.
                            const float altitude = static_cast<float>(level) * EntityTransform::StoryHeight +
                                                   (Elevation(static_cast<float>(column / 2), static_cast<float>(row / 2)) + RoofCellLift(grid, row, column)) / 40;
                            const auto cell = RoofCellMesh::Build(grid, row, column, settings.Pitch());
                            if (classic) {
                                for (auto vertex : cell) {
                                    vertex.Height = altitude + vertex.Height;
                                    classic->push_back(vertex);
                                }
                            }
                            EmitRoofTriangles(ToPlaced(cell, altitude), vertices, level);
                        }
                    }
                    if (classic && !classic->empty()) {
                        const auto trimmed = RoofShapeMesh::EaveTrim(*classic, trimDepth);
                        std::vector<PlacedVertex> trimPlaced;
                        for (const auto& vertex : trimmed) trimPlaced.push_back({Base::Vector3(vertex.X, vertex.Height, vertex.Y), vertex.U, vertex.V});
                        EmitTrim(trimPlaced, trimDepth, roofPlan.TrimColor());
                    }
                }
                LotRoofCoverage* levelCoverage = CoverageAt(level);
                const auto& shapes = LevelShapes(level);
                std::uint16_t levelPattern = 0;
                if (const auto exterior = ExteriorPattern(level)) {
                    levelPattern = *exterior;
                } else {
                    // GroupBy(pattern).MaxBy(group.Count()): groups in first-seen order, the first largest wins.
                    std::vector<std::pair<std::uint16_t, int>> groups;
                    for (const auto& shape : shapes) {
                        for (const auto& face : shape.Geometry->Walls) {
                            const auto pattern = GablePattern(level, face);
                            if (!pattern) continue;
                            auto found = std::find_if(groups.begin(), groups.end(), [&](const auto& group) { return group.first == *pattern; });
                            if (found == groups.end()) groups.emplace_back(*pattern, 1);
                            else found->second++;
                        }
                    }
                    int bestCount = 0;
                    for (const auto& group : groups) {
                        if (group.second > bestCount) {
                            bestCount = group.second;
                            levelPattern = group.first;
                        }
                    }
                }
                for (const auto& shape : shapes) {
                    const DrawnRoof& roof = shape.Roof;
                    const float dormerBase = shape.Base;
                    const RoofShapeGeometry& geometry = *shape.Geometry;
                    const float altitude = static_cast<float>(level) * EntityTransform::StoryHeight +
                                           (Elevation(static_cast<float>(roof.X), static_cast<float>(roof.Y)) + RoofLift(roof)) / 40;
                    std::optional<bool> ghost;
                    if (std::any_of(erasingRoofs.begin(), erasingRoofs.end(), [&](const DrawnRoof& erasing) { return roof.SamePlace(erasing); })) ghost = true;
                    else if (ghostRoof && roof.SamePlace(*ghostRoof)) ghost = false;
                    EmitRoofTriangles(ToPlaced(geometry.Surface, altitude), ghost ? GhostList(texture, *ghost, false) : vertices, level,
                                      ghost && !*ghost ? RoofGhostBias : 0.f);
                    if (ghost)
                        EmitRoofTriangles(ToPlaced(geometry.Surface, altitude), *ghost ? erasingVertices : ghostWashVertices, level,
                                          *ghost ? RoofMarkBias : RoofGhostBias + RoofMarkBias);
                    if (ghostRoof && roof.SamePlace(*ghostRoof)) {
                        std::vector<PlacedVertex> outline;
                        for (const auto& vertex : RoofFootprintOutline(roof, altitude)) outline.push_back({vertex.Position, vertex.U, vertex.V});
                        EmitRoofTriangles(outline, ghost && *ghost ? refusedOutlineVertices : outlineVertices, level, RoofGhostBias + RoofMarkBias * 2.f);
                    }
                    if (!ghost) {
                        const auto film = shade.Film(Placed(roof, level, geometry.Surface));
                        if (!film.empty()) {
                            std::vector<PlacedVertex> filmPlaced;
                            for (const auto& vertex : film) filmPlaced.push_back({Base::Vector3(vertex.X, vertex.Height, vertex.Y), vertex.U, RoofShadeV(vertex.V)});
                            EmitRoofTriangles(filmPlaced, shadeVertices, level, RoofShadeBias);
                        }
                    }
                    if (!ghost && selectedRoof && roof.SamePlace(*selectedRoof)) EmitRoofTriangles(ToPlaced(geometry.Surface, altitude), selectedVertices, level, RoofMarkBias);
                    if (!ghost && !geometry.Trim.empty()) EmitTrim(ToPlaced(geometry.Trim, altitude), EdgeDepth(roof), EdgeColor(roof));
                    for (std::size_t faceIndex = 0; faceIndex < geometry.Walls.size(); faceIndex++) {
                        const RoofWallFace& face = geometry.Walls[faceIndex];
                        if (face.Vertices.empty()) continue;
                        const auto camOut = camera.CameraPoint(static_cast<float>(face.OutwardX), static_cast<float>(face.OutwardY)) - camera.CameraPoint(0, 0);
                        if (camOut.X + camOut.Y <= 0.f) continue;
                        const bool dormerEnd = roof.Shape == RoofShape::Dormer && faceIndex < 2;
                        const auto startCam = camera.CameraPoint(static_cast<float>(face.OutwardX != 0 ? face.Line : face.From), static_cast<float>(face.OutwardX != 0 ? face.From : face.Line));
                        const auto finishCam = camera.CameraPoint(static_cast<float>(face.OutwardX != 0 ? face.Line : face.To), static_cast<float>(face.OutwardX != 0 ? face.To : face.Line));
                        const bool forwardTo = finishCam.X + finishCam.Y >= startCam.X + startCam.Y;
                        std::vector<RoofMeshVertex> faceVertices;
                        if (roof.Shape == RoofShape::Dormer) {
                            faceVertices = face.Vertices;
                        } else if (face.OutwardX != 0) {
                            faceVertices = RoofShapeMesh::Clip(face.Vertices, [&](int, int ty) { return forwardTo ? ty >= face.To : ty < face.From; });
                        } else {
                            faceVertices = RoofShapeMesh::Clip(face.Vertices, [&](int tx, int) { return forwardTo ? tx >= face.To : tx < face.From; });
                        }
                        if (faceVertices.empty()) continue;
                        const auto start = camera.Project(static_cast<float>(face.OutwardX != 0 ? face.Line : face.From), static_cast<float>(face.OutwardX != 0 ? face.From : face.Line), 0);
                        const auto finish = camera.Project(static_cast<float>(face.OutwardX != 0 ? face.Line : face.To), static_cast<float>(face.OutwardX != 0 ? face.To : face.Line), 0);
                        const bool descending = (finish.X - start.X) * (finish.Y - start.Y) > 0;
                        const bool flipU = finish.X < start.X;
                        int gableTexture = GableTexture(roof.Shape == RoofShape::Dormer ? levelPattern : GablePattern(level, face).value_or(levelPattern), descending);
                        if (gableTexture < 0) continue;
                        if (dormerEnd && roof.Window != 0 && levelCoverage != nullptr && static_cast<int>(faceIndex) == levelCoverage->DormerFrontWall(roof, settings.Pitch()))
                            gableTexture = DormerFrontTexture(gableTexture, roof.Window);
                        const float textureHeight = EntityTransform::StoryHeight * gableWallHeights[gableTexture];
                        const int slanted = roof.Shape == RoofShape::Dormer ? gableTexture : SlantedSiding(gableTexture, descending);
                        const bool slants = slanted != gableTexture;
                        gableTexture = slanted;
                        const auto leftEnd = finish.X < start.X ? finish : start;
                        const int slantWidth = textures[static_cast<std::size_t>(gableTexture)].Width;
                        const int slantHeight = textures[static_cast<std::size_t>(gableTexture)].Height;
                        const float textureFloor = dormerEnd ? dormerBase : 0.f;
                        std::vector<Vertex>* list;
                        if (ghost) {
                            list = &GhostList(gableTexture, *ghost, true);
                        } else {
                            list = nullptr;
                            for (auto& known : gableVertices)
                                if (known.first == gableTexture) list = &known.second;
                            if (list == nullptr) {
                                gableVertices.emplace_back(gableTexture, std::vector<Vertex>());
                                list = &gableVertices.back().second;
                            }
                        }
                        const float skirt = roof.Shape != RoofShape::Dormer ? 0.02f : 0.f;
                        std::vector<PlacedVertex> wallPlaced;
                        wallPlaced.reserve(faceVertices.size());
                        for (const auto& vertex : faceVertices) {
                            const float h = vertex.Height <= 1e-4f ? -skirt : vertex.Height;
                            if (slants) {
                                const auto point = camera.Project(vertex.X, vertex.Y, h * 40);
                                wallPlaced.push_back({Base::Vector3(vertex.X, altitude + h, vertex.Y), (point.X - leftEnd.X) * 2 / static_cast<float>(slantWidth),
                                                      (point.Y - leftEnd.Y) * 2 / static_cast<float>(slantHeight)});
                            } else {
                                const float u = flipU ? -vertex.U : vertex.U;
                                wallPlaced.push_back({Base::Vector3(vertex.X, altitude + h, vertex.Y), u, -(h - textureFloor) / textureHeight});
                            }
                        }
                        EmitRoofTriangles(wallPlaced, *list, level, ghost && !*ghost ? RoofGhostBias : 0.f, roof.Shape != RoofShape::Dormer);
                    }
                }
                if (!vertices.empty()) MakeRoofMesh(texture, std::move(vertices), level, material);
                if (!edgeVertices.empty()) MakeRoofMesh(texture, std::move(edgeVertices), level, gableMaterial, TintOf(RoofEdgeTint));
                RoofSurface overlayMaterial = material;
                overlayMaterial.Part = "edge";
                if (!shadeVertices.empty()) MakeRoofMesh(ShadeFilm(), std::move(shadeVertices), level, overlayMaterial);
                if (!selectedVertices.empty()) MakeRoofMesh(SelectionFilm(), std::move(selectedVertices), level, overlayMaterial, TintOf(RoofSelectedTint));
                for (auto& [key, list] : ghostVertices) {
                    const auto& [ghostTexture, ghostErasing, ghostGable] = key;
                    MakeRoofMesh(ghostTexture, std::move(list), level, ghostGable ? gableMaterial : material, TintOf(ghostErasing ? RoofErasingGhostTint : RoofGhostTint));
                }
                if (!ghostWashVertices.empty()) MakeRoofMesh(SelectionFilm(), std::move(ghostWashVertices), level, overlayMaterial, TintOf(RoofGhostWashTint));
                if (!erasingVertices.empty()) MakeRoofMesh(SelectionFilm(), std::move(erasingVertices), level, overlayMaterial, TintOf(RoofErasingTint));
                if (!outlineVertices.empty()) MakeRoofMesh(SelectionFilm(), std::move(outlineVertices), level, overlayMaterial, TintOf(RoofOutlineTint));
                if (!refusedOutlineVertices.empty()) MakeRoofMesh(SelectionFilm(), std::move(refusedOutlineVertices), level, overlayMaterial, TintOf(RoofRefusedOutlineTint));
                for (auto& [color, list] : boardVertices) MakeRoofMesh(BoardTexture(color), std::move(list), level, gableMaterial);
                for (auto& [gableTexture, list] : gableVertices) MakeRoofMesh(gableTexture, std::move(list), level, gableMaterial);
            }
        }
    }
    if (lotThumbnail && !animating && house != 99) {
        RoofCoverageByLevel coverageByLevel;
        if (prebuiltRoofCoverage) {
            for (const auto& [coverageLevel, coverage] : *prebuiltRoofCoverage) coverageByLevel.Set(coverageLevel, coverage);
        }
        EmitThumbnailAmbientOcclusion(lot, world, registry, lotSize, viewLevel, camera, heights, baseHeight, [&](int tx, int ty) { return IsInThumbnailLot(tx, ty); },
                                      prebuiltRoofCoverage ? &coverageByLevel : nullptr, shadowedObjectTiles, textures, files, sprites, meshes, meshVertices);
    }

    std::vector<SceneLighting::Light> lights;
    std::vector<SceneLighting::Window> windows;
    const std::vector<SceneLighting::Light>* cachedLights = nullptr;
    const std::vector<SceneLighting::Window>* cachedWindows = nullptr;
    Lap("avatars");
    if (useSubTickCache) {
        cachedLights = &*kept.CachedSubTickLights;
        cachedWindows = &*kept.CachedSubTickWindows;
    } else {
        const auto EmitWindowCells = [&](int wx, int wy, int wLevel, int wDirection, int wPlacement) {
            if (wx < 0 || wy < 0 || wx >= Size || wy >= Size || wLevel < 1) return;
            if ((wDirection & 1) != 0 || (wPlacement & 0x0f) == 0) {
                windows.push_back(SceneLighting::Window{wx, wy, wLevel, -1});
                return;
            }
            const int wDir = (wDirection & 7) >> 1;
            for (int bit = 0; bit < 4; bit++) {
                if ((wPlacement & (1 << bit)) == 0) continue;
                const int side = (wDir + bit) & 3;
                windows.push_back(SceneLighting::Window{wx, wy, wLevel, side});
                int nx, ny;
                switch (side) {
                    case 0: nx = wx; ny = wy - 1; break;
                    case 1: nx = wx + 1; ny = wy; break;
                    case 2: nx = wx; ny = wy + 1; break;
                    default: nx = wx - 1; ny = wy; break;
                }
                if (nx >= 0 && ny >= 0 && nx < Size && ny < Size) windows.push_back(SceneLighting::Window{nx, ny, wLevel, (side + 2) & 3});
            }
        };
        std::optional<Base::HashSet<std::int16_t>> emittedFireplaces;
        for (XObject* item : world.WalkOrder) {
            if (SceneLighting::IsWindow(*item))
                EmitWindowCells(item->Position.X >> 4, item->Position.Y >> 4, item->Position.Height, (*item)[ObjectData::Direction], (*item)[ObjectData::WallPlacementFlags]);
            if (!SceneLighting::IsLightSource(*item) || Hidden(item->Position.Height) || LotGeometry::IsBasement(item->Position.Height) != viewingBasement) continue;
            const auto fireKind = SceneLighting::FireKind(*item);
            float lightX = static_cast<float>(item->Position.X) / 16.f;
            float lightY = static_cast<float>(item->Position.Y) / 16.f;
            int strength = SceneLighting::LightStrength(*item, fireKind);
            if (fireKind == SceneLighting::FireLightKind::Fireplace) {
                if (emittedFireplaces && emittedFireplaces->Contains(item->Id)) continue;
                if (!emittedFireplaces) emittedFireplaces.emplace();
                float sumX = 0.f, sumY = 0.f;
                int count = 0;
                int maxStrength = 0;
                for (XObject* member : world.MultiTileMembers(item)) {
                    emittedFireplaces->Add(member->Id);
                    if (!SceneLighting::IsLightSource(*member) || Hidden(member->Position.Height) || LotGeometry::IsBasement(member->Position.Height) != viewingBasement) continue;
                    sumX += static_cast<float>(member->Position.X) / 16.f;
                    sumY += static_cast<float>(member->Position.Y) / 16.f;
                    count++;
                    maxStrength = std::max(maxStrength, SceneLighting::LightStrength(*member, fireKind));
                }
                if (count > 0) {
                    lightX = sumX / static_cast<float>(count);
                    lightY = sumY / static_cast<float>(count);
                    strength = maxStrength;
                }
                const auto [fx, fy] = LotGeometry::FootprintOffset((*item)[ObjectData::Direction]);
                lightX += (static_cast<float>(fx) / 16.f) * 0.38f;
                lightY += (static_cast<float>(fy) / 16.f) * 0.38f;
            }
            const float altitude = EntityTransform::StoryBase(item->Position.Height) + (Elevation(lightX, lightY) + Lift(lightX, lightY, item->Position.Height)) / 40 +
                                   SceneLighting::LightLiftFor(fireKind);
            const auto point = camera.Project(lightX, lightY, altitude * 40);
            const auto toward = camera.CameraPoint(lightX, lightY);
            lights.push_back(SceneLighting::Light{point.X, point.Y, toward.X + toward.Y + 0.8f * altitude, strength, item->Position.Height,
                                                  fireKind != SceneLighting::FireLightKind::None});
        }
        if (!hasLiveObjects && world.SavedLotObjects) {
            for (const auto& saved : world.SavedLotObjects->Objects()) {
                if (!saved.Decoded || (saved.Decoded->Data.at(static_cast<std::size_t>(ObjectData::FlagField2)) & 0x4000) == 0) continue;
                if (world.ObjectById(saved.ObjectId) != nullptr) continue;
                const auto& state = *saved.Decoded;
                EmitWindowCells(state.Values0x108.at(4) >> 4, state.Values0x108.at(5) >> 4, state.Value0x110 & 0xff,
                                state.Data.at(static_cast<std::size_t>(ObjectData::Direction)), state.Data.at(static_cast<std::size_t>(ObjectData::WallPlacementFlags)));
            }
        }
        if (animating && directAnimation) {
            kept.CachedSubTickLights = lights;
            kept.CachedSubTickWindows = windows;
            kept.LastAnimatedUpdates = updates;
        }
    }

    const auto activeOverhead = world.ActiveOverheadFeedback();
    std::vector<OverheadFeedbackRecord> overheadFeedback;
    overheadFeedback.reserve(activeOverhead.size());
    for (const auto& evt : activeOverhead) {
        const auto found = personBasePoints.find(evt.PersonId);
        if (found == personBasePoints.end()) continue;
        const auto& [ptX, ptY, ptLevel] = found->second;
        const char* kind;
        switch (evt.Kind) {
            case OverheadFeedbackKind::Currency: kind = "currency"; break;
            case OverheadFeedbackKind::SkillUp: kind = "skillUp"; break;
            case OverheadFeedbackKind::Magenta: kind = "magenta"; break;
            default: kind = "currency"; break;
        }
        const int remaining = std::max(0, evt.ExpiresAtTick - world.Clock.Ticks);
        OverheadFeedbackRecord record;
        record.ObjectID = evt.PersonId;
        record.Kind = kind;
        record.Text = evt.Text;
        record.BackgroundRgb = evt.BackgroundRgb;
        record.ForegroundRgb = evt.ForegroundRgb;
        record.Delta = evt.Delta;
        record.X = ptX;
        record.Y = ptY;
        record.Level = ptLevel;
        record.StackIndex = evt.StackIndex;
        record.RemainingTicks = remaining;
        overheadFeedback.push_back(std::move(record));
    }

    if (animating) {
        bool voxelMapUpdated = false;
        if (nextObjectPositions) kept.LastObjectPositions = std::move(*nextObjectPositions);
        if (voxelStamps != nullptr) {
            if (!kept.CachedVoxelStamps || kept.CachedVoxelLotSize != lotSize || kept.CachedVoxelCameraOrientation != camera.Orientation() ||
                !VoxelStampsStructureEqual(kept.CachedVoxelStamps, *voxelStamps)) {
                if (!voxelStamps->empty()) {
                    kept.CachedVoxelMap = BuildOrthoDepthMap(lotSize, camera.Orientation(), *voxelStamps, Elevation,
                                                             foundation ? std::function<float(float, float)>([&](float x, float y) { return Lift(x, y); }) : nullptr);
                } else {
                    kept.CachedVoxelMap.reset();
                }
                kept.CachedVoxelLotSize = lotSize;
                kept.CachedVoxelCameraOrientation = camera.Orientation();
                kept.CachedVoxelBaseHeight = baseHeight;
                kept.CachedVoxelHeights = heights;
                kept.CachedVoxelStamps = *voxelStamps;
                voxelMapUpdated = true;
            }
        }
        Lap("animation");
        if (ProfileEnabled && sequence % 60 == 0) std::cerr << "Animation phases (ms):" << lapText << std::endl;
        const bool animatingInMemory = InMemorySessionAssets::IsInMemoryPath(directory);
        for (const auto& [name, bytes] : files) {
            const std::string target = Base::Path::Combine(directory, name);
            if (!kept.Written.Add(name) && (!animatingInMemory || InMemorySessionAssets::ContainsFile(target))) continue;
            if (animatingInMemory) InMemorySessionAssets::StoreFile(target, bytes);
            else Base::WriteAllBytes(target, *bytes);
        }
        const float dx = kept.ShiftX;
        const float dy = kept.ShiftY;
        const std::size_t lightCount = cachedLights != nullptr ? cachedLights->size() : lights.size();
        std::vector<SceneLighting::Light> shiftedLights;
        shiftedLights.reserve(lightCount);
        for (std::size_t i = 0; i < lightCount; i++) {
            SceneLighting::Light light = cachedLights != nullptr ? (*cachedLights)[i] : lights[i];
            light.X = light.X + dx;
            light.Y = light.Y + dy;
            shiftedLights.push_back(light);
        }
        std::optional<SceneLighting::State> animatedLighting;
        if (baseLighting) {
            animatedLighting = *baseLighting;
            animatedLighting->Lights = std::move(shiftedLights);
            animatedLighting->Windows = cachedWindows != nullptr ? *cachedWindows : windows;
        }
        const int baseTextureCount = kept.BaseTextureCount;
        const int newTextureCount = static_cast<int>(textures.size()) - baseTextureCount;
        std::vector<Texture> animatedTextures;
        if (newTextureCount > 0) animatedTextures.assign(textures.begin() + baseTextureCount, textures.end());

        // The C# reuses the shifted sprite records of the previous frame when the shift is unchanged; the values are
        // the same either way, so each frame builds them afresh.
        SpriteList animatedSprites;
        if (!sprites.empty()) {
            std::vector<std::pair<float, int>> order;
            order.reserve(sprites.size());
            for (std::size_t i = 0; i < sprites.size(); i++) {
                if (sprites[i].ObjectID <= 0) continue;
                order.emplace_back(sprites[i].Depth, static_cast<int>(i));
            }
            // Array.Sort of (float, int) tuples: float.CompareTo puts NaN first, then the index breaks ties.
            std::sort(order.begin(), order.end(), [](const std::pair<float, int>& a, const std::pair<float, int>& b) {
                const bool aNaN = Base::IsNaN(a.first), bNaN = Base::IsNaN(b.first);
                if (aNaN != bNaN) return aNaN;
                if (!aNaN && a.first != b.first) return a.first < b.first;
                return a.second < b.second;
            });
            for (const auto& entry : order) {
                SceneSprite shifted = sprites[static_cast<std::size_t>(entry.second)];
                shifted.X = shifted.X + dx;
                shifted.Y = shifted.Y + dy;
                animatedSprites.push_back(std::move(shifted));
            }
        }
        kept.ShiftedSpritesX = dx;
        kept.ShiftedSpritesY = dy;

        int dynamicMeshCount = 0;
        for (const auto& mesh : meshes)
            if (mesh.ObjectID > 0) dynamicMeshCount++;
        const auto ShiftAnimationShadow = [&](const std::optional<ZoomImage>& shadow) -> std::optional<ZoomImage> {
            if (!shadow) return std::nullopt;
            ZoomImage shifted = *shadow;
            shifted.X = shadow->X + dx;
            shifted.Y = shadow->Y + dy;
            return shifted;
        };
        std::vector<CensorRect> shiftedCensors;
        shiftedCensors.reserve(censorRects.size());
        for (const auto& rect : censorRects) {
            CensorRect shifted = rect;
            shifted.X = rect.X + dx;
            shifted.Y = rect.Y + dy;
            shiftedCensors.push_back(shifted);
        }
        std::optional<std::vector<OverheadFeedbackRecord>> shiftedOverhead;
        if (!overheadFeedback.empty()) {
            shiftedOverhead.emplace();
            for (const auto& o : overheadFeedback) {
                OverheadFeedbackRecord shifted = o;
                shifted.X = o.X + dx;
                shifted.Y = o.Y + dy;
                shiftedOverhead->push_back(std::move(shifted));
            }
        }
        std::optional<std::vector<SkillMeterRecord>> shiftedMeters;
        if (!skillMeters.empty()) {
            shiftedMeters.emplace();
            for (const auto& m : skillMeters) {
                SkillMeterRecord shifted = m;
                shifted.X = m.X + dx;
                shifted.Y = m.Y + dy;
                shiftedMeters->push_back(shifted);
            }
        }
        std::optional<std::vector<int>> nonInteractiveArr;
        if (nonInteractiveIds.Count() != 0) {
            nonInteractiveArr.emplace();
            for (const int id : nonInteractiveIds) nonInteractiveArr->push_back(id);
        }
        if (directAnimation) {
            auto frame = std::make_shared<DirectAnimationFrame>();
            frame->BaseRevision = revision;
            frame->Sequence = sequence;
            frame->Updates = updates;
            frame->TextureStart = baseTextureCount;
            frame->Lighting = std::move(animatedLighting);
            frame->Textures = std::move(animatedTextures);
            frame->Sprites = std::move(animatedSprites);
            frame->Meshes.reserve(static_cast<std::size_t>(dynamicMeshCount));
            for (const auto& mesh : meshes) {
                if (mesh.ObjectID <= 0) continue;
                DirectAnimationMesh direct;
                direct.Texture = mesh.Texture;
                direct.ObjectID = mesh.ObjectID;
                direct.Depth = mesh.Depth;
                direct.Level = mesh.Level;
                direct.Room = mesh.Room;
                direct.FloorShadow = ShiftAnimationShadow(mesh.FloorShadow);
                direct.FloorShadowNear = ShiftAnimationShadow(mesh.FloorShadowNear);
                direct.FloorShadowFar = ShiftAnimationShadow(mesh.FloorShadowFar);
                direct.Vertices = mesh.Vertices;
                direct.ShiftX = dx;
                direct.ShiftY = dy;
                direct.Tint = mesh.Tint;
                direct.Indicator = mesh.Indicator;
                frame->Meshes.push_back(std::move(direct));
            }
            frame->CensorRects = std::move(shiftedCensors);
            frame->OverheadFeedback = std::move(shiftedOverhead);
            frame->SkillMeters = std::move(shiftedMeters);
            frame->VoxelMap = kept.CachedVoxelMap;
            frame->VoxelMapUpdated = voxelMapUpdated;
            frame->NonInteractiveObjectIds = std::move(nonInteractiveArr);
            return BuildResult(std::move(frame));
        }

        AnimatedJsonPayload payload;
        payload.BaseRevision = revision;
        payload.Sequence = sequence;
        payload.Updates = updates;
        payload.TextureStart = baseTextureCount;
        payload.Lighting = std::move(animatedLighting);
        {
            std::vector<std::string> sortedMissing;
            for (const auto& name : missingResources) sortedMissing.push_back(name);
            std::stable_sort(sortedMissing.begin(), sortedMissing.end(), [](const std::string& a, const std::string& b) { return Base::CompareCulture(a, b) < 0; });
            payload.MissingResources = std::move(sortedMissing);
        }
        payload.Textures = std::move(animatedTextures);
        payload.Sprites = std::move(animatedSprites);
        for (const auto& mesh : meshes) {
            if (mesh.ObjectID <= 0) continue;
            Mesh shifted;
            shifted.Texture = mesh.Texture;
            shifted.ObjectID = mesh.ObjectID;
            shifted.Depth = mesh.Depth;
            shifted.Level = mesh.Level;
            shifted.Room = mesh.Room;
            shifted.FloorShadow = ShiftAnimationShadow(mesh.FloorShadow);
            shifted.FloorShadowNear = ShiftAnimationShadow(mesh.FloorShadowNear);
            shifted.FloorShadowFar = ShiftAnimationShadow(mesh.FloorShadowFar);
            shifted.Tint = mesh.Tint;
            shifted.Indicator = mesh.Indicator;
            shifted.Vertices = mesh.Vertices;
            payload.Meshes.push_back(AnimatedMeshJson(shifted, dx, dy));
        }
        payload.CensorRects = std::move(shiftedCensors);
        payload.OverheadFeedback = std::move(shiftedOverhead);
        payload.SkillMeters = std::move(shiftedMeters);
        if (voxelMapUpdated) payload.VoxelMap = kept.CachedVoxelMap;
        payload.VoxelMapCleared = voxelMapUpdated && !kept.CachedVoxelMap;
        payload.NonInteractiveObjectIds = std::move(nonInteractiveArr);
        return BuildResult(payload.ToJson());
    }
    std::optional<std::vector<std::vector<SceneSprite>>> scenery;
    std::optional<std::vector<SceneryType>> sceneryTypes;
    if (!lotThumbnail && SurroundingPlants) {
        if (prevStatic != nullptr && prevStatic->HasCachedScenery) {
            scenery = std::move(prevStatic->CachedScenery);
            sceneryTypes = std::move(prevStatic->CachedSceneryTypes);
        } else {
            auto built = BuildSceneryPrototypes(world, registry, camera, house, TerrainType(house), 255, *shadowParts, spriteModifier.get(), spriteVariant, textures, files,
                                                spriteTextures, spriteDepthTextures, FloorShadowAtFn);
            scenery = std::move(built.Prototypes);
            sceneryTypes = std::move(built.Types);
        }
    }

    const float placementLift = EntityTransform::StoryBase(viewLevel) * 40;
    const auto IsOnLotBoundsItem = [&](int objectId) { return objectId < OffLotTransitManager::SyntheticIdBase && !nonInteractiveIds.Contains(static_cast<int>(objectId)); };

    const std::size_t staticMeshCount = exportedStaticMeshCount.value_or(0);
    float staticMinX, staticMaxX, staticMinY, staticMaxY;
    if (prevStatic != nullptr && prevStatic->HasStaticBounds) {
        staticMinX = prevStatic->StaticMinX;
        staticMaxX = prevStatic->StaticMaxX;
        staticMinY = prevStatic->StaticMinY;
        staticMaxY = prevStatic->StaticMaxY;
    } else {
        staticMinX = std::numeric_limits<float>::max();
        staticMaxX = std::numeric_limits<float>::lowest();
        staticMinY = std::numeric_limits<float>::max();
        staticMaxY = std::numeric_limits<float>::lowest();
        for (const auto& v : terrain) {
            if (v.X < staticMinX) staticMinX = v.X;
            if (v.X > staticMaxX) staticMaxX = v.X;
            const float liftedY = v.Y - placementLift;
            if (liftedY < staticMinY) staticMinY = liftedY;
            if (v.Y < staticMinY) staticMinY = v.Y;
            if (v.Y > staticMaxY) staticMaxY = v.Y;
            if (liftedY > staticMaxY) staticMaxY = liftedY;
        }
        for (const auto& entry : meshVertices) {
            const Vertex& v = std::get<0>(entry);
            if (v.X < staticMinX) staticMinX = v.X;
            if (v.X > staticMaxX) staticMaxX = v.X;
            if (v.Y < staticMinY) staticMinY = v.Y;
            if (v.Y > staticMaxY) staticMaxY = v.Y;
        }
        for (std::size_t i = 0; i < staticMeshCount; i++) {
            for (const auto& v : meshes[i].Vertices) {
                if (v.X < staticMinX) staticMinX = v.X;
                if (v.X > staticMaxX) staticMaxX = v.X;
                if (v.Y < staticMinY) staticMinY = v.Y;
                if (v.Y > staticMaxY) staticMaxY = v.Y;
            }
        }
    }

    float minX = staticMinX, maxX = staticMaxX, minY = staticMinY, maxY = staticMaxY;
    const bool hasThumbFootprint = lotThumbnail && thumbFootprintMinX <= thumbFootprintMaxX && thumbFootprintMinY <= thumbFootprintMaxY;
    if (hasThumbFootprint) {
        if (thumbFootprintMinX < minX) minX = thumbFootprintMinX;
        if (thumbFootprintMaxX > maxX) maxX = thumbFootprintMaxX;
        if (thumbFootprintMinY < minY) minY = thumbFootprintMinY;
        if (thumbFootprintMaxY > maxY) maxY = thumbFootprintMaxY;
    }
    const auto IncludeShadowMax = [&](const std::optional<ZoomImage>& shadow) {
        if (!shadow) return;
        const float sx = shadow->X + shadow->Width;
        const float sy = shadow->Y + shadow->Height;
        if (sx > maxX) maxX = sx;
        if (sy > maxY) maxY = sy;
    };
    for (std::size_t i = staticMeshCount; i < meshes.size(); i++) {
        const Mesh& m = meshes[i];
        if (!IsOnLotBoundsItem(m.ObjectID)) continue;
        for (const auto& v : m.Vertices) {
            if (v.X < minX) minX = v.X;
            if (v.X > maxX) maxX = v.X;
            if (v.Y < minY) minY = v.Y;
            if (v.Y > maxY) maxY = v.Y;
        }
        IncludeShadowMax(m.FloorShadow);
        IncludeShadowMax(m.FloorShadowNear);
        IncludeShadowMax(m.FloorShadowFar);
    }
    const auto IncludeSprite = [&](const SceneSprite& s) {
        if (!IsOnLotBoundsItem(s.ObjectID)) return;
        if (s.X < minX) minX = s.X;
        const float sx2 = s.X + static_cast<float>(s.Width);
        if (sx2 > maxX) maxX = sx2;
        if (s.Y < minY) minY = s.Y;
        const float sy2 = s.Y + static_cast<float>(s.Height);
        if (sy2 > maxY) maxY = sy2;
    };
    for (std::size_t i = 0; i < sprites.size(); i++)
        if (animating || static_cast<int>(i) < wallSpriteStart || static_cast<int>(i) >= wallSpriteEnd) IncludeSprite(sprites[i]);
    const std::tuple<float, float, float, float> nonWallBounds{minX, minY, maxX, maxY};
    if (!animating)
        for (int i = wallSpriteStart; i < wallSpriteEnd; i++) IncludeSprite(sprites[static_cast<std::size_t>(i)]);
    const bool wallsBound = IsOnLotBoundsItem(0);

    const float shiftX = 2 - minX;
    const float shiftY = 2 - minY;
    const float sceneWidth = maxX - minX + 4;
    const float sceneHeight = maxY - minY + 4;
    // The terrain and the meshes are moved into place where they are and handed to the scene: a moved copy beside each
    // was too much for the PS2.
    for (auto& v : terrain.Points()) {
        v.X = v.X + shiftX;
        v.Y = v.Y + shiftY;
    }
    const auto& viewWalls = viewLevelWalls;
    std::vector<int> floorDiagonals(static_cast<std::size_t>(lotSize) * static_cast<std::size_t>(lotSize));
    if (viewWalls) {
        for (int y = 0; y < lotSize; y++)
            for (int x = 0; x < lotSize; x++)
                if (x < viewWalls->Rows() && y < viewWalls->Width())
                    floorDiagonals[static_cast<std::size_t>(y * lotSize + x)] = viewWalls->Element(x, y)[0] & 0x30;
    }
    std::shared_ptr<RoomMap> viewRooms;
    const bool hasViewRooms = world.LotRoomMaps.TryGetValue(viewLevel, viewRooms) && viewRooms->Width >= lotSize && viewRooms->Height >= lotSize;
    std::optional<std::vector<int>> viewFloorRooms;
    if (hasViewRooms) viewFloorRooms = std::vector<int>(static_cast<std::size_t>(lotSize) * static_cast<std::size_t>(lotSize) * 2);
    std::optional<std::vector<float>> floorLifts;
    if (foundation && !lotThumbnail) floorLifts = std::vector<float>(static_cast<std::size_t>(lotSize) * static_cast<std::size_t>(lotSize) * 2);
    std::optional<std::vector<float>> overhangLift;
    if (!lotThumbnail) {
        UpperFoundationResult upperResult;
        if (upperFoundation) {
            if (upperFoundation == foundation) upperResult.SameAsGround = true;
            else upperResult.Value = *upperFoundation;
        }
        overhangLift = OverhangLift(foundation.get(), upperResult, viewLevel, lotSize);
    }
    for (int y = 0; y < lotSize; y++) {
        for (int x = 0; x < lotSize; x++) {
            for (int slot = 0; slot < 2; slot++) {
                const int tile = y * lotSize + x;
                int half, subX, subY;
                const int diagonal = floorDiagonals[static_cast<std::size_t>(tile)];
                if (diagonal == 0x20) {
                    if (slot == 0) { half = 1; subX = 12; subY = 4; }
                    else { half = 2; subX = 4; subY = 12; }
                } else if (diagonal == 0x10) {
                    if (slot == 0) { half = 3; subX = 4; subY = 4; }
                    else { half = 4; subX = 12; subY = 12; }
                } else {
                    half = 0; subX = 8; subY = 8;
                }
                if (viewFloorRooms) {
                    int floorRoom = viewRooms->RoomAtPosition(x * 16 + subX, y * 16 + subY);
                    if ((floorRoom & 0x3ff) != 0) {
                        bool anyUnplaced = false;
                        for (XObject* item : world.ObjectsAtTile(x, y, viewLevel)) {
                            if ((static_cast<std::uint16_t>((*item)[ObjectData::PlacementFlags]) & 1) == 0) {
                                anyUnplaced = true;
                                break;
                            }
                        }
                        if (anyUnplaced) floorRoom |= BlockedFloorRoom;
                    }
                    (*viewFloorRooms)[static_cast<std::size_t>(tile * 2 + slot)] = floorRoom;
                }
                if (floorLifts) {
                    const LotFoundation* story = StoryFoundation(viewLevel);
                    const float halfLift = story != nullptr ? story->HalfLift(x, y, half) : 0.f;
                    (*floorLifts)[static_cast<std::size_t>(tile * 2 + slot)] =
                        halfLift - (foundation->IsWholeFoundation(x, y) ? foundation->TileTopLift(x, y) : 0.f) -
                        (overhangLift ? (*overhangLift)[static_cast<std::size_t>(tile)] : 0.f);
                }
            }
        }
    }
    const auto ShiftShadow = [&](const std::optional<ZoomImage>& shadow) -> std::optional<ZoomImage> {
        if (!shadow) return std::nullopt;
        ZoomImage shifted = *shadow;
        shifted.X = shadow->X + shiftX;
        shifted.Y = shadow->Y + shiftY;
        return shifted;
    };
    for (auto& mesh : meshes) {
        for (auto& vertex : mesh.Vertices) {
            vertex.X = vertex.X + shiftX;
            vertex.Y = vertex.Y + shiftY;
        }
        mesh.FloorShadow = ShiftShadow(mesh.FloorShadow);
        mesh.FloorShadowNear = ShiftShadow(mesh.FloorShadowNear);
        mesh.FloorShadowFar = ShiftShadow(mesh.FloorShadowFar);
    }
    for (auto& sprite : sprites) {
        sprite.X = sprite.X + shiftX;
        sprite.Y = sprite.Y + shiftY;
    }
    std::vector<CensorRect> shiftedCensorsArray;
    for (const auto& rect : censorRects) {
        CensorRect shifted = rect;
        shifted.X = rect.X + shiftX;
        shifted.Y = rect.Y + shiftY;
        shiftedCensorsArray.push_back(shifted);
    }
    std::optional<std::vector<OverheadFeedbackRecord>> shiftedOverhead;
    if (!overheadFeedback.empty()) {
        shiftedOverhead.emplace();
        for (const auto& o : overheadFeedback) {
            OverheadFeedbackRecord shifted = o;
            shifted.X = o.X + shiftX;
            shifted.Y = o.Y + shiftY;
            shiftedOverhead->push_back(std::move(shifted));
        }
    }
    std::optional<std::vector<SkillMeterRecord>> shiftedSkillMeters;
    if (!skillMeters.empty()) {
        shiftedSkillMeters.emplace();
        for (const auto& m : skillMeters) {
            SkillMeterRecord shifted = m;
            shifted.X = m.X + shiftX;
            shifted.Y = m.Y + shiftY;
            shiftedSkillMeters->push_back(shifted);
        }
    }
    Lap("sprites");
    std::optional<SceneLighting::State> lighting;
    if (baseLighting) {
        lighting = *baseLighting;
        std::vector<SceneLighting::Light> shiftedLightList;
        for (const auto& light : lights) {
            SceneLighting::Light shifted = light;
            shifted.X = light.X + shiftX;
            shifted.Y = light.Y + shiftY;
            shiftedLightList.push_back(shifted);
        }
        lighting->Lights = std::move(shiftedLightList);
        lighting->Windows = windows;
    }

    const bool inMemory = InMemorySessionAssets::IsInMemoryPath(directory);
    if (!inMemory) Base::CreateDirectory(directory);
    Lap("lighting");
    const Base::HashSet<std::string>* previousWritten = retain != nullptr && retain->KeptState ? &retain->KeptState->Written : nullptr;
    bool prunedOldRevisionFiles = false;
    if (inMemory) {
        if (previousWritten != nullptr && InMemorySessionAssets::TotalDirectBytesIn(directory) > 192LL * 1024 * 1024) {
            for (const auto& stale : *previousWritten) {
                if (!files.ContainsKey(stale) && !carried.Contains(stale)) InMemorySessionAssets::DeleteFile(Base::Path::Combine(directory, stale));
            }
            prunedOldRevisionFiles = true;
        }
        for (const auto& [name, bytes] : files) {
            const std::string target = Base::Path::Combine(directory, name);
            if (previousWritten != nullptr && previousWritten->Contains(name) && InMemorySessionAssets::ContainsFile(target)) continue;
            InMemorySessionAssets::StoreFile(target, bytes);
        }
    } else {
        // The C# writes these with Parallel.ForEach; the files are independent, so the order does not matter.
        for (const auto& [name, bytes] : files) {
            if (previousWritten != nullptr && previousWritten->Contains(name)) continue;
            const std::string target = Base::Path::Combine(directory, name);
            std::error_code existsError;
            const auto existingSize = std::filesystem::is_regular_file(target, existsError) ? std::filesystem::file_size(target, existsError) : static_cast<std::uintmax_t>(-1);
            if (!existsError && existingSize == bytes->size()) continue;
            Base::WriteAllBytes(target, *bytes);
        }
    }
    const std::string path = Base::Path::Combine(directory, "scene-" + std::to_string(revision) + ".json");
    std::vector<SoundSourceRecord> soundSources;
    for (const std::int16_t id : world.PositionalSoundOwners) {
        XObject* source = world.ObjectById(id);
        if (source == nullptr || source->Position.Height < 1) continue;
        const float tileX = static_cast<float>(source->Position.X) / 16.f + 0.5f;
        const float tileY = static_cast<float>(source->Position.Y) / 16.f + 0.5f;
        const float altitude = EntityTransform::StoryBase(source->Position.Height) +
                               (Elevation(tileX, tileY) + Lift(static_cast<float>(source->Position.X) / 16.f, static_cast<float>(source->Position.Y) / 16.f, source->Position.Height)) / 40.f;
        SoundSourceRecord record;
        record.ObjectID = source->Id;
        record.Level = source->Position.Height;
        record.X = tileX;
        record.Y = tileY;
        record.Z = altitude * 40.f;
        soundSources.push_back(record);
    }
    std::optional<OverheadMapRecord> overheadMap;
    if (OverheadMaps && !animating && !lotThumbnail) {
        constexpr int samples = 8;
        const auto shelterCache = GetShelterCache(lot, world);
        if (shelterCache->CachedOverheadMap && shelterCache->CachedOverheadLotSize == lotSize && shelterCache->CachedOverheadBaseHeight == baseHeight) {
            overheadMap = shelterCache->CachedOverheadMap;
        } else {
            const int mapWidth = lotSize * samples;
            const int baseHeightTiles = lotSize * samples;
            const int overheadStories = std::clamp(Stories(lot, &world), 1, LotGeometry::MaxSupportedStories);
            const bool hasBand1 = overheadStories > 5;
            const int mapHeight = hasBand1 ? baseHeightTiles * 2 : baseHeightTiles;
            std::vector<std::uint8_t> mapPixels(static_cast<std::size_t>(mapWidth) * static_cast<std::size_t>(mapHeight) * 4);
            const float roofPitch = LotRoof::Read(lot).Pitch();
            std::vector<float> roofTop(static_cast<std::size_t>(mapWidth) * static_cast<std::size_t>(baseHeightTiles), -std::numeric_limits<float>::infinity());
            std::vector<float> roofLift(roofTop.size());
            const int maxOverheadRoofLevel = overheadStories;
            for (int rLevel = 1; rLevel <= maxOverheadRoofLevel; rLevel++) {
                if (rLevel >= static_cast<int>(shelterCache->Roofs.size()) || !shelterCache->Roofs[static_cast<std::size_t>(rLevel)]) continue;
                const auto roofCoverage = shelterCache->Roofs[static_cast<std::size_t>(rLevel)];
                for (const auto& shapedRoof : roofCoverage->Roofs()) {
                    const auto& surface =
                        roofCoverage->Shape(shapedRoof, roofPitch, shapedRoof.Shape == RoofShape::Dormer ? roofCoverage->DormerBase(shapedRoof, roofPitch) : 0.f).Surface;
                    const float shapedLift = RoofLift(shapedRoof);
                    const float shapedBase =
                        static_cast<float>(rLevel) * EntityTransform::StoryHeight + (Elevation(static_cast<float>(shapedRoof.X), static_cast<float>(shapedRoof.Y)) + shapedLift) / 40.f;
                    for (std::size_t tri = 0; tri + 2 < surface.size(); tri += 3) {
                        const RoofMeshVertex& a = surface[tri];
                        const RoofMeshVertex& b = surface[tri + 1];
                        const RoofMeshVertex& c = surface[tri + 2];
                        const float denom = (b.Y - c.Y) * (a.X - c.X) + (c.X - b.X) * (a.Y - c.Y);
                        if (std::fabs(denom) < 1e-8f) continue;
                        const int minQx = std::max(0, static_cast<int>(std::floor(std::min(a.X, std::min(b.X, c.X)) * samples)));
                        const int maxQx = std::min(mapWidth - 1, static_cast<int>(std::ceil(std::max(a.X, std::max(b.X, c.X)) * samples)));
                        const int minQy = std::max(0, static_cast<int>(std::floor(std::min(a.Y, std::min(b.Y, c.Y)) * samples)));
                        const int maxQy = std::min(baseHeightTiles - 1, static_cast<int>(std::ceil(std::max(a.Y, std::max(b.Y, c.Y)) * samples)));
                        for (int qy = minQy; qy <= maxQy; qy++) {
                            for (int qx = minQx; qx <= maxQx; qx++) {
                                const float px = (static_cast<float>(qx) + 0.5f) / samples;
                                const float py = (static_cast<float>(qy) + 0.5f) / samples;
                                const float wa = ((b.Y - c.Y) * (px - c.X) + (c.X - b.X) * (py - c.Y)) / denom;
                                const float wb = ((c.Y - a.Y) * (px - c.X) + (a.X - c.X) * (py - c.Y)) / denom;
                                const float wc = 1.f - wa - wb;
                                if (wa < -1e-4f || wb < -1e-4f || wc < -1e-4f) continue;
                                const float top = shapedBase + wa * a.Height + wb * b.Height + wc * c.Height;
                                const std::size_t idx = static_cast<std::size_t>(qy * mapWidth + qx);
                                if (top > roofTop[idx]) {
                                    roofTop[idx] = top;
                                    roofLift[idx] = shapedLift;
                                }
                            }
                        }
                    }
                }
                if (!roofCoverage->Classic()) continue;
                const RoofGrid& roofGrid = *roofCoverage->Classic();
                const int rowLimit = std::min(roofGrid.Size() - 1, lotSize * 2);
                const int colLimit = std::min(roofGrid.Size() - 1, lotSize * 2);
                for (int row = 1; row < rowLimit; row++) {
                    for (int column = 1; column < colLimit; column++) {
                        if (!roofGrid.Has(row, column)) continue;
                        const auto tris = RoofCellMesh::Build(roofGrid, row, column, roofPitch);
                        if (tris.empty()) continue;
                        const float cellLift = RoofCellLift(roofGrid, row, column);
                        const float cellBaseAlt = static_cast<float>(rLevel) * EntityTransform::StoryHeight +
                                                  (Elevation(static_cast<float>(column / 2), static_cast<float>(row / 2)) + cellLift) / 40.f;
                        const float fallbackHeight = static_cast<float>(roofGrid.Height(row, column)) * roofPitch * 0.5f;
                        for (int sy = 0; sy < 4; sy++) {
                            const int qy = row * 4 + sy;
                            const float py = (static_cast<float>(qy) + 0.5f) / samples;
                            const int qRow = qy * mapWidth;
                            for (int sx = 0; sx < 4; sx++) {
                                const int qx = column * 4 + sx;
                                const float px = (static_cast<float>(qx) + 0.5f) / samples;
                                float sampledHeight = fallbackHeight;
                                for (std::size_t tri = 0; tri + 2 < tris.size(); tri += 3) {
                                    const RoofMeshVertex& a = tris[tri];
                                    const RoofMeshVertex& b = tris[tri + 1];
                                    const RoofMeshVertex& c = tris[tri + 2];
                                    const float v0x = c.X - a.X;
                                    const float v0y = c.Y - a.Y;
                                    const float v1x = b.X - a.X;
                                    const float v1y = b.Y - a.Y;
                                    const float denom = v0x * v1y - v1x * v0y;
                                    if (std::fabs(denom) < 1e-8f) continue;
                                    const float v2x = px - a.X;
                                    const float v2y = py - a.Y;
                                    const float inv = 1.f / denom;
                                    const float u = (v2x * v1y - v1x * v2y) * inv;
                                    const float v = (v0x * v2y - v2x * v0y) * inv;
                                    const float w = 1.f - u - v;
                                    if (u >= -1e-4f && v >= -1e-4f && w >= -1e-4f) {
                                        sampledHeight = w * a.Height + u * c.Height + v * b.Height;
                                        break;
                                    }
                                }
                                const float top = cellBaseAlt + sampledHeight;
                                const std::size_t idx = static_cast<std::size_t>(qRow + qx);
                                if (top > roofTop[idx]) {
                                    roofTop[idx] = top;
                                    roofLift[idx] = cellLift;
                                }
                            }
                        }
                    }
                }
            }
            const float topScale = hasBand1 ? 4.f : 8.f;
            const std::size_t band1ByteBase = static_cast<std::size_t>(mapWidth) * static_cast<std::size_t>(baseHeightTiles) * 4;
            // The C# fills the rows with Parallel.For; every row writes its own pixels.
            for (int qy = 0; qy < baseHeightTiles; qy++) {
                const int ty = qy / samples;
                const float fy = (static_cast<float>(qy % samples) + 0.5f) / samples;
                const int wy16 = std::clamp(static_cast<int>(std::floor((static_cast<float>(ty) + fy) * 16.f)), 0, Size * 16 - 1);
                const std::size_t rowBase = static_cast<std::size_t>(qy) * static_cast<std::size_t>(mapWidth) * 4;
                const std::size_t gridRow = static_cast<std::size_t>(qy) * static_cast<std::size_t>(mapWidth);
                for (int qx = 0; qx < mapWidth; qx++) {
                    const int tx = qx / samples;
                    const float fx = (static_cast<float>(qx % samples) + 0.5f) / samples;
                    const int wx16 = std::clamp(static_cast<int>(std::floor((static_cast<float>(tx) + fx) * 16.f)), 0, Size * 16 - 1);
                    const std::size_t offset = rowBase + static_cast<std::size_t>(qx) * 4;
                    std::uint16_t covered16 = 0;
                    for (int level = 1; level <= overheadStories; level++) {
                        if (IsCoveredSubtile(*shelterCache, level, tx, ty, fx, fy)) covered16 = static_cast<std::uint16_t>(covered16 | (1 << (level - 1)));
                    }
                    std::uint8_t mask = static_cast<std::uint8_t>(covered16 & 0x1f);
                    const float worldX = static_cast<float>(tx) + fx;
                    const float worldY = static_cast<float>(ty) + fy;
                    const bool hasUpper2Floor = overheadStories >= 2 && HasUpperFloorAt(shelterCache->Floors[2], shelterCache->Walls[2], tx, ty, fx, fy);
                    const auto UnderRoof = [&](int rLvl) {
                        return IsRoofFootprintAt(*shelterCache, rLvl, worldX, worldY) && !OutsideDiagonalWall(*shelterCache, rLvl, tx, ty, wx16, wy16);
                    };
                    const bool directRoof1 = UnderRoof(1);
                    bool anyUpperRoof = false;
                    for (int rLvl = 2; rLvl <= overheadStories; rLvl++) {
                        if (UnderRoof(rLvl)) {
                            anyUpperRoof = true;
                            break;
                        }
                    }
                    const bool hasCeil1 = hasUpper2Floor || directRoof1 || anyUpperRoof;
                    if (hasCeil1) mask |= 0x20;

                    const float roofVal = roofTop[gridRow + static_cast<std::size_t>(qx)];
                    const float altitude = (ElevationAt(heights, baseHeight, worldX, worldY) +
                                            std::max(Lift(worldX, worldY), Base::IsFinite(roofVal) ? roofLift[gridRow + static_cast<std::size_t>(qx)] : 0.f)) / 40.f;
                    float topAboveBase = Base::IsFinite(roofVal) ? roofVal - altitude : -1.f;
                    std::uint16_t slabMask16 = 0;
                    if (hasCeil1) slabMask16 |= 1;
                    bool hasAnyUpperStory = anyUpperRoof;
                    for (int upper = 2; upper <= overheadStories; upper++) {
                        const bool hasFloorU = HasUpperFloorAt(shelterCache->Floors[static_cast<std::size_t>(upper)], shelterCache->Walls[static_cast<std::size_t>(upper)], tx, ty, fx, fy);
                        if (hasFloorU) {
                            topAboveBase = std::max(topAboveBase, EntityTransform::StoryBase(upper));
                            slabMask16 = static_cast<std::uint16_t>(slabMask16 | (1 << (upper - 2)));
                        }
                        bool hasRoomU = false;
                        if (upper < static_cast<int>(shelterCache->Rooms.size()) && shelterCache->Rooms[static_cast<std::size_t>(upper)]) {
                            const auto& roomsU = *shelterCache->Rooms[static_cast<std::size_t>(upper)];
                            const int roomU = roomsU.RoomAtPosition(wx16, wy16);
                            hasRoomU = roomU != RoomMap::NoRoom && !roomsU.IsOutside(roomU);
                        }
                        const bool hasDirectRoofU = UnderRoof(upper);
                        if (hasRoomU || hasDirectRoofU) {
                            hasAnyUpperStory = true;
                            topAboveBase = std::max(topAboveBase, static_cast<float>(upper) * EntityTransform::StoryHeight);
                            slabMask16 = static_cast<std::uint16_t>(slabMask16 | (1 << (upper - 1)));
                        }
                    }
                    if (hasAnyUpperStory) mask |= 0x40;
                    mapPixels[offset] = mask;
                    const int code = std::clamp(static_cast<int>(std::nearbyint(altitude * 256.f)) + 32768, 0, 65535);
                    mapPixels[offset + 1] = static_cast<std::uint8_t>(code >> 8);
                    mapPixels[offset + 2] = static_cast<std::uint8_t>(code);
                    mapPixels[offset + 3] = topAboveBase >= 0.f
                                                ? static_cast<std::uint8_t>(std::clamp(2 + static_cast<int>(std::nearbyint(topAboveBase * topScale)), 2, 254))
                                                : static_cast<std::uint8_t>(1);
                    if (hasBand1) {
                        const std::size_t b1 = band1ByteBase + offset;
                        mapPixels[b1] = static_cast<std::uint8_t>(covered16 & 0xff);
                        mapPixels[b1 + 1] = static_cast<std::uint8_t>(covered16 >> 8);
                        mapPixels[b1 + 2] = static_cast<std::uint8_t>(slabMask16 & 0xff);
                        mapPixels[b1 + 3] = static_cast<std::uint8_t>(slabMask16 >> 8);
                    }
                }
            }
            OverheadMapRecord built;
            built.Width = mapWidth;
            built.Height = mapHeight;
            built.SamplesPerTile = samples;
            built.Pixels = std::move(mapPixels);
            overheadMap = built;
            shelterCache->CachedOverheadLotSize = lotSize;
            shelterCache->CachedOverheadBaseHeight = baseHeight;
            shelterCache->CachedOverheadMap = overheadMap;
        }
    }
    std::optional<OverheadMapRecord> voxelMap;
    const std::function<float(float, float)> voxelLift = foundation ? std::function<float(float, float)>([&](float x, float y) { return Lift(x, y); }) : nullptr;
    if (!lotThumbnail && voxelStamps != nullptr && !voxelStamps->empty()) {
        const Kept* prevVoxelKept = retain != nullptr ? retain->KeptState.get() : nullptr;
        if (prevVoxelKept != nullptr && prevVoxelKept->CachedVoxelMap && prevVoxelKept->CachedVoxelLotSize == lotSize &&
            prevVoxelKept->CachedVoxelCameraOrientation == camera.Orientation() && prevVoxelKept->CachedVoxelBaseHeight == baseHeight && prevVoxelKept->CachedVoxelHeights &&
            *prevVoxelKept->CachedVoxelHeights == heights && VoxelStampsEqual(prevVoxelKept->CachedVoxelStamps, *voxelStamps)) {
            voxelMap = prevVoxelKept->CachedVoxelMap;
            kept.CachedVoxelMap = prevVoxelKept->CachedVoxelMap;
            kept.CachedVoxelLotSize = lotSize;
            kept.CachedVoxelCameraOrientation = camera.Orientation();
            kept.CachedVoxelBaseHeight = baseHeight;
            kept.CachedVoxelHeights = prevVoxelKept->CachedVoxelHeights;
            kept.CachedVoxelStamps = prevVoxelKept->CachedVoxelStamps;
        } else {
            voxelMap = BuildOrthoDepthMap(lotSize, camera.Orientation(), *voxelStamps, Elevation, voxelLift);
            if (retain != nullptr) {
                kept.CachedVoxelMap = voxelMap;
                kept.CachedVoxelLotSize = lotSize;
                kept.CachedVoxelCameraOrientation = camera.Orientation();
                kept.CachedVoxelBaseHeight = baseHeight;
                kept.CachedVoxelHeights = heights;
                kept.CachedVoxelStamps = *voxelStamps;
            }
        }
    } else if (retain != nullptr) {
        kept.CachedVoxelMap.reset();
        kept.CachedVoxelLotSize = lotSize;
        kept.CachedVoxelCameraOrientation = camera.Orientation();
        kept.CachedVoxelBaseHeight = baseHeight;
        kept.CachedVoxelHeights = heights;
        kept.CachedVoxelStamps = std::vector<VoxelStamp>();
    }

    auto exported = std::make_shared<ExportedLotScene>();
    exported->House = house;
    exported->Width = sceneWidth;
    exported->Height = sceneHeight;
    exported->LotSize = lotSize;
    exported->FloorDiagonals = std::move(floorDiagonals);
    exported->TerrainHeights = TerrainHeights(lot, lotSize);
    exported->CameraOrientation = camera.Orientation();
    exported->OriginX = -shiftX;
    exported->OriginY = -shiftY;
    exported->WallMode = wallMode;
    exported->RoofsVisible = roofsVisible;
    exported->ViewLevel = viewLevel;
    exported->Stories = std::clamp(std::max(storiesOverride ? *storiesOverride : Stories(lot, &world), LotGeometry::IsBasement(viewLevel) ? 1 : viewLevel), 1,
                                   LotGeometry::MaxAboveGroundStories);
    exported->Lighting = std::move(lighting);
    exported->Textures = textures;
    exported->Sprites = std::move(sprites);
    exported->SoundSources = std::move(soundSources);
    exported->Terrain = std::move(terrain);
    exported->PlacementLift = placementLift;
    exported->Meshes = std::move(meshes);
    exported->CensorRects = std::move(shiftedCensorsArray);
    exported->Limitations = {"native engine scene"};
    {
        std::vector<std::string> sortedMissing;
        for (const auto& name : missingResources) sortedMissing.push_back(name);
        std::stable_sort(sortedMissing.begin(), sortedMissing.end(), [](const std::string& a, const std::string& b) { return Base::CompareCulture(a, b) < 0; });
        exported->MissingResources = std::move(sortedMissing);
    }
    exported->OverheadMap = std::move(overheadMap);
    exported->OverheadFeedback = std::move(shiftedOverhead);
    exported->SkillMeters = std::move(shiftedSkillMeters);
    exported->VoxelMap = std::move(voxelMap);
    exported->Scenery = scenery;
    if (nonInteractiveIds.Count() != 0) {
        exported->NonInteractiveObjectIds.emplace();
        for (const int id : nonInteractiveIds) exported->NonInteractiveObjectIds->push_back(id);
    }
    exported->SceneryTypes = sceneryTypes;
    exported->LotThumbnail = lotThumbnail;
    if (hasThumbFootprint) {
        exported->ThumbnailFootprintMinX = thumbFootprintMinX + shiftX;
        exported->ThumbnailFootprintMaxX = thumbFootprintMaxX + shiftX;
        exported->ThumbnailFootprintMaxY = thumbFootprintMaxY + shiftY;
    }
    if (!lotThumbnail) exported->RoofStories = RoofStories(lot, lotSize, Stories(lot, &world));
    exported->OverhangLift = overhangLift;
    exported->FloorRooms = std::move(viewFloorRooms);
    exported->FloorLifts = std::move(floorLifts);
    Lap("write");
    if (retain != nullptr) {
        // Remembers what the last scene listed and this one does not.
        const auto Retire = [&](SpriteTextureDict Kept::* listed, decltype(Kept::RetiredTextures) Kept::* retired,
                                const SpriteTextureDict& now) {
            Kept* from = prevStatic != nullptr ? prevStatic : priorArt != nullptr ? candidateStatic : nullptr;
            if (from == nullptr) return;
            auto& into = kept.*retired;
            into = std::move(from->*retired);
            if (from == priorArt)
                for (const auto& [key, index] : from->*listed)
                    if (index >= 0 && index < static_cast<int>(from->Textures.size()))
                        into.Set(key, from->Textures[static_cast<std::size_t>(index)]);
            for (const auto& [key, index] : now) into.Remove(key);
            if (into.Count() > 4096) into.Clear();  // a few turns of a full lot
        };
        Retire(&Kept::SpriteTextures, &Kept::RetiredTextures, spriteTextures);
        Retire(&Kept::SpriteDepthTextures, &Kept::RetiredDepthTextures, spriteDepthTextures);
        kept.BaseTextureCount = static_cast<int>(textures.size());
        kept.Textures = std::move(textures);
        kept.SpriteTextures = std::move(spriteTextures);
        kept.SpeechImageTextures = std::move(speechImageTextures);
        kept.SpriteDepthTextures = std::move(spriteDepthTextures);
        kept.FloorShadowTextures = std::move(floorShadowTextures);
        Base::HashSet<std::string> mergedWritten;
        if (previousWritten != nullptr && !prunedOldRevisionFiles) mergedWritten = *previousWritten;
        for (const auto& [key, unused] : files) {
            (void)unused;
            mergedWritten.Add(key);
        }
        kept.Written = std::move(mergedWritten);
        kept.Heights = heights;
        kept.BaseHeight = baseHeight;
        kept.Foundation = foundation;
        kept.UpperFoundation = upperFoundation;
        kept.CutawayMask = cutawayMask;
        kept.WallAdjacentTiles = wallAdjacentTiles;
        kept.ViewLevel = viewLevel;
        kept.WallMode = wallMode;
        kept.CameraOrientation = cameraOrientation;
        kept.CutawayTile = cutawayTile;
        kept.CutawayRooms = cutawayRooms == nullptr ? std::vector<std::uint16_t>() : *cutawayRooms;
        kept.CutawaySim = cutawaySim;
        kept.CutawayZoom = cutawayZoom;
        kept.CutawayRaiseHoveredWalls = raiseHoveredWalls;
        kept.ViewLevelWalls = viewLevelWalls;
        kept.CutawayWallPairs = cutawayWallPairs;
        kept.CutawayDiagonalTiles = cutawayDiagonalTiles;
        kept.ObjectStyles = objectStyles;
        kept.WallObjectKinds = wallObjectKinds;
        kept.HasLiveObjects = hasLiveObjects;
        kept.SpriteVariant = spriteVariant;
        kept.SpriteModifier = spriteModifier;
        if (modifiedSpriteIds != nullptr) kept.ModifiedSpriteObjectIds = *modifiedSpriteIds;
        else kept.ModifiedSpriteObjectIds.reset();
        if (spriteOverrides != nullptr) kept.SpriteOverrides = *spriteOverrides;
        else kept.SpriteOverrides.reset();
        kept.WallObjectIds = wallObjectIds;
        kept.SavedDoors = savedDoors;
        kept.ShiftX = shiftX;
        kept.ShiftY = shiftY;
        kept.DynamicShadowObjectIds = dynamicShadowIds;
        kept.LastObjectPositions = nextObjectPositions ? *nextObjectPositions : Base::Dictionary<std::int16_t, std::tuple<int, int, int>>();
        kept.Lot = lotShared;
        kept.RoofsVisible = roofsVisible;
        kept.StoriesOverride = storiesOverride;
        kept.FanGroundKey = fanGroundKey;
        kept.StairwellKey = stairwellKey;
        kept.WallTextureIds = exportedWallTextures ? *exportedWallTextures : WallTextures{};
        kept.WallJunctionTextures = exportedWallJunctionTextures ? *exportedWallJunctionTextures : decltype(Kept::WallJunctionTextures){};
        kept.WallJunctionDepthTextures = exportedWallJunctionDepthTextures ? *exportedWallJunctionDepthTextures : decltype(Kept::WallJunctionDepthTextures){};
        kept.WallDepthTextureIds = exportedWallDepthTextures ? *exportedWallDepthTextures : decltype(Kept::WallDepthTextureIds){};
        kept.WallStripTextures = exportedWallStripTextures ? *exportedWallStripTextures : decltype(Kept::WallStripTextures){};
        kept.WallSplitTextureIds = exportedWallSplitTextures ? *exportedWallSplitTextures : decltype(Kept::WallSplitTextureIds){};
        kept.StaticMeshCount = exportedStaticMeshCount;
        kept.StaticMeshVertices = std::move(meshVertices);
        kept.StaticMinX = staticMinX;
        kept.StaticMaxX = staticMaxX;
        kept.StaticMinY = staticMinY;
        kept.StaticMaxY = staticMaxY;
        kept.HasStaticBounds = true;
        kept.HasCachedScenery = !lotThumbnail;
        kept.CachedScenery = scenery;
        kept.CachedSceneryTypes = sceneryTypes;
        kept.WallSpriteStart = wallSpriteStart;
        kept.WallSpriteCount = wallSpriteEnd - wallSpriteStart;
        kept.NonWallBounds = nonWallBounds;
        kept.WallsBound = wallsBound;
        kept.Exported = exported;
        retain->Revision = revision;
        retain->KeptState = keptOwner;
    }
    if (inMemory) {
        const std::shared_ptr<const ExportedLotScene> storedScene = exported;
        InMemorySessionAssets::StoreScene<ExportedLotScene>(path, storedScene, [storedScene]() {
            const std::string text = BuildJsonScene(*storedScene).ToString();
            return Base::Bytes(text.begin(), text.end());
        });
        if (revision < 1000000) InMemorySessionAssets::PruneOldScenes(directory, revision - 3);
    } else {
        {
            const std::string text = BuildJsonScene(*exported).ToString();
            Base::WriteAllBytes(path, Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
        }
        if (revision > 3 && revision < 1000000) {
            const std::string stale = Base::Path::Combine(directory, "scene-" + std::to_string(revision - 4) + ".json");
            try {
                Base::DeleteFile(stale);
            } catch (...) {
            }
            if ((revision & 15) == 0) {
                for (const auto& candidate : Base::Directory::EnumerateFiles(directory)) {
                    const std::string fileName = Base::Path::GetFileName(candidate);
                    if (fileName.rfind("scene-", 0) != 0 || fileName.size() < 5 || fileName.compare(fileName.size() - 5, 5, ".json") != 0) continue;
                    const std::string name = Base::Path::GetFileNameWithoutExtension(candidate);
                    if (name.size() <= 6) continue;
                    char* end = nullptr;
                    const std::string digits = name.substr(6);
                    const long long oldRev = std::strtoll(digits.c_str(), &end, 10);
                    if (end == digits.c_str() || *end != '\0') continue;
                    if (oldRev < revision - 3) {
                        try {
                            Base::DeleteFile(candidate);
                        } catch (...) {
                        }
                    }
                }
            }
        }
    }
    Lap("json");
    if (ProfileEnabled) std::cerr << "Export phases (ms):" << lapText << std::endl;
    return BuildResult(path);
    // @@NEXT-SECTION@@
    (void)animationStart; (void)sequence; (void)updates; (void)directAnimation; (void)hideInteriorPeople; (void)allowPlumbbob;
    (void)authoritativeSelectedPersonId; (void)cachedSpriteVariant; (void)includeVoxelMap; (void)shadowParts; (void)Hidden;
    (void)IsObjectTileInThumbnailLot; (void)Lap; (void)terrain; (void)meshVertices; (void)missingResources; (void)sprites; (void)meshes;
    (void)TileSpriteLightByte; (void)HeightAt; (void)TileTop; (void)EdgeLift; (void)RoofLift; (void)RoofCellLift; (void)AvatarElevation;
    (void)WallMountExtra; (void)nonInteractiveIds; (void)speechImageTextures; (void)spriteTextures; (void)spriteDepthTextures;
    (void)FloorShadowAtFn; (void)IsWallObjectLowered; (void)directory; (void)lapText; (void)subTickAlpha; (void)wallSpriteStart; (void)wallSpriteEnd; (void)exportedStaticMeshCount;
    (void)thumbFootprintMinX; (void)thumbFootprintMaxX; (void)thumbFootprintMinY; (void)thumbFootprintMaxY; (void)exportedWallTextures;
    (void)exportedWallJunctionTextures; (void)exportedWallJunctionDepthTextures; (void)exportedWallDepthTextures; (void)exportedWallStripTextures;
    (void)exportedWallSplitTextures; (void)prebuiltRoofGrids; (void)prebuiltRoofCoverage; (void)totalLotStories; (void)cutawayWallPairs;
    (void)cutawayDiagonalTiles; (void)objectStyles; (void)wallObjectKinds; (void)wallObjectIds; (void)savedDoors; (void)wallAdjacentTiles;
    (void)dynamicShadowIds; (void)prevObjectPositions; (void)EmitObject; (void)nextObjectPositions; (void)useSubTickCache; (void)ResolveSubtileRoom;
    (void)viewLevelWalls; (void)fanGroundKey; (void)stairwellKey; (void)upperFoundation;
    return std::monostate{};
}

std::string SceneExporter::Export(const std::shared_ptr<const IffFile>& lotShared, SimulationWorld& world, const SimsEngine::Content::ObjectRegistry& registry,
                                  const std::string& gameRoot, const std::string& directory, std::int16_t house, std::int64_t revision, int viewLevel,
                                  std::string wallMode, int cameraOrientation, std::optional<std::pair<int, int>> cutawayTile, bool roofsVisible,
                                  AnimationState* state, const std::vector<std::uint16_t>* cutawayRooms, std::optional<std::pair<int, int>> cutawaySim,
                                  int cutawayZoom, std::int64_t updates, const BuildOptions& options) {
    BuildOptions exportOptions = options;
    exportOptions.SubTickAlpha = 0.f;
    exportOptions.DirectAnimation = false;
    auto result = Build(lotShared, world, registry, gameRoot, directory, house, revision, viewLevel, std::move(wallMode), cameraOrientation, cutawayTile,
                        roofsVisible, state, false, 0, updates, cutawayRooms, cutawaySim, cutawayZoom, exportOptions);
    return std::get<std::string>(std::move(result));
}

SceneExporter::BuildResult SceneExporter::Animation(const std::shared_ptr<const IffFile>& lotShared, SimulationWorld& world, const SimsEngine::Content::ObjectRegistry& registry,
                                                    const std::string& gameRoot, const std::string& directory, std::int16_t house, std::int64_t revision,
                                                    AnimationState& state, std::int64_t sequence, std::int64_t updates, int viewLevel, std::string wallMode,
                                                    int cameraOrientation, std::optional<std::pair<int, int>> cutawayTile, bool roofsVisible,
                                                    const std::vector<std::uint16_t>* cutawayRooms, std::optional<std::pair<int, int>> cutawaySim,
                                                    int cutawayZoom, const BuildOptions& options) {
    if (!state.KeptState || state.Revision != revision) return std::monostate{};
    BuildOptions animationOptions = options;
    animationOptions.DirectAnimation = false;
    animationOptions.SpriteModifier = state.KeptState->SpriteModifier;
    animationOptions.CachedSpriteVariant = state.KeptState->SpriteVariant;
    return Build(lotShared, world, registry, gameRoot, directory, house, revision, viewLevel, std::move(wallMode), cameraOrientation, cutawayTile, roofsVisible,
                 &state, true, sequence, updates, cutawayRooms, cutawaySim, cutawayZoom, animationOptions);
}

std::shared_ptr<SceneExporter::DirectAnimationFrame> SceneExporter::AnimationDirect(
    const std::shared_ptr<const IffFile>& lotShared, SimulationWorld& world, const SimsEngine::Content::ObjectRegistry& registry, const std::string& gameRoot,
    const std::string& directory, std::int16_t house, std::int64_t revision, AnimationState& state, std::int64_t sequence, std::int64_t updates, int viewLevel,
    std::string wallMode, int cameraOrientation, std::optional<std::pair<int, int>> cutawayTile, bool roofsVisible,
    const std::vector<std::uint16_t>* cutawayRooms, std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom, const BuildOptions& options) {
    if (!state.KeptState || state.Revision != revision) return nullptr;
    BuildOptions animationOptions = options;
    animationOptions.DirectAnimation = true;
    animationOptions.SpriteModifier = state.KeptState->SpriteModifier;
    animationOptions.CachedSpriteVariant = state.KeptState->SpriteVariant;
    auto result = Build(lotShared, world, registry, gameRoot, directory, house, revision, viewLevel, std::move(wallMode), cameraOrientation, cutawayTile,
                        roofsVisible, &state, true, sequence, updates, cutawayRooms, cutawaySim, cutawayZoom, animationOptions);
    return std::get<std::shared_ptr<DirectAnimationFrame>>(std::move(result));
}

std::optional<std::string> SceneExporter::CutawayDelta(const std::shared_ptr<const IffFile>& lotShared, SimulationWorld& world, const SimsEngine::Content::ObjectRegistry& registry,
                                                        const std::string& gameRoot, const std::string& directory, std::int16_t house, std::int64_t revision,
                                                        AnimationState& state, int viewLevel, std::string wallMode, int cameraOrientation,
                                                        std::optional<std::pair<int, int>> cutawayTile, const std::vector<std::uint16_t>* cutawayRooms,
                                                        std::optional<std::pair<int, int>> cutawaySim, int cutawayZoom, std::int64_t updates,
                                                        const BuildOptions& options) {
    if (!(wallMode == "cutaway" && state.KeptState && state.KeptState->Exported && state.Revision == revision - 1 &&
          InMemorySessionAssets::IsInMemoryPath(directory)))
        return std::nullopt;
    BuildOptions deltaOptions = options;
    deltaOptions.CutawayDeltaOnly = true;
    deltaOptions.SubTickAlpha = 0.f;
    deltaOptions.DirectAnimation = false;
    auto result = Build(lotShared, world, registry, gameRoot, directory, house, revision, viewLevel, std::move(wallMode), cameraOrientation, cutawayTile, false,
                        &state, false, 0, updates, cutawayRooms, cutawaySim, cutawayZoom, deltaOptions);
    if (auto* path = std::get_if<std::string>(&result)) return std::move(*path);
    return std::nullopt;
}

}  // namespace SimsSimulation
