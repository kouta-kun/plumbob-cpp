#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

struct PictureInPictureOptions {
    bool Live = true;
};

struct PictureInPictureEvent {
    std::int64_t Sequence = 0;
    int ObjectId = 0;
    bool Open = false;
    bool Force = false;
    bool SnapshotRequested = false;
    int DurationMilliseconds = 0;
    std::uint8_t Flags = 0;
    std::uint8_t Byte2 = 0;
    std::uint8_t Byte3 = 0;
    std::optional<std::string> Text;
};

}  // namespace SimsEngine::Simulation
