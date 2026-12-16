// LiveController.Neighborhood.cs: the neighborhood screen, and going between it and a house. A controller shows one of
// the two; to change, it sets Next and the program makes a new one. Moving in, evicting, bulldozing, rezoning,
// importing, credits, web pages and travel by a Sim are not ported.
#include <chrono>
#include <cstdio>
#include <filesystem>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "SimsSDL/LiveController.hpp"
#include "SimsSimulation/NeighborhoodExport.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/ProfileBootstrap.hpp"

namespace SimsSDL {

namespace {

// Client/NeighborhoodExport.cs without its cache: writes the map's manifest and art into a new session directory and
// returns it. Runs on its own thread.
std::string ExportNeighborhood(const std::string& game, const std::string& dataRoot, const std::string& profileId,
                               int neighborhood, int mode, std::uint8_t language) {
    SimsSimulation::ProfileBootstrap::ValidateProfileId(profileId);
    const auto profile = dataRoot + "/runtime/profiles/" + profileId;
    const auto session = dataRoot + "/runtime/sessions/neighborhood-" + Base::NewGuidN();
    std::filesystem::create_directories(session);
    try {
        SimsSimulation::Neighborhoods::SetCurrent(neighborhood);
        SimsSimulation::ProfileBootstrap::EnsureNeighborhoodImported(game, profile, neighborhood);
        if (!Base::FileExists(SimsSimulation::Neighborhoods::UserData(profile) + "/Neighborhood.iff"))
            throw Base::InvalidOperationException("Neighborhood " + std::to_string(neighborhood) +
                                                  " is not installed in this profile");
        SimsSimulation::NeighborhoodExport::Export(session, mode, profile, language, game);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove_all(session, ignored);
        throw;
    }
    return session;
}

// SimulationEngineSelection.ReturnNeighborhoodMode, without travel: the map a lot is on.
int NeighborhoodModeOfLot(int house) {
    if (house >= 21 && house <= 30) return 2;
    if (house >= 40 && house <= 49) return 3;
    if (house >= 81 && house <= 89) return 5;
    if (house >= 90 && house <= 99) return 7;
    return 1;
}

}  // namespace

void LiveController::LoadBaseNeighborhood(int mode) {
    if (neighborhoodExport_.valid()) return;
    neighborhoodExport_ = std::async(std::launch::async, ExportNeighborhood, options_.Game, options_.DataRoot,
                                     options_.Profile, options_.Neighborhood, mode,
                                     static_cast<std::uint8_t>(content_.Language().Code));
}

void LiveController::TickNeighborhood() {
    if (neighborhood_) {
        neighborhood_->SuppressTooltips = localDialog_ != nullptr;
        neighborhood_->UIScale = Scale();
    }
    if (!neighborhoodExport_.valid() ||
        neighborhoodExport_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    std::string session;
    try {
        session = neighborhoodExport_.get();
        auto overlay = std::make_unique<OriginalNeighborhoodOverlay>(content_, session + "/neighborhood.json", session,
                                                                     ui_.Font);
        // The overlay has read every image, so the files can go.
        std::filesystem::remove_all(session);
        ui_.ShowScreen(overlay.get());
        neighborhood_ = std::move(overlay);
        neighborhood_->UIScale = Scale();
    } catch (const std::exception& error) {
        std::error_code ignored;
        if (!session.empty()) std::filesystem::remove_all(session, ignored);
        std::fprintf(stderr, "Neighborhood: %s\n", error.what());
        // Without a map there is nothing to go on with.
        const bool first = !neighborhood_;
        if (first) failed_ = error.what();
        PresentLocalFeedback(ui_.Strings.MoveInErrorTitle(), error.what(), [this, first] { quitRequested_ = first; });
    }
}

// --- the map -----------------------------------------------------------------------------------------------------

void LiveController::HoverNeighborhood(Base::Vector2 point) {
    if (!neighborhood_) return;
    const CGSize canvas{canvas_.X, canvas_.Y};
    neighborhood_->QuickTips = ui_.QuickTips;
    if (localDialog_) {
        neighborhood_->UpdateBannerHover({-1000, -1000}, canvas, Scale());
        return;
    }
    neighborhood_->UpdateHover({point.X, point.Y}, canvas);
    neighborhood_->UpdateBannerHover({point.X, point.Y}, canvas, Scale());
}

void LiveController::ClickNeighborhood(Base::Vector2 point) {
    if (!neighborhood_ || next_ || neighborhoodExport_.valid()) return;
    const CGSize canvas{canvas_.X, canvas_.Y};
    if (const auto action = neighborhood_->BannerActionAt({point.X, point.Y}, canvas)) {
        if (neighborhood_->IsEnabled(*action)) ChooseBannerAction(*action);
        return;
    }
    if (const auto house = neighborhood_->HouseAt({point.X, point.Y}, canvas)) SelectNeighborhoodHouse(*house);
}

void LiveController::SelectNeighborhoodHouse(int house) {
    if (neighborhood_->IsVacantResidential(house)) {
        OfferVacantResidentialLot(house);
        return;
    }
    OpenNeighborhoodHouse(house);
}

void LiveController::OfferVacantResidentialLot(int house) {
    PresentLocalConfirmation(ui_.Strings.VacantLotTitle(),
                             "Would you like to select a family to move in, or edit this lot?", "Select Family",
                             "Edit Lot", ui_.Strings.CancelButton(), [this, house](std::uint8_t code) {
                                 if (code == 0) std::fprintf(stderr, "Moving a family in is not ported yet.\n");
                                 if (code == 1) OpenNeighborhoodHouse(house);
                             });
}

void LiveController::OpenNeighborhoodHouse(int house) {
    if (house == 7) renderer_.SetZoom(LotZoom::Far);
    next_ = options_;
    next_->House = house;
}

void LiveController::ChooseBannerAction(BannerAction action) {
    switch (action) {
        case BannerAction::ReturnHome: LoadBaseNeighborhood(1); break;
        case BannerAction::Downtown:
        case BannerAction::Vacation:
        case BannerAction::StudioTown:
        case BannerAction::MagicTown: LoadBaseNeighborhood(*BannerActions::MapMode(action)); break;
        case BannerAction::Quit: ConfirmQuit(); break;
        default: std::fprintf(stderr, "That button is not ported yet.\n"); break;
    }
}

void LiveController::ConfirmQuit() {
    PresentLocalConfirmation(ui_.Strings.QuitTitle(), ui_.Strings.QuitMessage(), ui_.Strings.YesButton(),
                             ui_.Strings.NoButton(), std::nullopt, [this](std::uint8_t code) {
                                 if (code == 0) quitRequested_ = true;
                             });
}

// --- leaving a house ---------------------------------------------------------------------------------------------

// The C# asks whether to save, from the options panel. Neither is ported, so the panel's options button asks this.
void LiveController::OfferReturnToNeighborhood() {
    const int speed = speed_;
    if (speed > 0) SendSpeed(0);
    PresentLocalConfirmation(
        "Neighborhood", "Return to the neighborhood without saving? Everything that happened in this house will be lost.",
        ui_.Strings.YesButton(), ui_.Strings.NoButton(), std::nullopt, [this, speed](std::uint8_t code) {
            if (code != 0) {
                if (speed > 0) SendSpeed(speed);
                return;
            }
            next_ = options_;
            next_->House = 0;
            next_->MapMode = NeighborhoodModeOfLot(options_.House);
        });
}

// --- dialogs of the client's own ---------------------------------------------------------------------------------

void LiveController::PresentLocal(GameDialog dialog, std::function<void(std::uint8_t)> response) {
    if (localDialog_) return;
    try {
        localDialog_ = std::make_unique<OriginalDialogOverlay>(
            std::move(dialog), ui_, std::string(),
            [this, response = std::move(response)](std::uint8_t code, const std::string&) {
                // The dialog is running this, so it is only destroyed with the next frame.
                ui_.Layers.Detach(*localDialog_);
                closedDialogs_.push_back(std::move(localDialog_));
                if (response) response(code);
            });
        ui_.Layers.Attach(UILayer::Dialog, *localDialog_);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Dialog: %s\n", error.what());
    }
}

void LiveController::PresentLocalFeedback(const std::string& title, const std::string& message,
                                          std::function<void()> dismissed) {
    PresentLocal(GameDialog::LocalFeedback("native-local", title, message, ui_.Strings.OkButton()),
                 [dismissed = std::move(dismissed)](std::uint8_t) {
                     if (dismissed) dismissed();
                 });
}

void LiveController::PresentLocalConfirmation(const std::string& title, const std::string& message,
                                              const std::string& yes, const std::string& no,
                                              std::optional<std::string> cancel,
                                              std::function<void(std::uint8_t)> response) {
    const std::uint8_t kind = cancel ? 2 : 1;
    PresentLocal(GameDialog::LocalPrompt("native-local", title, message, kind, yes, no, std::move(cancel)),
                 std::move(response));
}

}  // namespace SimsSDL
