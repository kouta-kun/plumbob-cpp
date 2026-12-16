#pragma once

#include <cstdint>
#include <utility>

#include "SimsEngine/Simulation/ObjectPosition.hpp"

namespace SimsEngine::Simulation {

class LotGeometry {
public:
    static constexpr int LotDimension = 0x40;
    static constexpr int MaxSupportedStories = 16;
    static constexpr int BasementLevel = MaxSupportedStories;
    static constexpr int MaxAboveGroundStories = MaxSupportedStories - 1;
    // The C# engine adds more than two stories and basements, which the original game does not have. Off: none can
    // be built. Lots that already have them still load.
    static constexpr bool LotEnhancements = false;
    static constexpr int NoLevel = MaxSupportedStories + 1;

    static bool IsBasement(int level);
    static int Elevation(int level);
    static int LevelAtElevation(int elevation);
    static int OffsetLevel(int level, int offset);
    static int ElevationDelta(int fromLevel, int toLevel);
    static int NormalizeOrientation(int orientation);
    static ObjectPosition TransformSearchCenter(ObjectPosition position, int orientation);
    static bool TryTransformTile(std::int8_t x, std::int8_t y, int orientation, std::int8_t& transformedX,
                                 std::int8_t& transformedY);
    static LotCoordinateBounds TransformLotBounds(int dimension, int orientation);
    static std::pair<int, int> FootprintOffset(std::int16_t direction);
    static ObjectPosition SlotPosition(ObjectPosition anchor, std::int16_t direction, float slotX, float slotY);
};

}  // namespace SimsEngine::Simulation
