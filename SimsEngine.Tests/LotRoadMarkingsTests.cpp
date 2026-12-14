#include <doctest.h>

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#include "SimsEngine/World/LotRoadMarkings.hpp"

using SimsEngine::World::LotRoadMarkings;

namespace {
constexpr int Size = 64;

std::vector<std::uint16_t> Road(bool alongX, std::uint16_t line) {
    std::vector<std::uint16_t> floors(Size * Size);
    for (int along = 1; along < 60; along++)
        for (int across = 2; across <= 8; across++) {
            const int x = alongX ? along : across;
            const int y = alongX ? across : along;
            floors[x * Size + y] = across == 5 && along % 6 < 3 ? line : std::uint16_t{9};
        }
    return floors;
}
}  // namespace

TEST_SUITE("LotRoadMarkingsTests") {
    TEST_CASE("CentreLinesFollowTheRoad") {
        struct Row {
            bool alongX;
            std::uint16_t stored;
            int expectedChanges;
        };
        for (const auto& row : {Row{true, LotRoadMarkings::LineAlongX, 0}, Row{true, LotRoadMarkings::LineAlongY, 29},
                                Row{false, LotRoadMarkings::LineAlongY, 0}, Row{false, LotRoadMarkings::LineAlongX, 29}}) {
            auto floors = Road(row.alongX, row.stored);
            CHECK(LotRoadMarkings::AlignWithRuns(floors, Size) == row.expectedChanges);
            const auto expected = row.alongX ? LotRoadMarkings::LineAlongX : LotRoadMarkings::LineAlongY;
            CHECK(std::none_of(floors.begin(), floors.end(), [&](std::uint16_t value) {
                return (value == LotRoadMarkings::LineAlongX || value == LotRoadMarkings::LineAlongY) && value != expected;
            }));
        }
    }

    TEST_CASE("CrossingLinesAndLoneTilesTurnWithTheRestOfTheLot") {
        auto floors = Road(true, LotRoadMarkings::LineAlongY);
        for (int y = 2; y <= 8; y++) floors[61 * Size + y] = LotRoadMarkings::LineAlongX;
        floors[62 * Size + 20] = LotRoadMarkings::LineAlongY;
        CHECK(LotRoadMarkings::AlignWithRuns(floors, Size) == 37);
        for (int y = 2; y <= 8; y++) CHECK(floors[61 * Size + y] == LotRoadMarkings::LineAlongY);
        CHECK(floors[62 * Size + 20] == LotRoadMarkings::LineAlongX);
        CHECK(LotRoadMarkings::AlignWithRuns(floors, Size) == 0);
    }
}
