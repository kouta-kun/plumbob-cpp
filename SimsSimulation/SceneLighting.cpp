#include "SimsSimulation/SceneLighting.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/BurnPrimitive.hpp"
#include "SimsEngine/Simulation/Labels.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/World/RoomMap.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Simulation;
using SimsEngine::Formats::ObjdField;
using SimsEngine::World::RoomMap;

namespace {

constexpr std::uint32_t CampfireGuid = 0xF0D9AE7Fu;

bool OneOf(std::uint32_t guid, std::initializer_list<std::uint32_t> guids) {
    return std::find(guids.begin(), guids.end(), guid) != guids.end();
}

bool IsFireplaceGuid(std::uint32_t guid) {
    return OneOf(guid, {0x497A0C3Eu, 0x9D1A7773u, 0xD0814063u,  // Fireplace - Cheap (+ Left, Right)
                        0x8EAA68ADu, 0xD2C4735Cu, 0x34794586u,  // Fireplace - Moderate (+ Left, Right)
                        0x5D6B538Au, 0x72E724C8u, 0xAB2B356Cu,  // Fireplace - Expensive (+ Left, Right)
                        0xB5215809u, 0xB50A1003u, 0xB50B409Eu,  // Fireplace - Very Expensive (+ Left, Right)
                        0x3DEF46A0u, 0x14F36BBDu, 0x70C0617Cu,  // Fireplace - Souvenir (+ Left, Right)
                        0x3DEA8B15u, 0x3D9989D7u, 0xED2597B5u, 0x3D99C1DDu});  // Fireplace - Lodge
}

bool IsTorchGuid(std::uint32_t guid) {
    return OneOf(guid, {0xDA746262u,    // Lamp - Floor - Animated - Tiki Torch
                        0xA4E75CFFu,    // Lamp - Floor - Animated - Torch
                        0x00E22E1Eu});  // Lamp - Sconce - Torch (Castle 1)
}

bool IsCandleGuid(std::uint32_t guid) {
    return OneOf(guid, {0xDA6132FFu, 0x19057C09u, 0xE1577BE5u, 0x98A0A6D6u, 0xEA50C82Fu, 0x4E665BF5u, 0xE53B581Au, 0x0C0D4574u,
                        0xEE3F527Du, 0x3DBFC043u, 0xF9CA6B20u});
}

bool InsideLot(const XObject& item) {
    const int x = item.Position.X >> 4;
    const int y = item.Position.Y >> 4;
    return x > 0 && y > 0 && x < LotGeometry::LotDimension - 1 && y < LotGeometry::LotDimension - 1;
}

float OutsideLight(int phase) { return phase == 0 ? 1.0f : (phase == 1 || phase == 3) ? 0.5f : 0.0f; }

float ClampSpriteLight(float room, int phase) { return std::clamp(room, 0.5f, phase == 0 ? 1.0f : 0.8f); }

SceneLighting::RGB Backdrop(int phase, std::int16_t house) {
    if (house == 99) return {0x14, 0x14, 0x8c};
    if (phase == 0) return {0x73, 0x73, 0x73};
    if (phase == 1 || phase == 3) return {0x40, 0x40, 0x40};
    return {0x1a, 0x1a, 0x1a};
}

std::uint8_t Level(float light) {
    // Math.Round is banker's rounding.
    const int rounded = static_cast<int>(std::nearbyint(static_cast<double>(light * 255.0f)));
    return static_cast<std::uint8_t>(std::clamp(rounded, 0, 255));
}

}  // namespace

std::uint32_t SceneLighting::ObjectGuid(const XObject& item) {
    if (item.TypeRecord && item.TypeRecord->Key != 0) return static_cast<std::uint32_t>(item.TypeRecord->Key);
    if (static_cast<int>(item.Definition.size()) > static_cast<int>(ObjdField::Guid2))
        return static_cast<std::uint32_t>(static_cast<std::uint16_t>(item.Definition[static_cast<std::size_t>(ObjdField::Guid1)])) |
               (static_cast<std::uint32_t>(static_cast<std::uint16_t>(item.Definition[static_cast<std::size_t>(ObjdField::Guid2)])) << 16);
    return 0;
}

SceneLighting::FireLightKind SceneLighting::FireKind(const XObject& item) {
    const std::uint32_t guid = ObjectGuid(item);
    if (guid == static_cast<std::uint32_t>(BurnPrimitive::FireType)) return FireLightKind::Flame;
    if ((static_cast<int>(item.Definition.size()) > static_cast<int>(ObjdField::BuildModeType) &&
         item.Definition[static_cast<std::size_t>(ObjdField::BuildModeType)] == 5) ||
        (item.TypeRecord && item.TypeRecord->AutonomyAlternativeTypeFlag == 5) || IsFireplaceGuid(guid))
        return FireLightKind::Fireplace;
    if (guid == CampfireGuid) return FireLightKind::Campfire;
    if (IsTorchGuid(guid)) return FireLightKind::Torch;
    if (IsCandleGuid(guid)) return FireLightKind::Candle;
    return FireLightKind::None;
}

bool SceneLighting::IsLightSource(XObject& item) {
    if (dynamic_cast<XPerson*>(&item) || item[ObjectData::Hidden] != 0 || item.RoomWord84() < 0 || !InsideLot(item)) return false;
    const FireLightKind kind = FireKind(item);
    if (kind == FireLightKind::Flame) return true;
    if (kind == FireLightKind::Campfire && item.Attributes.size() >= 2 &&
        (item.Attributes[0] != 1 || item.Attributes[1] <= 0 || item.Attributes[1] >= 6))
        return false;
    return (item[ObjectData::FlagField2] & 0x400) != 0 && item[ObjectData::LightingContribution0100] != 0 &&
           item[ObjectData::LightSource] == 1;
}

int SceneLighting::LightStrength(XObject& item, FireLightKind kind) {
    const int raw = item[ObjectData::LightingContribution0100];
    switch (kind) {
        case FireLightKind::Flame:
        case FireLightKind::Campfire: return std::max(raw, 95);
        case FireLightKind::Fireplace: return std::max(raw, 85);
        case FireLightKind::Torch: return std::max(raw, 52);
        case FireLightKind::Candle: return std::clamp(std::max(raw, 28), 28, 44);
        default: return raw;
    }
}

float SceneLighting::LightLiftFor(FireLightKind kind) {
    switch (kind) {
        case FireLightKind::Flame: return 0.85f;
        case FireLightKind::Fireplace: return 0.68f;
        case FireLightKind::Campfire: return 0.62f;
        case FireLightKind::Torch: return 1.45f;
        case FireLightKind::Candle: return 0.95f;
        default: return LightLift;
    }
}

bool SceneLighting::IsWindow(XObject& item) {
    return !dynamic_cast<XPerson*>(&item) && (item[ObjectData::FlagField2] & 0x4000) != 0 && item.Position.X >= 0 && item.Position.Y >= 0;
}

std::optional<SceneLighting::State> SceneLighting::Build(SimulationWorld& world, const RoomMap* roomMap, std::int16_t house,
                                                         const State* previous) {
    std::set<std::uint16_t> allRoomIds;
    if (roomMap) allRoomIds.insert(roomMap->RoomIds.begin(), roomMap->RoomIds.end());
    for (const auto& pair : world.LotRoomMaps) allRoomIds.insert(pair.second->RoomIds.begin(), pair.second->RoomIds.end());
    if (allRoomIds.empty()) return std::nullopt;

    const int phase = world.Clock.TimeOfDay();
    const std::uint8_t outside = Level(ClampSpriteLight(OutsideLight(phase), phase));
    const int maxRoomId = std::max(static_cast<int>(*allRoomIds.rbegin()), static_cast<int>(RoomMap::NoRoom));
    const int count = maxRoomId + 1;
    std::vector<Room> rooms(static_cast<std::size_t>(count));
    for (int id = 0; id < count; id++) rooms[static_cast<std::size_t>(id)] = Room{id, true, 0, 100, outside, outside, outside};
    for (const std::uint16_t roomId : allRoomIds) {
        const int id = roomId;
        if (world.RoomIsOutside(static_cast<std::int16_t>(roomId))) {
            rooms[static_cast<std::size_t>(id)] = Room{id, true, 0, 100, outside, outside, outside};
            continue;
        }
        const PersonRoomMotiveEntry* entry = world.PersonRoomMotiveEntries.Find(roomId);
        if (!entry) throw Base::InvalidDataException("Room " + std::to_string(id) + " has no native room-motive record");
        const float light = ClampSpriteLight(SimulationWorld::DisplayedRoomLight(*entry), phase);
        const std::uint8_t level = Level(light);
        rooms[static_cast<std::size_t>(id)] = Room{id, false, std::min(100, entry->LightingObjectCount140), 0, level, level, level};
    }
    State state;
    state.Outside = RGB{outside, outside, outside};
    state.Rooms = previous && previous->Rooms == rooms ? previous->Rooms : std::move(rooms);
    state.Backdrop = Backdrop(phase, house);
    state.Minutes = world.Clock.Hour * 60 + world.Clock.Minute;
    state.Phase = phase;
    return state;
}

}  // namespace SimsSimulation

namespace SimsSimulation {

Base::Json SceneLighting::ToJson(const RGB& value) {
    return Base::Json::Object({{"r", value.R}, {"g", value.G}, {"b", value.B}});
}

Base::Json SceneLighting::ToJson(const State& value) {
    auto rooms = Base::Json::Array();
    for (const auto& room : value.Rooms)
        rooms.Add(Base::Json::Object({{"id", room.Id},
                                      {"outside", room.Outside},
                                      {"ambient", room.Ambient},
                                      {"daylight", room.Daylight},
                                      {"r", room.R},
                                      {"g", room.G},
                                      {"b", room.B}}));
    Base::Json lights;
    if (value.Lights) {
        lights = Base::Json::Array();
        for (const auto& light : *value.Lights)
            lights.Add(Base::Json::Object({{"x", light.X},
                                           {"y", light.Y},
                                           {"toward", light.Toward},
                                           {"strength", light.Strength},
                                           {"level", light.Level},
                                           {"fire", light.Fire}}));
    }
    Base::Json windows;
    if (value.Windows) {
        windows = Base::Json::Array();
        for (const auto& window : *value.Windows)
            windows.Add(Base::Json::Object(
                {{"x", window.X}, {"y", window.Y}, {"level", window.Level}, {"side", window.Side}}));
    }
    return Base::Json::Object({{"outside", ToJson(value.Outside)},
                               {"rooms", std::move(rooms)},
                               {"backdrop", ToJson(value.Backdrop)},
                               {"minutes", value.Minutes},
                               {"phase", value.Phase},
                               {"lights", std::move(lights)},
                               {"windows", std::move(windows)}});
}

}  // namespace SimsSimulation
