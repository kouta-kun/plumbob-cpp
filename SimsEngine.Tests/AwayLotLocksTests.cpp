// Wave17UserFeedbackRegressionTests.cs: the lot lock case.
#include <doctest.h>

#ifdef SIMS_SDL_TESTS

#include "SimsSDL/Client/SimulationEngineSelection.hpp"

using SimsSDL::AwayLotLocks;

TEST_SUITE("Wave17UserFeedbackRegressionTests") {

TEST_CASE("AwayLotLocks_ReturnNeighborhoodMode_ReturnsHomeNeighborhoodUnlessSimlessOrMagicResident") {
    const auto mode = [](int house, std::optional<int> home, bool simless, int last) {
        return AwayLotLocks::ReturnNeighborhoodMode(house, home, simless, last);
    };
    CHECK(mode(96, 5, false, 1) == 1);
    CHECK(mode(96, 5, false, 4) == 4);
    CHECK(mode(21, 5, false, 1) == 1);
    CHECK(mode(40, 5, false, 1) == 1);
    CHECK(mode(81, 5, false, 1) == 1);

    CHECK(mode(96, 90, false, 7) == 7);
    CHECK(mode(21, 5, false, 7) == 1);

    CHECK(mode(21, std::nullopt, true, 2) == 2);
    CHECK(mode(40, std::nullopt, true, 3) == 3);
    CHECK(mode(81, std::nullopt, true, 5) == 5);
    CHECK(mode(96, std::nullopt, true, 7) == 7);
    CHECK(mode(96, 5, true, 7) == 7);
}

}

#endif
