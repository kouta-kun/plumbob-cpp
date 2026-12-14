#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class IconGroupSpriteIds {
public:
    static std::int16_t GetSpriteId(int group, int icon);
    static std::int16_t GetBalloonSpriteId(int type);

private:
    static const std::array<std::int16_t, 19> DefaultGroupZero;
    static const std::array<std::int16_t, 11> BaseSprites;
};

}  // namespace SimsEngine::Simulation
