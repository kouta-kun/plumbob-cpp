#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

struct TutorialUiState {
    bool Live = false;
    std::optional<std::string> Popup;
    std::optional<int> LastButtonImage;
    std::int16_t LastButtonPerson = 0;
    int Rotation = 0;
    int Scrolls = 0;
    std::vector<int> SetButtons;
};

class TutorialEvents {
public:
    static constexpr int ControllerGuid = static_cast<int>(0xC3249A1D);
    int Watched = -1;

    static XObject* EnsureController(SimulationWorld& world, bool tutorialDisabled = false);
    static bool PopupEventMatches(std::int16_t kind, bool liveMode, const std::optional<std::string>& popup);
    bool Check(SimulationWorld& world, const TutorialUiState& ui);

private:
    struct DeliveredPopup {
        std::int16_t Kind = 0;
        std::optional<std::string> Popup;
        friend bool operator==(const DeliveredPopup&, const DeliveredPopup&) = default;
    };
    std::optional<DeliveredPopup> deliveredPopup_;
};

}  // namespace SimsEngine::Simulation
