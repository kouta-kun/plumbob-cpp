#include "SimsEngine/Simulation/LotGeometry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

#include "Base/Exceptions.hpp"
#include "SimsEngine/World/LotSupport.hpp"

namespace SimsEngine::Simulation {

bool LotGeometry::IsBasement(int level) { return level == BasementLevel; }

int LotGeometry::Elevation(int level) { return level == BasementLevel ? -1 : level - 1; }

int LotGeometry::LevelAtElevation(int elevation) {
    if (elevation == -1) return BasementLevel;
    if (elevation >= 0 && elevation < MaxAboveGroundStories) return elevation + 1;
    return NoLevel;
}

int LotGeometry::OffsetLevel(int level, int offset) {
    return offset == 0 || level < 1 || level > MaxSupportedStories ? level + offset
                                                                   : LevelAtElevation(Elevation(level) + offset);
}

int LotGeometry::ElevationDelta(int fromLevel, int toLevel) {
    return fromLevel >= 1 && fromLevel <= MaxSupportedStories && toLevel >= 1 && toLevel <= MaxSupportedStories
               ? Elevation(toLevel) - Elevation(fromLevel)
               : toLevel - fromLevel;
}

int LotGeometry::NormalizeOrientation(int orientation) { return orientation & 3; }

ObjectPosition LotGeometry::TransformSearchCenter(ObjectPosition position, int orientation) {
    orientation = NormalizeOrientation(orientation);
    switch (orientation) {
        case 0: return position;
        case 1: return {0x3ff - position.Y, position.X, position.Height};
        case 2: return {0x3ff - position.X, 0x3ff - position.Y, position.Height};
        default: return {position.Y, 0x3ff - position.X, position.Height};
    }
}

bool LotGeometry::TryTransformTile(std::int8_t x, std::int8_t y, int orientation, std::int8_t& transformedX,
                                   std::int8_t& transformedY) {
    transformedX = x;
    transformedY = y;
    if (orientation < 1 || orientation > 3 || x < 0 || x >= 64 || y < 0 || y >= 64) return false;

    int tx = 0;
    int ty = 0;
    switch (orientation) {
        case 1: tx = 63 - y; ty = x; break;
        case 2: tx = 63 - x; ty = 63 - y; break;
        case 3: tx = y; ty = 63 - x; break;
        default: throw Base::InvalidOperationException("Validated lot orientation must be between 1 and 3.");
    }
    transformedX = static_cast<std::int8_t>(tx);
    transformedY = static_cast<std::int8_t>(ty);
    return true;
}

LotCoordinateBounds LotGeometry::TransformLotBounds(int dimension, int orientation) {
    if (dimension < 1 || dimension > 64)
        throw Base::ArgumentOutOfRangeException("Lot dimension must fit the 64 \xC3\x97 64 transform table.");
    orientation = NormalizeOrientation(orientation);
    const auto edge = static_cast<std::int8_t>(dimension - 1);
    const std::pair<std::int8_t, std::int8_t> corners[] = {{0, 0}, {edge, 0}, {0, edge}, {edge, edge}};
    int minX = std::numeric_limits<int>::max();
    int maxX = std::numeric_limits<int>::min();
    int minY = std::numeric_limits<int>::max();
    int maxY = std::numeric_limits<int>::min();
    for (const auto& corner : corners) {
        auto x = corner.first;
        auto y = corner.second;
        if (orientation != 0 && !TryTransformTile(corner.first, corner.second, orientation, x, y))
            throw Base::InvalidOperationException("A validated lot corner must be covered by the transform table.");
        minX = std::min<int>(minX, x);
        maxX = std::max<int>(maxX, x);
        minY = std::min<int>(minY, y);
        maxY = std::max<int>(maxY, y);
    }
    return {minX, maxX, minY, maxY};
}

std::pair<int, int> LotGeometry::FootprintOffset(std::int16_t direction) {
    switch (direction & 7) {
        case 0: return {0, -16};
        case 1: return {16, -16};
        case 2: return {16, 0};
        case 3: return {16, 16};
        case 4: return {0, 16};
        case 5: return {-16, 16};
        case 6: return {-16, 0};
        case 7: return {-16, -16};
        default: throw Base::InvalidOperationException("A three-bit direction must be between 0 and 7.");
    }
}

ObjectPosition LotGeometry::SlotPosition(ObjectPosition anchor, std::int16_t direction, float slotX, float slotY) {
    const float angle = static_cast<float>(direction & 7) * (std::numbers::pi_v<float> / 4.0f);
    const float sin = std::sin(angle);
    const float cos = std::cos(angle);
    // MidpointRounding.AwayFromZero
    const float x = std::round(cos * slotX - sin * slotY);
    const float y = std::round(sin * slotX + cos * slotY);
    const auto checkedAdd = [](int a, int b) {
        const std::int64_t sum = std::int64_t{a} + b;
        if (sum < std::numeric_limits<int>::min() || sum > std::numeric_limits<int>::max())
            throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
        return static_cast<int>(sum);
    };
    const int newX = checkedAdd(anchor.X, World::LotSupport::ToInt32(x));
    const int newY = checkedAdd(anchor.Y, World::LotSupport::ToInt32(y));
    return {newX, newY, anchor.Height};
}

}  // namespace SimsEngine::Simulation
