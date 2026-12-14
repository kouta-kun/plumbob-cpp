#include <doctest.h>

#include <cstdint>
#include <utility>

#include "SimsEngine/Simulation/LotGeometry.hpp"

using namespace SimsEngine::Simulation;

// SimulationWorldOrientationUpdateStoresTheMaskedValueAndRecomputedBounds waits for SimulationWorld.
TEST_SUITE("LotGeometryTests") {
    TEST_CASE("NormalizeOrientationMatchesTheOriginalTwoBitMask") {
        const int rows[][2] = {{0, 0}, {1, 1}, {2, 2}, {3, 3}, {4, 0}, {-1, 3}, {-4, 0}};
        for (const auto& [input, expected] : rows) CHECK(LotGeometry::NormalizeOrientation(input) == expected);
    }

    TEST_CASE("TransformLotBoundsMatchesTheExtremaOfTransformedCorners") {
        const int rows[][6] = {{0, 64, 0, 63, 0, 63},  {1, 64, 0, 63, 0, 63},  {2, 64, 0, 63, 0, 63},
                               {3, 64, 0, 63, 0, 63},  {1, 32, 32, 63, 0, 31}, {3, 32, 0, 31, 32, 63}};
        for (const auto& r : rows)
            CHECK(LotGeometry::TransformLotBounds(r[1], r[0]) == LotCoordinateBounds{r[2], r[3], r[4], r[5]});
    }

    TEST_CASE("TransformSearchCenterMatchesTheOriginalLotOrientationTransform") {
        const int rows[][5] = {{0, 20, 35, 20, 35}, {1, 20, 35, 988, 20}, {2, 20, 35, 1003, 988}, {3, 20, 35, 35, 1003}};
        for (const auto& r : rows)
            CHECK(LotGeometry::TransformSearchCenter({r[1], r[2], 1}, r[0]) == ObjectPosition{r[3], r[4], 1});
    }

    TEST_CASE("TryTransformTileMatchesTheOriginal64By64Tables") {
        const int rows[][5] = {{1, 2, 3, 60, 2},  {2, 2, 3, 61, 60}, {3, 2, 3, 3, 61},
                               {1, 0, 0, 63, 0},  {2, 63, 63, 0, 0}, {3, 0, 63, 63, 63}};
        for (const auto& r : rows) {
            std::int8_t x = 0, y = 0;
            CHECK(LotGeometry::TryTransformTile(static_cast<std::int8_t>(r[1]), static_cast<std::int8_t>(r[2]), r[0], x, y));
            CHECK(x == r[3]);
            CHECK(y == r[4]);
        }
    }

    TEST_CASE("TryTransformTileLeavesUnsupportedInputsForTheCaller") {
        const int rows[][3] = {{-1, 0, 1}, {64, 0, 1}, {0, 64, 1}, {0, 0, 0}, {0, 0, 4}};
        for (const auto& r : rows) {
            std::int8_t x = 0, y = 0;
            CHECK_FALSE(
                LotGeometry::TryTransformTile(static_cast<std::int8_t>(r[0]), static_cast<std::int8_t>(r[1]), r[2], x, y));
            CHECK(x == static_cast<std::int8_t>(r[0]));
            CHECK(y == static_cast<std::int8_t>(r[1]));
        }
    }

    TEST_CASE("FootprintOffset_MasksToTheOriginalEightDirectionTable") {
        const int rows[][3] = {{0, 0, -16}, {1, 16, -16},  {2, 16, 0},  {3, 16, 16}, {4, 0, 16},
                               {5, -16, 16}, {6, -16, 0}, {7, -16, -16}, {8, 0, -16}, {-1, -16, -16}};
        for (const auto& r : rows)
            CHECK(LotGeometry::FootprintOffset(static_cast<std::int16_t>(r[0])) == std::pair<int, int>{r[1], r[2]});
    }

    TEST_CASE("SlotProjectionRoundsHalfUnitsAwayFromZero") {
        struct Row {
            std::int16_t direction;
            float slotX;
            float slotY;
            int x;
            int y;
        };
        for (const auto& r : {Row{0, 0.5f, 0, 101, 100}, Row{0, -0.5f, 0, 99, 100}, Row{4, 0.5f, 0, 99, 100},
                              Row{2, 0.5f, 0, 100, 101}})
            CHECK(LotGeometry::SlotPosition({100, 100, 1}, r.direction, r.slotX, r.slotY) == ObjectPosition{r.x, r.y, 1});
    }

    TEST_CASE("SlotProjectionMatchesTheSourceAxisAndSignForEveryAnchorDirection") {
        const int rows[][3] = {{0, 16, 0},  {1, 11, 11},   {2, 0, 16},  {3, -11, 11},
                               {4, -16, 0}, {5, -11, -11}, {6, 0, -16}, {7, 11, -11}};
        for (const auto& r : rows)
            CHECK(LotGeometry::SlotPosition({100, 100, 1}, static_cast<std::int16_t>(r[0]), 16, 0) ==
                  ObjectPosition{100 + r[1], 100 + r[2], 1});
    }
}
