#pragma once

// Not in the C#. What the client shows, read from the running world between the steps of an inline server
// (SimulationBridge::RunInline) instead of being sent as State(). Derived values are worked out only for what is asked
// for: the panel for the tab that is open, the objects and buildable tiles for buy and build mode.
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Json.hpp"
#include "SimsSDL/Core/GameplayPanel.hpp"
#include "SimsSDL/UI/OriginalGameplayOverlay.hpp"

namespace SimsSimulation {
class SimulationServer;
}

namespace SimsSDL {

class DirectState {
public:
    // Made where it is used; keeps nothing of the server between calls.
    explicit DirectState(SimsSimulation::SimulationServer& server);

    // The members of State() that are single values, as State() names them. Cheap.
    struct Values {
        int House = 0, HomeHouse = 0, LotTransitInfo = 0, SelectedSim = 0, Speed = 0;
        bool Away = false, EmergencyLocked = false, Simless = false, BlockingDialog = false;
        std::string WallMode;
        friend bool operator==(const Values&, const Values&) = default;
        Base::Json ToJson() const;
    };
    Values ReadValues() const;
    // Changes whenever the dialogs to show do; empty without one.
    std::string DialogTokens() const;
    // {"dialogs": [...]}, as in State().
    Base::Json Dialogs();

    struct LotSim {
        int Id = 0;
        float X = 0, Y = 0;
        int Level = 1;
        std::string TooltipName;
        bool HideHover = false, Household = false;
    };
    // The people on the lot, in the panel's order.
    std::vector<LotSim> Sims() const;

    GameplayPanelState Panel(OriginalGameplayOverlay::Subpanel shown);

    // The roof members of State(); null without a lot.
    Base::Json Roof() const;
    // Changes whenever an object is added, removed, moved or changed in a way buy and build mode show.
    std::uint64_t ObjectsSignature() const;
    struct LotObject {
        int Id = 0, Level = 1, Direction = 0, MultiTileMasterId = 0, BuildModeType = 0, ResaleValue = 0;
        std::uint32_t Guid = 0;
        bool Movable = false, Sellable = false;
        std::string Name, CatalogName;
    };
    // Not the people.
    std::vector<LotObject> Objects() const;
    struct Grid {
        int Width = 0, Height = 0;
        std::vector<std::uint8_t> Level1, Level2;
    };
    Grid Buildable() const;

private:
    SimsSimulation::SimulationServer& server_;
};

}  // namespace SimsSDL
