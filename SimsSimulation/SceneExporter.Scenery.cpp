// SceneExporter.Scenery.cs: the wild plants drawn around a lot, built once as prototype sprite groups.
#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#include "Base/Sort.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using namespace SimsNative::Plugins;

namespace {

const std::unordered_set<std::uint32_t> DisallowedWildSceneryGuids = {
    0xBB83A08Au, 0xD68E73D8u, 0xF2999F51u,
    0x2C555EA3u, 0x4B4D30A9u, 0xD5CA5425u,
    0xE4FB60EBu, 0xE48328E1u, 0xE482787Cu, 0xE48D0746u, 0xE48C2A23u,
    0xAC66D6CAu, 0x1671A218u, 0x00DD7908u,
    0x34431396u, 0xB1153E7Du,
    0x54C3E0CFu, 0xFA733902u, 0x17332210u,
    0x10444309u, 0x2ABC6E73u,
    0x5D723615u, 0x5D767E1Fu, 0x5D7B6688u,
    0x65274A4Fu, 0xA2DAA08Cu, 0xC02B406Au, 0x96E3398Du,
};
const std::unordered_set<std::uint32_t> SnowMountainSceneryGuids = {0x3026A0F4u, 0xAA86AD2Au, 0x3007996Eu, 0xAED3C88Au, 0x72BDBB7Du};
const std::unordered_set<std::uint32_t> BeachSandSceneryGuids = {0xDE802250u, 0xA02C8857u, 0xD9BD21CDu, 0xDC0BEF65u,
                                                                  0x52ED4B7Cu, 0x11EC66D9u, 0x99400B4Au};

bool ContainsIgnoreCase(const std::string& text, const char* needle) {
    return Base::ToUpperInvariant(text).find(Base::ToUpperInvariant(std::string_view(needle))) != std::string::npos;
}

std::mutex shadowPartsMutex;
std::unordered_map<const Content::ObjectRegistry*, std::shared_ptr<const SceneExporter::PartMap>> shadowPartsCache;

}  // namespace

std::shared_ptr<const SceneExporter::PartMap> SceneExporter::GetShadowParts(const Content::ObjectRegistry& registry) {
    {
        const std::lock_guard lock(shadowPartsMutex);
        const auto found = shadowPartsCache.find(&registry);
        if (found != shadowPartsCache.end()) return found->second;
    }
    auto parts = std::make_shared<PartMap>();
    for (const auto& part : registry.Entries()) {
        if (part->Definition[ObjdField::MasterId] != 0 && static_cast<std::int16_t>(part->Definition[ObjdField::LevelOffset]) == 0)
            parts->TryAdd(PartKey{part->File.get(), part->Definition[ObjdField::MasterId], part->Definition[ObjdField::SubIndex]}, part);
    }
    const std::lock_guard lock(shadowPartsMutex);
    return shadowPartsCache.try_emplace(&registry, std::move(parts)).first->second;
}

std::vector<std::uint32_t> SceneExporter::BiomeFallbackFloraGuids(std::int16_t house, int terrainType) {
    if (terrainType == 7 || house == 99) return {};
    if (terrainType == 3) return {0x3026A0F4u, 0xAA86AD2Au, 0x3007996Eu, 0xAED3C88Au, 0x72BDBB7Du};
    if (terrainType == 1) return {0xDE802250u, 0xA02C8857u, 0xD9BD21CDu, 0xDC0BEF65u, 0x52ED4B7Cu, 0x11EC66D9u};
    if (terrainType == 5 || (house >= 90 && house <= 94))
        return {0xF9E11D1Cu, 0xB9020120u, 0x110CF4B1u, 0x39319021u, 0x1468C3A7u, 0x7C24A376u, 0xE9693F98u};
    if (terrainType == 6 || (house >= 95 && house <= 98))
        return {0x110CF4B1u, 0xB9020120u, 0x39319021u, 0x09D8DCECu, 0x1468C3A7u, 0x7C24A376u, 0xE9693F98u};
    if (house >= 81 && house <= 89) return {0xA02C8857u, 0xDE802250u, 0x9DA7B210u, 0x678F09FFu, 0x3484C1F7u, 0x154522AFu, 0x15460FCAu};
    if (house >= 43 && house <= 45) return {0x3026A0F4u, 0xAA86AD2Au, 0x3007996Eu, 0x39319021u, 0x1468C3A7u, 0x15460FCAu, 0x154522AFu};
    if (house >= 20 && house <= 39)
        return {0x5F421524u, 0x8BA56284u, 0x51474702u, 0x3484C1F7u, 0x9DA7B210u, 0xC99AC74Eu, 0x154522AFu, 0x15460FCAu};
    if (house >= 50 && house <= 80)
        return {0x6854DA61u, 0xCEB2F9B8u, 0x8BA56284u, 0x39319021u, 0x1468C3A7u, 0x09D8DCECu, 0x5C198CBEu, 0x154522AFu, 0x15460FCAu};
    return {0x6854DA61u, 0xCEB2F9B8u, 0x8BA56284u, 0x51474702u, 0x39319021u, 0x1468C3A7u, 0x5C198CBEu, 0x09D8DCECu, 0x154522AFu, 0x15460FCAu};
}

bool SceneExporter::IsEligibleWildScenery(const Content::ObjectRegistry&, const Content::ObjectEntry& lead, int terrainType) {
    const std::uint32_t guid = lead.Guid();
    if (DisallowedWildSceneryGuids.contains(guid)) return false;
    if (lead.Definition[ObjdField::Type] == 8 || lead.Definition[ObjdField::BuildModeType] != 4) return false;
    if (terrainType == 3) return SnowMountainSceneryGuids.contains(guid);
    if (terrainType == 1) return BeachSandSceneryGuids.contains(guid);
    if (SnowMountainSceneryGuids.contains(guid) && (guid == 0xAED3C88Au || guid == 0x72BDBB7Du)) return false;

    const std::string& label = lead.Chunk->Label;
    for (const char* word : {"Hedge", "Topiar", "Flower", "Rose", "Round", "Curb", "Plot", "Lamp", "Lily", "Cat Tail", "Coped"})
        if (ContainsIgnoreCase(label, word)) return false;
    return true;
}

SceneExporter::SceneryPrototypes SceneExporter::BuildSceneryPrototypes(
    SimulationWorld& world, const Content::ObjectRegistry& registry, const LotCamera& camera, std::int16_t house, int terrainType,
    int outsideLightByte, const PartMap& shadowParts, IPluginObjectSpriteModifier* spriteModifier, int spriteVariant,
    std::vector<Texture>& textures, FileMap& files, SpriteTextureMap& spriteTextures, SpriteTextureMap& spriteDepthTextures,
    const FloorShadowAt& floorShadowAt) {
    if (terrainType == 7 || house == 99) return {};

    // Dictionary<uint,int> keeps insertion order, but the OrderByDescending/ThenBy below makes the order total anyway.
    std::vector<std::pair<std::uint32_t, int>> lotCounts;
    for (XObject* obj : world.WalkOrder) {
        if (dynamic_cast<XPerson*>(obj) != nullptr || obj->Position.X < 0 || obj->Position.Y < 0 || (*obj)[ObjectData::Hidden] != 0)
            continue;
        const auto rawGuid = static_cast<std::uint32_t>(obj->TypeRecord ? obj->TypeRecord->Key : 0);
        if (rawGuid == 0) continue;
        const auto rawEntry = registry.Find(rawGuid);
        if (!rawEntry) continue;
        Content::ObjectRegistry::Entry lead = rawEntry;
        if (rawEntry->Definition[ObjdField::MasterId] != 0) {
            const auto alternative = registry.FindAlternativeType(*rawEntry);
            if (alternative) lead = alternative;
        }
        if (!IsEligibleWildScenery(registry, *lead, terrainType)) continue;
        const auto found = std::ranges::find_if(lotCounts, [&](const auto& p) { return p.first == lead->Guid(); });
        if (found == lotCounts.end()) lotCounts.emplace_back(lead->Guid(), 1);
        else found->second++;
    }

    std::vector<std::uint32_t> chosenGuids;
    chosenGuids.reserve(12);
    std::ranges::stable_sort(lotCounts, [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    for (const auto& kv : lotCounts) {
        if (chosenGuids.size() >= 7) break;
        chosenGuids.push_back(kv.first);
    }

    for (const std::uint32_t fallbackGuid : BiomeFallbackFloraGuids(house, terrainType)) {
        if (chosenGuids.size() >= 11) break;
        if (std::ranges::find(chosenGuids, fallbackGuid) != chosenGuids.end()) continue;
        const auto fbEntry = registry.Find(fallbackGuid);
        if (fbEntry && IsEligibleWildScenery(registry, *fbEntry, terrainType)) chosenGuids.push_back(fallbackGuid);
    }

    if (chosenGuids.empty()) return {};

    constexpr float mediumUnitHeight = 152.f / 7.f;
    const Base::Vector2 refPoint = camera.Project(0.f, 0.f, 0.f);
    const Base::Vector2 refCam = camera.CameraPoint(0.f, 0.f);
    const float refSortDepth = refCam.X + refCam.Y;
    const float refDepth = 0.62f - 0.003f * refSortDepth;

    const auto hex8 = [](std::uint32_t value) {
        char text[16];
        std::snprintf(text, sizeof text, "%08x", value);
        return std::string(text);
    };

    const auto PartTexture = [&](const Content::ObjectEntry& partEntry, std::uint32_t partGuid, const DrawGroupSprite& part,
                                 const DepthFrame* frame, const IndexedFrame* legacy, int width, int height, int paletteId,
                                 const std::vector<std::uint8_t>* overrideRgba, int stageTag) -> int {
        const bool doubleAlpha = (part.Flags & 0x10) != 0;
        const int spriteKey = part.SpriteId | (doubleAlpha ? 0x1000000 : 0) | (stageTag << 25);
        const std::tuple<std::uint32_t, int, int> key{partGuid, spriteKey, part.Frame};
        int cached = 0;
        if (spriteTextures.TryGetValue(key, cached)) return cached;
        ByteArray bytes;
        if (overrideRgba != nullptr) bytes = std::make_shared<const std::vector<std::uint8_t>>(*overrideRgba);
        else bytes = GetPartRgbaBytes(*partEntry.File, part, frame, legacy, width, height, paletteId);
        if (!bytes) return -1;
        const std::string stageSuffix = stageTag > 0 ? "-f" + std::to_string(stageTag) : "";
        const std::string baseName = "sprite-" + hex8(partGuid) + "-" + std::to_string(part.SpriteId) + "-" +
                                     std::to_string(part.Frame) + stageSuffix + ".rgba";
        const std::string name = doubleAlpha && files.ContainsKey(baseName)
                                     ? "sprite-" + hex8(partGuid) + "-" + std::to_string(part.SpriteId) + "-" +
                                           std::to_string(part.Frame) + stageSuffix + "-a2.rgba"
                                     : baseName;
        files.Set(name, bytes);
        const int idx = static_cast<int>(textures.size());
        textures.push_back(Texture{name, width, height, "rgba"});
        spriteTextures.Set(key, idx);
        return idx;
    };

    const auto PartDepth = [&](const Content::ObjectEntry& partEntry, std::uint32_t partGuid, const DrawGroupSprite& part,
                               const DepthFrame* frame, int width, int height, const std::vector<std::uint8_t>* overrideDepth,
                               int stageTag) -> std::optional<int> {
        if (frame == nullptr) return std::nullopt;
        const std::tuple<std::uint32_t, int, int> key{partGuid, part.SpriteId | (stageTag << 25), part.Frame};
        int cached = 0;
        if (spriteDepthTextures.TryGetValue(key, cached)) return cached;
        ByteArray depthBytes;
        if (overrideDepth != nullptr) depthBytes = std::make_shared<const std::vector<std::uint8_t>>(*overrideDepth);
        else depthBytes = GetPartDepthBytes(*partEntry.File, part, *frame);
        const std::string stageSuffix = stageTag > 0 ? "-f" + std::to_string(stageTag) : "";
        const std::string depthName = "sprite-depth-" + hex8(partGuid) + "-" + std::to_string(part.SpriteId) + "-" +
                                      std::to_string(part.Frame) + stageSuffix + ".depth8";
        files.Set(depthName, depthBytes);
        const int idx = static_cast<int>(textures.size());
        textures.push_back(Texture{depthName, width, height, "depth8"});
        spriteDepthTextures.Set(key, idx);
        return idx;
    };

    std::vector<std::vector<SceneSprite>> groups;
    std::vector<SceneryType> types;
    groups.reserve(chosenGuids.size());
    types.reserve(chosenGuids.size());
    for (int pIdx = 0; pIdx < static_cast<int>(chosenGuids.size()); pIdx++) {
        const auto lead = registry.Find(chosenGuids[static_cast<std::size_t>(pIdx)]);
        if (!lead) continue;

        struct SubTile {
            Content::ObjectRegistry::Entry Entry;
            float Rx = 0, Ry = 0;
        };
        const std::uint16_t master = lead->Definition[ObjdField::MasterId];
        std::vector<SubTile> subTiles;
        if (master != 0) {
            for (const auto& candidate : registry.Entries()) {
                if (candidate->File.get() != lead->File.get() || candidate->Definition[ObjdField::MasterId] != master) continue;
                const std::uint16_t rawSub = candidate->Definition[ObjdField::SubIndex];
                if (rawSub == 0xffff) continue;
                const int sx = static_cast<std::int16_t>(rawSub) >> 8;
                const int sy = rawSub & 0xff;
                subTiles.push_back({candidate, static_cast<float>(sx), static_cast<float>(sy)});
            }
        }
        if (subTiles.empty()) subTiles.push_back({lead, 0.f, 0.f});

        // Enumerable.Average over floats accumulates in double.
        double sumX = 0, sumY = 0;
        for (const auto& t : subTiles) sumX += t.Rx;
        for (const auto& t : subTiles) sumY += t.Ry;
        const auto avgX = static_cast<float>(sumX / static_cast<double>(subTiles.size()));
        const auto avgY = static_cast<float>(sumY / static_cast<double>(subTiles.size()));
        for (auto& t : subTiles) {
            t.Rx = t.Rx - avgX;
            t.Ry = t.Ry - avgY;
        }
        // List.Sort is unstable and the depth keys can tie, so run the .NET algorithm itself.
        Base::DotNetSort(std::span<SubTile>(subTiles), [&](const SubTile& a, const SubTile& b) {
            const float x = camera.DepthOrder(a.Rx, a.Ry);
            const float y = camera.DepthOrder(b.Rx, b.Ry);
            return x < y ? -1 : (x > y ? 1 : (x == y ? 0 : (std::isnan(x) ? (std::isnan(y) ? 0 : -1) : 1)));
        });

        const std::int16_t forcedGraphic =
            terrainType == 3 && SnowMountainSceneryGuids.contains(lead->Guid()) ? std::int16_t{1} : std::int16_t{0};
        std::optional<Base::Dictionary<std::tuple<std::int16_t, int>, PluginObjectSpriteOverride, TupleHash>> protoOverrides;
        const auto baseFakeId = static_cast<std::int16_t>(-1000 - pIdx * 32);

        if (spriteModifier != nullptr && spriteVariant != 0 && terrainType != 3) {
            std::vector<CapturedGroupObject> capturedMembers;
            capturedMembers.reserve(subTiles.size());
            for (int si = 0; si < static_cast<int>(subTiles.size()); si++) {
                const SubTile& st = subTiles[static_cast<std::size_t>(si)];
                const auto fakeObjId = static_cast<std::int16_t>(baseFakeId - si);
                PluginObjectSpriteMember member;
                member.ObjectId = fakeObjId;
                member.LeadObjectId = baseFakeId;
                member.Guid = st.Entry->Guid();
                member.Name = st.Entry->Chunk->Label;
                member.IsBuildFoliage = true;
                member.Outside = true;
                member.Sheltered = false;
                member.Origin = Base::Vector3{st.Rx, st.Ry, 0.f};
                member.Direction = 0;
                member.Graphic = forcedGraphic;
                if (spriteModifier->SelectsObject(member)) capturedMembers.push_back({member, st.Entry, std::nullopt});
            }
            if (!capturedMembers.empty()) {
                std::ranges::sort(capturedMembers, [](const CapturedGroupObject& a, const CapturedGroupObject& b) {
                    return a.Member.Guid != b.Member.Guid ? a.Member.Guid < b.Member.Guid : a.Member.ObjectId < b.Member.ObjectId;
                });
                const auto captures = CaptureGroupParts(capturedMembers, camera, mediumUnitHeight);
                if (!captures.empty()) {
                    std::vector<PluginObjectSpriteMember> descriptors;
                    for (const auto& m : capturedMembers) descriptors.push_back(m.Member);
                    auto transformed = spriteModifier->TransformObjectGroup(camera.Orientation(), descriptors, captures);
                    if (transformed) {
                        protoOverrides.emplace();
                        for (std::size_t ci = 0; ci < captures.size() && ci < transformed->size(); ci++) {
                            if ((*transformed)[ci])
                                protoOverrides->Set(
                                    {capturedMembers[static_cast<std::size_t>(captures[ci].MemberIndex)].Member.ObjectId,
                                     captures[ci].SpriteIndex},
                                    *(*transformed)[ci]);
                        }
                    }
                }
            }
        }

        std::vector<SceneSprite> protoSprites;
        for (int si = 0; si < static_cast<int>(subTiles.size()); si++) {
            const SubTile& sub = subTiles[static_cast<std::size_t>(si)];
            const Content::ObjectEntry& partEntry = *sub.Entry;
            const float rx = sub.Rx, ry = sub.Ry;
            const auto fakeObjId = static_cast<std::int16_t>(baseFakeId - si);
            const auto baseGraphic = static_cast<std::uint16_t>(partEntry.Definition[ObjdField::BaseGraphic]);
            if (baseGraphic == 0) continue;
            const int numGrp = partEntry.Definition[ObjdField::NumGraphics];
            const std::uint16_t selGraphic =
                forcedGraphic > 0 && forcedGraphic < numGrp ? static_cast<std::uint16_t>(baseGraphic + forcedGraphic) : baseGraphic;
            const IffChunk* groupChunk = partEntry.File->Find(ResourceType::Dgrp, selGraphic);
            if (groupChunk == nullptr) continue;

            std::shared_ptr<const DrawGroup> group;
            try {
                group = CachedGroup(*partEntry.File, *groupChunk);
            } catch (const ResourceFormatException&) {
                continue;
            }

            const DrawGroupImage* image = SelectedImage(*group, 0, camera.Orientation());
            if (image == nullptr) continue;
            const DrawGroupImage* nearImage = SelectedImage(*group, 0, camera.Orientation(), 3);
            const DrawGroupImage* farImage = SelectedImage(*group, 0, camera.Orientation(), 1);
            const Base::Vector3 origin{rx, ry, 0.f};
            bool emittedShadowForSubTile = false;

            for (int spIdx = 0; spIdx < static_cast<int>(image->Sprites.size()); spIdx++) {
                const DrawGroupSprite& sp = image->Sprites[static_cast<std::size_t>(spIdx)];
                if (!DynamicSpriteVisible(sp.SpriteId, partEntry.Definition[ObjdField::DynamicSpritesBaseId],
                                          partEntry.Definition[ObjdField::NumDynamicSprites], nullptr))
                    continue;

                const DgrpPart part = ReadDgrpPart(*partEntry.File, sp, 0, nullptr);
                const DepthFrame* frame = part.Frame;
                const int width = part.Width, height = part.Height;
                if ((frame == nullptr && part.Legacy == nullptr) || !FrameHasPixels(width, height)) continue;

                const PluginObjectSpriteOverride* ov = nullptr;
                if (protoOverrides) ov = protoOverrides->Find({fakeObjId, spIdx});
                const int stageTag = ov != nullptr ? spriteVariant : 0;
                const int tex = PartTexture(partEntry, partEntry.Guid(), sp, frame, part.Legacy, width, height, part.PaletteId,
                                            ov != nullptr ? &ov->MediumRgba : nullptr, stageTag);
                if (tex < 0) continue;
                const std::optional<int> depthTex =
                    PartDepth(partEntry, partEntry.Guid(), sp, frame, width, height,
                              ov != nullptr && ov->MediumDepth ? &*ov->MediumDepth : nullptr, stageTag);
                const auto [offsetX, offsetY] = RotateCardinalOffset(0, sp.Offset2, sp.Offset3);
                const Base::Vector3 offset{offsetX, offsetY, sp.Offset1};
                const Base::Vector2 point = camera.Project(origin.X + offset.X / 16.f, origin.Y + offset.Y / 16.f, 0.f);
                const int spriteX = static_cast<int>(point.X + static_cast<float>(sp.X));
                const int spriteY =
                    static_cast<int>(point.Y - offset.Z / 5.f * mediumUnitHeight - static_cast<float>(height) + static_cast<float>(sp.Y));

                const auto BuildZoom = [&](const DrawGroupImage* zoomed, float zScale, const std::optional<std::vector<std::uint8_t>>* zRgba,
                                           const std::optional<std::vector<std::uint8_t>>* zDepth) -> std::optional<ZoomImage> {
                    if (zoomed == nullptr || spIdx >= static_cast<int>(zoomed->Sprites.size())) return std::nullopt;
                    if (zoomed->Sprites.size() != image->Sprites.size() && spIdx != 0) return std::nullopt;
                    const DrawGroupSprite& other = zoomed->Sprites[static_cast<std::size_t>(spIdx)];
                    if ((other.Flags & 1) != (sp.Flags & 1)) return std::nullopt;
                    const DgrpPart o = ReadDgrpPart(*partEntry.File, other, 0, nullptr);
                    if ((o.Frame == nullptr && o.Legacy == nullptr) || (o.Frame != nullptr) != (frame != nullptr) ||
                        !FrameHasPixels(o.Width, o.Height))
                        return std::nullopt;
                    const bool hasRgba = zRgba != nullptr && zRgba->has_value();
                    const int zStage = hasRgba ? stageTag : 0;
                    const int oTex = PartTexture(partEntry, partEntry.Guid(), other, o.Frame, o.Legacy, o.Width, o.Height, o.PaletteId,
                                                 hasRgba ? &**zRgba : nullptr, zStage);
                    if (oTex < 0) return std::nullopt;
                    const std::optional<int> oDepth = PartDepth(partEntry, partEntry.Guid(), other, o.Frame, o.Width, o.Height,
                                                                zDepth != nullptr && zDepth->has_value() ? &**zDepth : nullptr, zStage);
                    if (oDepth.has_value() != depthTex.has_value()) return std::nullopt;
                    const float zoomedX = static_cast<float>(static_cast<int>(zScale * point.X + static_cast<float>(other.X))) / zScale;
                    const float zoomedY = static_cast<float>(static_cast<int>(zScale * (point.Y - offset.Z / 5.f * mediumUnitHeight) -
                                                                              static_cast<float>(o.Height) + static_cast<float>(other.Y))) /
                                          zScale;
                    ZoomImage zoom;
                    zoom.Texture = oTex;
                    zoom.X = zoomedX - static_cast<float>(spriteX);
                    zoom.Y = zoomedY - static_cast<float>(spriteY);
                    zoom.Width = static_cast<float>(o.Width) / zScale;
                    zoom.Height = static_cast<float>(o.Height) / zScale;
                    zoom.DepthTexture = oDepth;
                    return zoom;
                };

                const std::pair<float, float> rawDepth = depthTex ? SpriteDepth(camera, origin, offset) : std::pair{0.f, 0.f};
                const float relSort = camera.DepthOrder(origin.X + offset.X / 16.f, origin.Y + offset.Y / 16.f) - refSortDepth;

                std::optional<int> shadowId = ShadowId(partEntry, shadowParts);
                if (shadowId) shadowId = RotateShadowId(*shadowId, camera.Orientation() & 3);
                const auto shadowBrightness = static_cast<std::int16_t>(partEntry.Definition[ObjdField::ShadowBrightness]);

                std::optional<ZoomImage> fsMed, fsNear, fsFar;
                if (!emittedShadowForSubTile && shadowId) {
                    emittedShadowForSubTile = true;
                    const auto RelShadow = [&](int zoom) -> std::optional<ZoomImage> {
                        auto abs = floorShadowAt(shadowId, shadowBrightness, outsideLightByte, zoom, origin.X, origin.Y, 0.f);
                        if (!abs) return std::nullopt;
                        abs->X = abs->X - static_cast<float>(spriteX);
                        abs->Y = abs->Y - static_cast<float>(spriteY);
                        return abs;
                    };
                    fsMed = RelShadow(2);
                    fsNear = RelShadow(3);
                    fsFar = RelShadow(1);
                }

                SceneSprite sprite;
                sprite.Texture = tex;
                sprite.X = static_cast<float>(spriteX) - refPoint.X;
                sprite.Y = static_cast<float>(spriteY) - refPoint.Y;
                sprite.Width = width;
                sprite.Height = height;
                sprite.Flip = (sp.Flags & 1) != 0;
                sprite.ObjectID = 0;
                sprite.Depth = relSort;
                sprite.Layer = 1;
                sprite.DepthTexture = depthTex;
                if (depthTex) {
                    sprite.DepthNear = rawDepth.first - refDepth;
                    sprite.DepthFar = rawDepth.second - refDepth;
                }
                sprite.Level = 1;
                if ((sp.Flags & 4) == 0) sprite.Room = 255;
                if (NearArt) sprite.Near = BuildZoom(nearImage, 2.f, ov != nullptr ? &ov->NearRgba : nullptr, ov != nullptr ? &ov->NearDepth : nullptr);
                sprite.Far = BuildZoom(farImage, 0.5f, ov != nullptr ? &ov->FarRgba : nullptr, ov != nullptr ? &ov->FarDepth : nullptr);
                sprite.Shadow = shadowId;
                sprite.ShadowBrightness = shadowBrightness;
                sprite.FloorShadow = fsMed;
                sprite.FloorShadowNear = fsNear;
                sprite.FloorShadowFar = fsFar;
                protoSprites.push_back(std::move(sprite));
            }
        }

        if (!protoSprites.empty() && protoSprites.size() <= 64) {
            groups.push_back(std::move(protoSprites));
            types.push_back(SceneryType{lead->Guid(), lead->Chunk->Label});
        }
    }

    if (groups.empty()) return {};
    return {std::move(groups), std::move(types)};
}

}  // namespace SimsSimulation
