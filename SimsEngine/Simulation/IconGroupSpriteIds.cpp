#include "SimsEngine/Simulation/IconGroupSpriteIds.hpp"

namespace SimsEngine::Simulation {

const std::array<std::int16_t, 19> IconGroupSpriteIds::DefaultGroupZero = {
    200, 201, 202, 203, 204, 205, 206, 207, 208, 209, 210, 211, 212, 213, 400, 401, 402, 403, 0,
};

const std::array<std::int16_t, 11> IconGroupSpriteIds::BaseSprites = {-1,  100, 400, 200, 300, 500,
                                                                      600, -1,  700, 800, 900};

std::int16_t IconGroupSpriteIds::GetSpriteId(int group, int icon) {
    if (static_cast<std::uint32_t>(group) >= BaseSprites.size()) return 0;
    const auto baseSprite = BaseSprites[group];
    if (baseSprite == -1)
        return group == 0 && static_cast<std::uint32_t>(icon) < DefaultGroupZero.size() ? DefaultGroupZero[icon]
                                                                                        : std::int16_t{0};
    return static_cast<std::int16_t>(baseSprite + icon);
}

std::int16_t IconGroupSpriteIds::GetBalloonSpriteId(int type) {
    return type >= 0 && type < 3 ? static_cast<std::int16_t>(BaseSprites[1] + type) : std::int16_t{0};
}

}  // namespace SimsEngine::Simulation
