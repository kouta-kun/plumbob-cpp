#pragma once

#include <cstdint>

namespace SimsEngine::Simulation {

struct SimulationClockControl {
    std::int16_t Word24 = 0;
    std::int16_t Word32 = 0;
    std::int16_t Word36 = 0;
    bool GlobalTimeHold() const { return Word32 == 0 && (Word36 == 0 || Word24 == 0); }
    friend bool operator==(const SimulationClockControl&, const SimulationClockControl&) = default;
};

}  // namespace SimsEngine::Simulation
