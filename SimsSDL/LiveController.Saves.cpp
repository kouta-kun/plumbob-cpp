// Saving, loading and leaving a house: the parts of LiveController.cs, LiveController.Neighborhood.cs and
// LiveController.SimulationEvents.cs that do it. The server does the writing, all of it under the data root. Left out:
// the web page export after a save, loading a save whose custom content is gone, and resetting the tutorial.
#include <cstdio>

#include "SimsSDL/Client/SaveManager.hpp"
#include "SimsSDL/Client/SimulationEngineSelection.hpp"
#include "SimsSDL/LiveController.hpp"
#include "SimsSimulation/Neighborhoods.hpp"

namespace SimsSDL {

namespace {

std::string Text(const Base::Json& message, const char* name) {
    const auto* value = message.Find(name);
    return value && value->IsString() ? value->GetString() : std::string();
}

std::optional<bool> Flag(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    if (value && value->kind() == Base::Json::Kind::True) return true;
    if (value && value->kind() == Base::Json::Kind::False) return false;
    return std::nullopt;
}

std::optional<int> Whole(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    return value && value->IsNumber() ? value->TryInt32() : std::nullopt;
}

}  // namespace

// --- saving and loading ------------------------------------------------------------------------------------------

void LiveController::SaveGame() {
    if (OnMap() || localDialog_ || dialogOverlay_ || lotSaveDisabled_) return;

    DismissMenu();
    PresentLocalConfirmation(ui_.Strings.SaveHouseTitle(), ui_.Strings.SaveConfirmationMessage(),
                             ui_.Strings.YesButton(), ui_.Strings.NoButton(), std::nullopt,
                             [this](std::uint8_t code) {
                                 if (code == 0) SendSaveRequest();
                             });
}

void LiveController::SendSaveRequest(std::function<void(bool)> completion) {
    const auto id = bridge_.Send("save", Base::Json::Object({{"slot", "manual"}, {"lot", true}}));
    pendingSaves_[id] = std::move(completion);
}

void LiveController::LoadGame() {
    if (OnMap() || localDialog_ || dialogOverlay_) return;

    DismissMenu();
    PresentLocalConfirmation(ui_.Strings.LoadHouseTitle(), ui_.Strings.LoadConfirmationMessage(),
                             ui_.Strings.YesButton(), ui_.Strings.NoButton(), std::nullopt,
                             [this](std::uint8_t code) {
                                 if (code == 0)
                                     pendingLoads_.insert(
                                         bridge_.Send("load", Base::Json::Object({{"slot", "manual"}})));
                             });
}

void LiveController::SaveResponse(const Base::Json& message) {
    if (Text(message, "type") != "response") return;
    const auto id = Text(message, "id");
    const bool ok = Flag(message, "ok").value_or(false);

    if (const auto found = pendingSaves_.find(id); found != pendingSaves_.end()) {
        const auto completion = std::move(found->second);
        pendingSaves_.erase(found);
        if (!ok) PresentLocalFeedback(ui_.Strings.SaveHouseTitle(), ui_.Strings.SaveFailedMessage());
        if (completion) completion(ok);
    }

    if (pendingLoads_.erase(id)) {
        if (!ok)
            PresentLocalFeedback(ui_.Strings.LoadHouseTitle(), ui_.Strings.LoadFailedMessage());
        else
            answeredDialogs_.clear();  // the save may bring a dialog back
    }
}

// --- leaving a house ---------------------------------------------------------------------------------------------

void LiveController::UpdateAwayLotLocks(const Base::Json& state) {
    if (const auto value = Whole(state, "lotTransitInfo")) lotTransitInfo_ = *value;
    if (const auto value = Whole(state, "homeHouse"); value && *value > 0) homeHouse_ = *value;
    const auto away = Flag(state, "away");
    const int house = Whole(state, "house").value_or(options_.House);
    if (simless_ || !away || house <= 0) return;
    // The buy and build locks of a visited lot are not ported.
    if (const auto locks = AwayLotLocks::Compute(house, homeHouse_, simless_, away); locks.LotSaveDisabled)
        lotSaveDisabled_ = *locks.LotSaveDisabled;
}

int LiveController::NeighborhoodModeForCurrentLot() const {
    return AwayLotLocks::ReturnNeighborhoodMode(options_.House, homeHouse_, simless_, options_.MapMode);
}

void LiveController::ReturnToNeighborhood(bool saving, std::optional<int> mode) {
    if (OnMap()) return;
    const int targetMode = mode.value_or(NeighborhoodModeForCurrentLot());
    if (saving) {
        SendSaveRequest([this, targetMode](bool succeeded) {
            if (succeeded) ReturnToNeighborhood(false, targetMode);
        });
        return;
    }
    // The controller for the map closes this one's server, which saves nothing by itself.
    next_ = options_;
    next_->House = 0;
    next_->MapMode = targetMode;
    next_->LotSaveDisabled = false;
}

// The options panel's Neighborhood button (ChooseOption).
void LiveController::OfferReturnToNeighborhood() {
    if (OnMap() || localDialog_ || dialogOverlay_) return;
    if (lotSaveDisabled_ && simless_) return ReturnToNeighborhood(false);

    DismissMenu();
    // The options panel has paused the game already.
    const int speed = ui_.OptionsMode ? 0 : speed_;
    if (speed > 0) SendSpeed(0);
    const auto resume = [this, speed] {
        if (speed > 0) SendSpeed(speed);
    };
    if (lotSaveDisabled_) {
        const auto [title, message] =
            ui_.Strings.AwayLeaveWithoutSavingConfirmation(options_.House, lotTransitInfo_);
        PresentLocalConfirmation(title, message, ui_.Strings.YesButton(), ui_.Strings.NoButton(), std::nullopt,
                                 [this, resume](std::uint8_t code) {
                                     if (code != 0) return resume();
                                     ReturnToNeighborhood(false);
                                 });
        return;
    }
    PresentLocalConfirmation(ui_.Strings.SaveMenuTitle(), ui_.Strings.SaveConfirmationMessage(),
                             ui_.Strings.YesButton(), ui_.Strings.NoButton(), ui_.Strings.CancelButton(),
                             [this, resume](std::uint8_t code) {
                                 if (code > 1) return resume();
                                 ReturnToNeighborhood(code == 0);
                                 // Only matters if the save fails and the house stays.
                                 if (code == 0) resume();
                             });
}

void LiveController::ConfirmQuit() {
    if (failed_) {
        quitRequested_ = true;
        return;
    }
    if (localDialog_ || dialogOverlay_) return;

    if (!OnMap() && !creation_ && sceneRevision_ > 0 && !lotSaveDisabled_) {
        PresentLocalConfirmation(ui_.Strings.QuitSaveTitle(), ui_.Strings.SaveBeforeQuitMessage(),
                                 ui_.Strings.YesButton(), ui_.Strings.NoButton(), ui_.Strings.CancelButton(),
                                 [this](std::uint8_t code) {
                                     if (code == 0)
                                         SendSaveRequest([this](bool succeeded) {
                                             if (succeeded) quitRequested_ = true;
                                         });
                                     else if (code == 1)
                                         quitRequested_ = true;
                                 });
        return;
    }
    PresentLocalConfirmation(ui_.Strings.QuitTitle(), ui_.Strings.QuitMessage(), ui_.Strings.YesButton(),
                             ui_.Strings.NoButton(), std::nullopt, [this](std::uint8_t code) {
                                 if (code == 0) quitRequested_ = true;
                             });
}

// --- save slots --------------------------------------------------------------------------------------------------

void LiveController::SwitchToNeighborhood(int target) {
    if (target < 1 || target > SimsSimulation::Neighborhoods::Maximum || target == options_.Neighborhood) return;
    SaveManager::StoreActiveNeighborhood(options_.DataRoot, options_.Profile, target);
    next_ = options_;
    next_->Neighborhood = target;
    next_->House = 0;
    next_->MapMode = 1;
    next_->LotSaveDisabled = false;
}

}  // namespace SimsSDL
