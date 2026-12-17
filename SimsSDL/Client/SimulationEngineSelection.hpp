#pragma once

// Client/SimulationEngineSelection.cs, of which only AwayLotLocks is needed: the client runs the simulation itself.
#include <optional>

namespace SimsSDL {

struct AwayLotLocks {
    struct Locks {
        bool BuyBuildLocked = false;
        std::optional<bool> LotSaveDisabled;  // none: leave it as it is
    };
    static Locks Compute(int house, std::optional<int> homeHouse, bool simlessBuildMode, std::optional<bool> awayFlag);
    static int ReturnNeighborhoodMode(int currentHouse, std::optional<int> homeHouse, bool simlessBuildMode,
                                      std::optional<int> lastNeighborhoodMode);
};

}  // namespace SimsSDL
