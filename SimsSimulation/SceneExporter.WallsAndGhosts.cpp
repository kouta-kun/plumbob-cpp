// SceneExporter.WallsAndGhosts.cs
#include <cmath>

#include "Base/BinaryPrimitives.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotRoadMarkings.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsSimulation/SceneDepth.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsEngine::World::LotFloors;
using SimsEngine::World::LotRoadMarkings;
using SimsEngine::World::LotWalls;

std::optional<LotArray> SceneExporter::ReadArray(const IffFile& lot, int id) {
    const IffChunk* chunk = lot.Find(ResourceType::Parse("Arry"), static_cast<std::uint16_t>(id));
    if (chunk == nullptr) return std::nullopt;
    return LotArray::Read(lot, *chunk);
}

std::optional<LotArray> SceneExporter::ReadWalls(const IffFile& lot, int level) {
    auto advanced = ReadArray(lot, LotWalls::AdvancedChunkId(level));
    if (advanced && advanced->ElementSize() >= 14) return advanced;
    return ReadArray(lot, LotWalls::LegacyChunkId(level));
}

std::vector<float> SceneExporter::ReadHeights(const IffFile& lot) {
    std::vector<float> heights(Size * Size);
    auto array = ReadArray(lot, 0);
    if (!array) return heights;
    for (int x = 0; x < Size; x++)
        for (int y = 0; y < Size; y++) heights[x * Size + y] = static_cast<float>(array->Element(x, y)[1] * 10);
    return heights;
}

std::vector<std::int16_t> SceneExporter::TerrainHeights(const IffFile& lot, int lotSize) {
    std::vector<std::int16_t> result(static_cast<std::size_t>(lotSize) * lotSize);
    auto array = ReadArray(lot, 0);
    if (!array) return result;
    for (int y = 0; y < lotSize; y++)
        for (int x = 0; x < lotSize; x++) result[y * lotSize + x] = array->Element(x, y)[1];
    return result;
}

std::vector<std::uint8_t> SceneExporter::ReadGrass(const IffFile& lot) {
    std::vector<std::uint8_t> grass(Size * Size, 127);
    auto array = ReadArray(lot, 6);
    if (!array) return grass;
    for (int x = 0; x < Size; x++)
        for (int y = 0; y < Size; y++)
            // Arry 6 stores grass state as a signed delta subtracted from 127.
            grass[x * Size + y] = static_cast<std::uint8_t>(127 - array->Element(x, y)[0]);
    return grass;
}

std::vector<std::uint16_t> SceneExporter::ReadFloors(const IffFile& lot, int level) {
    std::vector<std::uint16_t> floors(Size * Size);
    auto advanced = ReadArray(lot, LotFloors::AdvancedChunkId(level));
    auto standard = ReadArray(lot, LotFloors::LegacyChunkId(level));
    if (advanced && advanced->ElementSize() >= 2) {
        for (int x = 0; x < Size; x++)
            for (int y = 0; y < Size; y++)
                floors[x * Size + y] = Base::BinaryPrimitives::ReadUInt16LittleEndian(advanced->Element(x, y).first(2));
    } else if (standard) {
        for (int x = 0; x < Size; x++)
            for (int y = 0; y < Size; y++) floors[x * Size + y] = standard->Element(x, y)[0];
    }
    if (level == 1) {
        auto pool = ReadArray(lot, 9);
        auto water = ReadArray(lot, 10);
        const std::uint8_t waterSentinel = water && water->Element(0, 0)[0] == 0xff ? 0xff : 0;
        for (int x = 0; x < Size; x++)
            for (int y = 0; y < Size; y++) {
                auto& floor = floors[x * Size + y];
                if (pool && pool->Element(x, y)[0] < 0x10)
                    floor = 65535;
                else if (pool && pool->Element(x, y)[0] == 0x10 && floor == 0)
                    floor = 12;
                else if (water && water->Element(x, y)[0] != waterSentinel && floor == 0)
                    floor = 65534;
            }
        LotRoadMarkings::AlignWithRuns(floors, Size);
    }
    return floors;
}

std::uint16_t SceneExporter::WallStyle0(Base::ByteSpan tile) {
    return tile.size() >= 14 ? Base::BinaryPrimitives::ReadUInt16LittleEndian(tile.subspan(2, 2)) : tile[2];
}
std::uint16_t SceneExporter::WallStyle1(Base::ByteSpan tile) {
    return tile.size() >= 14 ? Base::BinaryPrimitives::ReadUInt16LittleEndian(tile.subspan(4, 2)) : tile[3];
}
std::uint16_t SceneExporter::WallPattern(Base::ByteSpan tile, int slot) {
    return tile.size() >= 14 ? Base::BinaryPrimitives::ReadUInt16LittleEndian(tile.subspan(6 + (slot - 4) * 2, 2))
                             : tile[slot];
}

XObject* SceneExporter::ContainmentParent(SimulationWorld& world, XObject& entity) {
    std::int16_t key = entity[ObjectData::ContainerId] > 0 ? entity[ObjectData::ContainerId]
                       : entity[ObjectData::SlotHierNumber] > 0 && entity[ObjectData::ParentId] > 0
                           ? entity[ObjectData::ParentId]
                           : std::int16_t{0};
    if (key <= 0) return nullptr;
    // ContainerId/ParentId store object-table slot keys, not raw ObjectIds.
    if (XObject* local = entity.ObjectTableEntry(key)) return local;
    return world.ObjectTableEntry(key);
}

// XPerson.Slots[2] holds logical slot 1 (head bone) because Slots[0] is a sentinel record.
bool SceneExporter::HeadSlotTargets(SimulationWorld& world, XPerson& owner, const XObject* attached) {
    if (owner.Slots.size() <= 2) return false;
    const std::int16_t key = owner.Slots[2];
    if (key == 0) return false;
    XObject* target = owner.ObjectTableEntry(key);
    if (target == nullptr) target = world.ObjectTableEntry(key);
    return target == attached;
}

Base::Vector3 SceneExporter::ResolveObjectPosition(
    XObject& entity, XObject* container, const std::function<Base::Vector3(const ObjectPosition&)>& rootPosition,
    const std::function<Base::Vector3(XPerson&)>& headPosition,
    const std::function<Base::Vector3(XObject&, int)>& authoredSlotPosition,
    const std::function<Base::Vector3(XPerson&)>& handPosition,
    const std::function<Base::Vector3(XPerson&)>& pelvisPosition,
    const std::function<Base::Vector3(XPerson&)>& headAttachmentPosition) {
    const int hierarchySlot = entity[ObjectData::SlotHierNumber];
    auto* containerPerson = dynamic_cast<XPerson*>(container);
    const bool entityIsPerson = dynamic_cast<XPerson*>(&entity) != nullptr;
    if (hierarchySlot == 2 && containerPerson && entityIsPerson) return headPosition(*containerPerson);
    if ((hierarchySlot == 1 || hierarchySlot == 5) && containerPerson && !entityIsPerson && handPosition)
        return handPosition(*containerPerson);
    if (hierarchySlot == 3 && containerPerson && !entityIsPerson && pelvisPosition)
        return pelvisPosition(*containerPerson);
    if (hierarchySlot == 4 && containerPerson && !entityIsPerson && headAttachmentPosition)
        return headAttachmentPosition(*containerPerson);
    if (hierarchySlot > 0 && container != nullptr) return authoredSlotPosition(*container, hierarchySlot - 1);
    return rootPosition(entity.Position);
}

bool SceneExporter::IsHierarchyContained(const XObject* entity) {
    return entity != nullptr && (*entity)[ObjectData::SlotHierNumber] > 0 &&
           ((*entity)[ObjectData::ContainerId] > 0 || (*entity)[ObjectData::ParentId] > 0);
}

std::pair<float, float> SceneExporter::RotateCardinalOffset(int direction, float dx, float dy) {
    switch (direction & 7) {
        case 0: return {dx, dy};
        case 2: return {-dy, dx};
        case 4: return {-dx, -dy};
        case 6: return {dy, -dx};
        default: return {0.0f, 0.0f};
    }
}

std::pair<float, float> SceneExporter::SpriteDepth(const LotCamera& camera, Base::Vector3 centre, Base::Vector3 offset) {
    constexpr float HalfStep = 1.0f / 97.97959f;  // 1 / (40 * sqrt(6))
    const auto anchor = camera.CameraPoint(centre.X + offset.X / 16.0f, centre.Y + offset.Y / 16.0f);
    const float altitude = centre.Z + offset.Z / 5.0f;
    return {SceneDepth::Project(anchor.X + 200.0f * HalfStep, anchor.Y + 200.0f * HalfStep, altitude),
            SceneDepth::Project(anchor.X - 54.0f * HalfStep, anchor.Y - 54.0f * HalfStep, altitude)};
}

}  // namespace SimsSimulation
