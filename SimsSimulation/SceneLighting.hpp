#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Base/Json.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::World {
class RoomMap;
}

namespace SimsSimulation {

struct SceneLighting {
    struct RGB {
        std::uint8_t R = 0;
        std::uint8_t G = 0;
        std::uint8_t B = 0;
        friend bool operator==(const RGB&, const RGB&) = default;
    };
    struct Room {
        int Id = 0;
        bool Outside = false;
        int Ambient = 0;
        int Daylight = 0;
        std::uint8_t R = 0;
        std::uint8_t G = 0;
        std::uint8_t B = 0;
        friend bool operator==(const Room&, const Room&) = default;
    };
    struct Light {
        float X = 0;
        float Y = 0;
        float Toward = 0;
        int Strength = 0;
        int Level = 0;
        bool Fire = false;
    };
    struct Window {
        int X = 0;
        int Y = 0;
        int Level = 0;
        int Side = -1;
    };
    struct State {
        RGB Outside;
        std::vector<Room> Rooms;
        RGB Backdrop;
        int Minutes = 0;
        int Phase = 0;
        std::optional<std::vector<Light>> Lights;
        std::optional<std::vector<Window>> Windows;
    };
    // The System.Text.Json output of the C# records (camelCase, nulls written).
    static Base::Json ToJson(const RGB& value);
    static Base::Json ToJson(const State& value);
    enum class FireLightKind { None = 0, Flame, Fireplace, Campfire, Torch, Candle };

    // 5 Sims 3D units above floor at 3 units per tile.
    static constexpr float LightLift = 5.0f / 3.0f;

    static std::uint32_t ObjectGuid(const SimsEngine::Simulation::XObject& item);
    static FireLightKind FireKind(const SimsEngine::Simulation::XObject& item);
    static bool IsLightSource(SimsEngine::Simulation::XObject& item);
    static int LightStrength(SimsEngine::Simulation::XObject& item, FireLightKind kind);
    static float LightLiftFor(FireLightKind kind);
    static bool IsWindow(SimsEngine::Simulation::XObject& item);
    static std::optional<State> Build(SimsEngine::Simulation::SimulationWorld& world, const SimsEngine::World::RoomMap* roomMap,
                                      std::int16_t house, const State* previous = nullptr);
};

}  // namespace SimsSimulation
