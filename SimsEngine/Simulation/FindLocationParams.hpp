#pragma once

#include <cstdint>

namespace SimsEngine::Simulation {

struct FindLocationParams {
    bool UseCenter = true;
    int CenterX = 0;
    int CenterY = 0;
    int Height = 0;
    std::int16_t Direction = -1;
    std::uint8_t ContinueFlag = 1;
    std::uint8_t FlagB = 0;
    std::uint8_t FlagC = 0;
    bool RandomizeCenter = false;
    bool HasTarget = false;
};

}  // namespace SimsEngine::Simulation
