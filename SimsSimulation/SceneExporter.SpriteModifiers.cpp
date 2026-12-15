// SceneExporter.SpriteModifiers.cs: lets a plugin replace the sprites of chosen objects.
#include <algorithm>
#include <cstring>

#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using namespace SimsNative::Plugins;

std::optional<SceneExporter::PluginSpriteOverrides> SceneExporter::BuildPluginSpriteOverrides(
    const IffFile& lot, SimulationWorld& world, const Content::ObjectRegistry& registry, const LotCamera& camera, int lotSize,
    IPluginObjectSpriteModifier* modifier, const std::function<Base::Vector3(XObject&)>& objectPosition,
    const std::function<bool(const XObject*)>& isContained) {
    if (modifier == nullptr || modifier->SpriteVariant() == 0) return std::nullopt;

    std::shared_ptr<World::RoomMap> level1Rooms;
    world.LotRoomMaps.TryGetValue(1, level1Rooms);
    Base::Dictionary<std::int16_t, std::vector<CapturedGroupObject>> groups;

    for (XObject* obj : world.WalkOrder) {
        if (dynamic_cast<XPerson*>(obj) != nullptr || obj->Position.Height != 1 || obj->Position.X < 0 || obj->Position.Y < 0 ||
            (*obj)[ObjectData::Hidden] != 0)
            continue;
        if ((*obj)[ObjectData::ContainerId] != 0 || (*obj)[ObjectData::ParentId] != 0 || isContained(obj)) continue;

        const auto guid = static_cast<std::uint32_t>(obj->TypeRecord ? obj->TypeRecord->Key : 0);
        if (guid == 0 || guid == 2179383033u) continue;
        const auto entry = registry.Find(guid);
        if (!entry) continue;

        std::string name;
        if (obj->TypeRecord && obj->TypeRecord->Name) name = *obj->TypeRecord->Name;
        else if (!entry->Chunk->Label.empty()) name = entry->Chunk->Label;
        else if (const auto catalog = entry->CatalogString(0, 1)) name = *catalog;
        bool isBuildFoliage = entry->Definition[ObjdField::BuildModeType] == 4;
        if (!isBuildFoliage && entry->Definition[ObjdField::MasterId] != 0) {
            const auto alternative = registry.FindAlternativeType(*entry);
            isBuildFoliage = alternative && alternative->Definition[ObjdField::BuildModeType] == 4;
        }

        const int tx = obj->Position.X >> 4;
        const int ty = obj->Position.Y >> 4;
        bool outside = !level1Rooms;
        if (level1Rooms) {
            outside = static_cast<unsigned>(tx) < static_cast<unsigned>(level1Rooms->Width) &&
                      static_cast<unsigned>(ty) < static_cast<unsigned>(level1Rooms->Height);
            if (outside) {
                const std::uint16_t room = level1Rooms->RoomAt(tx, ty);
                outside = room != World::RoomMap::NoRoom && level1Rooms->IsOutside(room);
            }
        }
        const bool sheltered = IsShelteredAt(&lot, world, lotSize, obj->Position);
        const std::int16_t leadId = obj->MultiTileMasterId != 0 ? obj->MultiTileMasterId : obj->Id;

        PluginObjectSpriteMember candidate;
        candidate.ObjectId = obj->Id;
        candidate.LeadObjectId = leadId;
        candidate.Guid = guid;
        candidate.Name = name;
        candidate.IsBuildFoliage = isBuildFoliage;
        candidate.Outside = outside;
        candidate.Sheltered = sheltered;
        candidate.Origin = objectPosition(*obj);
        candidate.Direction = (*obj)[ObjectData::Direction];
        candidate.Graphic = (*obj)[ObjectData::Graphic];

        if (!modifier->SelectsObject(candidate)) continue;

        std::vector<CapturedGroupObject>* list = groups.Find(leadId);
        if (list == nullptr) {
            groups.Set(leadId, {});
            list = groups.Find(leadId);
            list->reserve(4);
        }
        std::optional<std::vector<std::int16_t>> flags;
        if (!obj->DynamicSpriteFlags.empty()) flags = obj->DynamicSpriteFlags;
        list->push_back({candidate, entry, std::move(flags)});
    }

    if (groups.Count() == 0) return std::nullopt;

    PluginSpriteOverrides result;
    constexpr float mediumUnitHeight = 152.f / 7.f;

    for (auto& [leadId, members] : groups) {
        (void)leadId;
        // List.Sort is unstable, but the (guid, object id) keys are unique, so any sort gives the same order.
        std::ranges::sort(members, [](const CapturedGroupObject& a, const CapturedGroupObject& b) {
            return a.Member.Guid != b.Member.Guid ? a.Member.Guid < b.Member.Guid : a.Member.ObjectId < b.Member.ObjectId;
        });

        const auto captures = CaptureGroupParts(members, camera, mediumUnitHeight);
        if (captures.empty()) continue;

        std::vector<PluginObjectSpriteMember> memberDescriptors;
        for (const auto& m : members) memberDescriptors.push_back(m.Member);
        auto transformed = modifier->TransformObjectGroup(camera.Orientation(), memberDescriptors, captures);
        if (!transformed) continue;

        for (std::size_t ci = 0; ci < captures.size() && ci < transformed->size(); ci++) {
            if ((*transformed)[ci])
                result.Set({members[static_cast<std::size_t>(captures[ci].MemberIndex)].Member.ObjectId, captures[ci].SpriteIndex},
                           *(*transformed)[ci]);
        }
    }

    if (result.Count() == 0) return std::nullopt;
    return result;
}

std::vector<PluginObjectSpritePart> SceneExporter::CaptureGroupParts(const std::vector<CapturedGroupObject>& members,
                                                                     const LotCamera& camera, float mediumUnitHeight) {
    std::vector<PluginObjectSpritePart> captures;
    captures.reserve(members.size());
    for (int mi = 0; mi < static_cast<int>(members.size()); mi++) {
        const CapturedGroupObject& m = members[static_cast<std::size_t>(mi)];
        const auto baseGraphic = static_cast<std::uint16_t>(m.Entry->Definition[ObjdField::BaseGraphic]);
        const std::uint16_t selectedGraphic = SelectedGraphic(baseGraphic, m.Member.Graphic);
        const IffChunk* groupChunk = m.Entry->File->Find(ResourceType::Dgrp, selectedGraphic);
        if (groupChunk == nullptr) continue;
        std::shared_ptr<const DrawGroup> group;
        try {
            group = CachedGroup(*m.Entry->File, *groupChunk);
        } catch (const ResourceFormatException&) {
            continue;
        }

        const DrawGroupImage* image = SelectedImage(*group, m.Member.Direction, camera.Orientation());
        if (image == nullptr) continue;
        const DrawGroupImage* nearImage = SelectedImage(*group, m.Member.Direction, camera.Orientation(), 3);
        const DrawGroupImage* farImage = SelectedImage(*group, m.Member.Direction, camera.Orientation(), 1);

        for (int si = 0; si < static_cast<int>(image->Sprites.size()); si++) {
            const DrawGroupSprite& sp = image->Sprites[static_cast<std::size_t>(si)];
            if (!DynamicSpriteVisible(sp.SpriteId, m.Entry->Definition[ObjdField::DynamicSpritesBaseId],
                                      m.Entry->Definition[ObjdField::NumDynamicSprites],
                                      m.DynamicFlags ? &*m.DynamicFlags : nullptr))
                continue;
            const DgrpPart med = ReadDgrpPart(*m.Entry->File, sp, m.Member.ObjectId, nullptr);
            if ((med.Frame == nullptr && med.Legacy == nullptr) || !FrameHasPixels(med.Width, med.Height)) continue;
            const ByteArray medRgba = GetPartRgbaBytes(*m.Entry->File, sp, med.Frame, med.Legacy, med.Width, med.Height, med.PaletteId);
            if (!medRgba) continue;
            const ByteArray medDepth = med.Frame != nullptr ? GetPartDepthBytes(*m.Entry->File, sp, *med.Frame) : nullptr;

            const auto [offX, offY] = RotateCardinalOffset(m.Member.Direction, sp.Offset2, sp.Offset3);
            const Base::Vector3 offset{offX, offY, sp.Offset1};
            const auto point = camera.Project(m.Member.Origin.X + offset.X / 16.f, m.Member.Origin.Y + offset.Y / 16.f,
                                              m.Member.Origin.Z * 40.f);
            const int medScreenX = static_cast<int>(point.X + static_cast<float>(sp.X));
            const int medScreenY = static_cast<int>(point.Y - offset.Z / 5.f * mediumUnitHeight - static_cast<float>(med.Height) +
                                                    static_cast<float>(sp.Y));
            const bool flip = (sp.Flags & 1) != 0;
            const std::pair<float, float> depthRange = medDepth ? SpriteDepth(camera, m.Member.Origin, offset) : std::pair{0.5f, 0.52f};

            bool hasNear = false;
            int nearScreenX = medScreenX * 2;
            int nearScreenY = medScreenY * 2;
            int nearW = med.Width * 2;
            int nearH = med.Height * 2;
            std::vector<std::uint8_t> nearRgba;
            std::optional<std::vector<std::uint8_t>> nearDepth;

            bool useNear = false;
            if (nearImage != nullptr && si < static_cast<int>(nearImage->Sprites.size()) &&
                (nearImage->Sprites.size() == image->Sprites.size() || si == 0) &&
                (nearImage->Sprites[static_cast<std::size_t>(si)].Flags & 1) == (sp.Flags & 1)) {
                const DrawGroupSprite& nsp = nearImage->Sprites[static_cast<std::size_t>(si)];
                const DgrpPart near = ReadDgrpPart(*m.Entry->File, nsp, m.Member.ObjectId, nullptr);
                if ((near.Frame != nullptr || near.Legacy != nullptr) && (near.Frame != nullptr) == (med.Frame != nullptr) &&
                    FrameHasPixels(near.Width, near.Height)) {
                    const ByteArray nBytes =
                        GetPartRgbaBytes(*m.Entry->File, nsp, near.Frame, near.Legacy, near.Width, near.Height, near.PaletteId);
                    if (nBytes) {
                        useNear = true;
                        hasNear = true;
                        nearW = near.Width;
                        nearH = near.Height;
                        nearScreenX = static_cast<int>(2.f * point.X + static_cast<float>(nsp.X));
                        nearScreenY = static_cast<int>(2.f * (point.Y - offset.Z / 5.f * mediumUnitHeight) -
                                                       static_cast<float>(near.Height) + static_cast<float>(nsp.Y));
                        nearRgba = *nBytes;
                        if (near.Frame != nullptr) {
                            const ByteArray depthBytes = GetPartDepthBytes(*m.Entry->File, nsp, *near.Frame);
                            if (depthBytes) nearDepth = *depthBytes;
                        }
                    }
                }
            }
            if (!useNear) {
                nearRgba = Upscale2xRgba(*medRgba, med.Width, med.Height);
                if (medDepth) nearDepth = Upscale2xDepth(*medDepth, med.Width, med.Height);
            }

            bool hasFar = false;
            int farW = std::max(1, med.Width / 2);
            int farH = std::max(1, med.Height / 2);
            if (farImage != nullptr && si < static_cast<int>(farImage->Sprites.size()) &&
                (farImage->Sprites.size() == image->Sprites.size() || si == 0) &&
                (farImage->Sprites[static_cast<std::size_t>(si)].Flags & 1) == (sp.Flags & 1)) {
                const DrawGroupSprite& fsp = farImage->Sprites[static_cast<std::size_t>(si)];
                const DgrpPart far = ReadDgrpPart(*m.Entry->File, fsp, m.Member.ObjectId, nullptr);
                if ((far.Frame != nullptr || far.Legacy != nullptr) && (far.Frame != nullptr) == (med.Frame != nullptr) &&
                    FrameHasPixels(far.Width, far.Height)) {
                    hasFar = true;
                    farW = far.Width;
                    farH = far.Height;
                }
            }

            PluginObjectSpritePart part;
            part.MemberIndex = mi;
            part.SpriteIndex = si;
            part.NearX = nearScreenX;
            part.NearY = nearScreenY;
            part.NearW = nearW;
            part.NearH = nearH;
            part.Flip = flip;
            part.DepthNear = depthRange.first;
            part.DepthFar = depthRange.second;
            part.NearRgba = std::move(nearRgba);
            part.NearDepth = std::move(nearDepth);
            part.MedW = med.Width;
            part.MedH = med.Height;
            part.FarW = farW;
            part.FarH = farH;
            part.HasNear = hasNear;
            part.HasFar = hasFar;
            captures.push_back(std::move(part));
        }
    }
    return captures;
}

std::vector<std::uint8_t> SceneExporter::Upscale2xRgba(const std::vector<std::uint8_t>& src, int w, int h) {
    const int nw = w * 2, nh = h * 2;
    std::vector<std::uint8_t> dst(static_cast<std::size_t>(nw) * static_cast<std::size_t>(nh) * 4);
    for (int y = 0; y < nh; y++) {
        const int sy = y >> 1;
        for (int x = 0; x < nw; x++) {
            const int sx = x >> 1;
            std::memcpy(&dst[static_cast<std::size_t>((y * nw + x) * 4)], &src[static_cast<std::size_t>((sy * w + sx) * 4)], 4);
        }
    }
    return dst;
}

std::vector<std::uint8_t> SceneExporter::Upscale2xDepth(const std::vector<std::uint8_t>& src, int w, int h) {
    const int nw = w * 2, nh = h * 2;
    std::vector<std::uint8_t> dst(static_cast<std::size_t>(nw) * static_cast<std::size_t>(nh));
    for (int y = 0; y < nh; y++) {
        const int sy = y >> 1;
        for (int x = 0; x < nw; x++) dst[static_cast<std::size_t>(y * nw + x)] = src[static_cast<std::size_t>(sy * w + (x >> 1))];
    }
    return dst;
}

}  // namespace SimsSimulation
