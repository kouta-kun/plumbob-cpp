#include "SimsSDL/Client/SimulationEngineSelection.hpp"

namespace SimsSDL {

AwayLotLocks::Locks AwayLotLocks::Compute(int house, std::optional<int> homeHouse, bool simlessBuildMode,
                                          std::optional<bool> awayFlag) {
    if (simlessBuildMode || house <= 0)
        return {false, awayFlag == false ? std::optional(false) : std::nullopt};

    if (awayFlag) {
        if (*awayFlag) return {true, !(house >= 40 && house <= 48)};
        return {false, false};
    }

    const bool inAwayRange = (house >= 21 && house <= 31) || (house >= 40 && house <= 49) ||
                             (house >= 50 && house <= 99);
    const bool isAwayVisit = homeHouse && house != *homeHouse && inAwayRange;
    return {isAwayVisit, isAwayVisit ? std::optional(!(house >= 40 && house <= 48)) : std::nullopt};
}

int AwayLotLocks::ReturnNeighborhoodMode(int currentHouse, std::optional<int> homeHouse, bool simlessBuildMode,
                                         std::optional<int> lastNeighborhoodMode) {
    const int fallback = lastNeighborhoodMode == 1 || lastNeighborhoodMode == 4 ? *lastNeighborhoodMode : 1;
    if (!simlessBuildMode && homeHouse && *homeHouse > 0 && *homeHouse != currentHouse)
        return *homeHouse >= 90 && *homeHouse <= 92 ? 7 : fallback;

    if (currentHouse >= 21 && currentHouse <= 30) return 2;
    if (currentHouse >= 40 && currentHouse <= 49) return 3;
    if (currentHouse >= 81 && currentHouse <= 89) return 5;
    if (currentHouse >= 90 && currentHouse <= 99) return 7;
    return fallback;
}

}  // namespace SimsSDL
