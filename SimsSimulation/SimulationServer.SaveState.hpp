#pragma once

// The server's save records (nested types of SimulationServer in C#) and their JSON form, which is what
// System.Text.Json writes with camelCase names and named floating-point literals.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Base/Json.hpp"
#include "SimsEngine/Simulation/RoutePersistence.hpp"
#include "SimsSimulation/SaveCompatibility.hpp"

namespace SimsSimulation {

struct SavedDialogSnapshot {
    std::string Token;
    std::int16_t OwnerId = 0;
    std::optional<std::int16_t> IconId;
    std::uint8_t Kind = 0;
    std::string Title;
    std::string Message;
    std::optional<std::string> Yes;
    std::optional<std::string> No;
    std::optional<std::string> Cancel;
    bool Blocking = true;
    bool AwaitsResponse = true;
    int State = 0;
    bool Visible = true;
    std::uint16_t ImageBitmapId = 0;
    std::optional<std::uint8_t> BookMode;
};

struct SavedSuspendedHomeLot;

struct SaveRuntimeMetadata {
    int Version = 1;
    int Speed = 1;
    std::optional<std::vector<SimsEngine::Simulation::PersonAnimationRuntimeSnapshot>> PersonAnimations;
    std::optional<std::string> LotSha256;
    std::optional<std::vector<SavedDialogSnapshot>> Dialogs;
    std::optional<int> Budget;
    std::optional<std::vector<int>> RestrictedActivePersonKeys;
    std::shared_ptr<const SavedSuspendedHomeLot> SuspendedHome;
    std::optional<int> ClockTicks;
    std::optional<int> ClockDay;

    Base::Json ToJson() const;
    static SaveRuntimeMetadata FromJson(const Base::Json& json);
};

struct SavedSuspendedHomeLot {
    std::int16_t HomeHouse = 0;
    std::optional<std::uint16_t> HomeFamilyChunkId;
    std::string LotState;  // base64
    SaveRuntimeMetadata Runtime;
    int Speed = 1;

    Base::Json ToJson() const;
    static SavedSuspendedHomeLot FromJson(const Base::Json& json);
};

struct SaveEnvelope {
    int SchemaVersion = 0;
    std::string Engine;
    std::string PackFingerprint;
    std::int16_t House = 0;
    std::int64_t Updates = 0;
    std::string State;  // base64
    std::optional<std::vector<SaveCompatibility::PackRecord>> Packs;
    std::optional<Base::Json> Plugins;
    int Neighborhood = 1;
    std::optional<SaveRuntimeMetadata> Runtime;
    std::optional<std::string> NeighborhoodState;
    std::optional<SavedSuspendedHomeLot> SuspendedHome;
    std::optional<std::vector<int>> RestrictedActivePersonKeys;
    std::optional<std::string> CorePackFingerprint;

    Base::Json ToJson() const;
    static SaveEnvelope FromJson(const Base::Json& json);
};

}  // namespace SimsSimulation
