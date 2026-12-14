#include <doctest.h>

#include "SimsEngine/World/RoofGrid.hpp"

using namespace SimsEngine::World;

namespace {

RoofGrid Square(int size, int from, int to) {
    RoofGrid grid(size);
    for (int row = from; row <= to; row++)
        for (int column = from; column <= to; column++) grid.Seed(row, column, true, false);
    return grid;
}

}  // namespace

TEST_SUITE("RoofGridTests") {
    TEST_CASE("HeightIsTheNumberOfFullyRoofedRingsAroundACell") {
        auto grid = Square(16, 4, 10);
        grid.Plan(false);
        CHECK(grid.Height(7, 7) == 4);
        CHECK(grid.Height(4, 4) == 1);
        CHECK(grid.Height(5, 5) == 2);
        CHECK(grid.Height(6, 6) == 3);
    }

    TEST_CASE("AnEmptyLotDoesNotGrowARoof") {
        RoofGrid grid(16);
        grid.Plan(false);
        CHECK_MESSAGE(!grid.Has(5, 5), "growth requires an original roof neighbour");
        CHECK_MESSAGE(!grid.Has(0, 0), "the border row is never planned");
    }

    TEST_CASE("GrowthAddsOnlyOneRingAndDoesNotPropagateFromGrownCells") {
        auto grid = Square(16, 4, 10);
        grid.Plan(false);
        CHECK(grid.Has(3, 7));
        CHECK_FALSE(grid.Has(2, 7));
        CHECK(grid.Has(11, 7));
        CHECK_FALSE(grid.Has(12, 7));
    }

    TEST_CASE("ABlockedCellStaysOpen") {
        auto grid = Square(16, 4, 10);
        grid.Seed(3, 8, false, true);
        grid.Plan(false);
        CHECK_FALSE(grid.Has(3, 8));
    }

    TEST_CASE("TheApexOfASquareRoofHasNoEqualHeightNeighboursAndUsesResource0x100") {
        auto grid = Square(16, 4, 10);
        grid.Plan(false);
        CHECK(grid.Shape(7, 7) == 0);
        CHECK(grid.MeshResource(7, 7) == RoofGrid::Resource{0x100, 0});
    }
}
