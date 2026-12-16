#include "SimsEngine/Simulation/TutorialEvents.hpp"

#include <algorithm>

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"

namespace SimsEngine::Simulation {

XObject* TutorialEvents::EnsureController(SimulationWorld& world, bool tutorialDisabled) {
    if (tutorialDisabled || world.NeighborhoodData.at(1) >= 3 || world[SimulationGlobal::IsTutorialHouseNoYes] == 0 ||
        std::any_of(world.WalkOrder.begin(), world.WalkOrder.end(),
                    [](const XObject* item) { return item->TypeRecord && item->TypeRecord->Key == ControllerGuid; }))
        return nullptr;
    if (!world.ObjectFactory) return nullptr;
    XObject* controller = world.ObjectFactory(ControllerGuid);
    if (controller == nullptr) return nullptr;
    world.Add(controller);
    world.InitializeCreatedObject(controller);
    return controller;
}

bool TutorialEvents::PopupEventMatches(std::int16_t kind, bool liveMode, const std::optional<std::string>& popup) {
    switch (kind) {
        case 1: return liveMode;
        case 2: return popup == "motives";
        case 9: return popup == "rel";
        case 11: return popup == "job";
        case 13: return popup == "skill";
        case 14: return !popup;
        case 15: return popup == "per.ity";
        default: return false;
    }
}

bool TutorialEvents::Check(SimulationWorld& world, const TutorialUiState& ui) {
    world[SimulationGlobal::LastGZButtonID] = static_cast<std::int16_t>(ui.LastButtonImage.value_or(0));
    XObject* owner = world.TutorialOwner;
    if (owner == nullptr || !owner->TypeRecord) return false;
    const auto table = owner->TypeRecord->BehaviorScope;
    const auto* scope = dynamic_cast<const Content::BehaviorScope*>(table.get());
    if (scope == nullptr) return false;
    const std::int16_t query = scope->FindNamedTree("query wait event");
    const bool queryResult = query != 0 && TreeRunner::RunWithParameters(world, owner, table, query, 0, {});
    if (!queryResult) {
        Watched = -1;
        deliveredPopup_.reset();
        return false;
    }
    const std::int16_t kind = owner->Temporaries.at(0);
    const std::int16_t data = owner->Temporaries.at(1);
    bool matched = false;
    switch (kind) {
        case 4: matched = ui.LastButtonImage == data; break;
        case 5: {
            auto* person = ui.LastButtonPerson != 0 && world.Neighbors.ContainsKey(data)
                               ? dynamic_cast<XPerson*>(world.ObjectById(ui.LastButtonPerson))
                               : nullptr;
            matched = person != nullptr && (*person)[PersonData::NeighborId] == data;
            break;
        }
        case 6:
        case 7: {
            const int current = kind == 6 ? ui.Rotation : ui.Scrolls;
            if (Watched == -1) {
                Watched = current;
                return false;
            }
            matched = Watched != current;
            break;
        }
        case 8: matched = std::find(ui.SetButtons.begin(), ui.SetButtons.end(), data) != ui.SetButtons.end(); break;
        default:
            matched = PopupEventMatches(kind, ui.Live, ui.Popup) && deliveredPopup_ != DeliveredPopup{kind, ui.Popup};
            if (matched) deliveredPopup_ = DeliveredPopup{kind, ui.Popup};
            break;
    }
    if (!matched) return false;
    const std::int16_t deliver = scope->FindNamedTree("got wait event");
    if (deliver != 0) TreeRunner::RunWithParameters(world, owner, table, deliver, 0, {});
    Watched = -1;
    return true;
}

}  // namespace SimsEngine::Simulation
