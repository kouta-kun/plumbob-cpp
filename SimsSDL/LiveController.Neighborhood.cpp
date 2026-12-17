// LiveController.Neighborhood.cs: the neighborhood screen, and going between it and a house. A controller shows one of
// the two; to change, it sets Next and the program makes a new one. Leaving a house is in
// LiveController.Saves.cpp. Moving in, evicting, bulldozing, rezoning and importing are here (the C# does them as
// map edits that reload the map; moving in then opens the lot and asks the simulation to move the family in).
// The family picker is here too. Credits, web pages and travel by a Sim are not
// ported. The save screen is opened and answered here.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <limits>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "SimsSDL/Client/SaveManager.hpp"
#include "SimsSDL/LiveController.hpp"
#include "SimsSimulation/NeighborhoodEdits.hpp"
#include "SimsSimulation/NeighborhoodExport.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/ProfileBootstrap.hpp"

namespace SimsSDL {

namespace {

std::string Text(const Base::Json& message, const char* name) {
    const auto* value = message.Find(name);
    return value && value->IsString() ? value->GetString() : std::string();
}

std::optional<bool> Flag(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    if (!value) return std::nullopt;
    if (value->kind() == Base::Json::Kind::True) return true;
    if (value->kind() == Base::Json::Kind::False) return false;
    return std::nullopt;
}

// Client/NeighborhoodExport.cs without its cache: writes the map's manifest and art into a new session directory and
// returns it. Runs on its own thread.
std::string ExportNeighborhood(const std::string& game, const std::string& dataRoot, const std::string& profileId,
                               int neighborhood, int mode, std::uint8_t language, const std::string& edit) {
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
        // "evict:7;bulldoze:7" is two edits, one after the other.
        for (const auto& view : Base::Split(edit, ';')) {
            const std::string part(view);
            if (!part.empty()) SimsSimulation::NeighborhoodEdits::Apply(part, game, profile, language, mode);
        }
        SimsSimulation::NeighborhoodExport::Export(session, mode, profile, language, game);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove_all(session, ignored);
        throw;
    }
    return session;
}

}  // namespace

void LiveController::LoadBaseNeighborhood(int mode) {
    if (neighborhoodExport_.valid()) return;
    rezoneMode_ = evictMode_ = false;
    familyPlacement_.reset();
    neighborhoodExport_ = std::async(std::launch::async, ExportNeighborhood, options_.Game, options_.DataRoot,
                                     options_.Profile, options_.Neighborhood, mode,
                                     static_cast<std::uint8_t>(content_.Language().Code), std::string());
}

void LiveController::ReloadNeighborhood(const std::string& edit, int mode,
                                        std::optional<std::pair<std::string, std::string>> error,
                                        std::function<void()> completion) {
    if (neighborhoodExport_.valid()) return;
    editingNeighborhood_ = true;
    editError_ = std::move(error);
    editCompletion_ = std::move(completion);
    evictMode_ = false;
    neighborhoodExport_ = std::async(std::launch::async, ExportNeighborhood, options_.Game, options_.DataRoot,
                                     options_.Profile, options_.Neighborhood, mode,
                                     static_cast<std::uint8_t>(content_.Language().Code), edit);
}

void LiveController::TickNeighborhood() {
    if (neighborhood_) {
        neighborhood_->SuppressTooltips = localDialog_ != nullptr || saves_ != nullptr || picker_ != nullptr;
        neighborhood_->UIScale = Scale();
    }
    if (saves_) {
        saves_->UIScale = Scale();
        saves_->SuppressTooltips = localDialog_ != nullptr;
        if (const auto action = saves_->TakeAction()) HandleSavesOverlay(*action);
    }
    if (picker_) {
        picker_->SuppressTooltips = localDialog_ != nullptr;
        if (const auto action = picker_->TakeAction()) HandleFamilyPicker(*action);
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
        rezoneMode_ = evictMode_ = false;
        // Back from cancelling a new family that was to go in the bin.
        if (std::exchange(reopenPickerOnMap_, false)) OpenFamilyPicker(0, neighborhood_->Families());
        const bool edited = std::exchange(editingNeighborhood_, false);
        editError_.reset();
        if (auto completion = std::exchange(editCompletion_, nullptr); edited && completion) completion();
    } catch (const std::exception& error) {
        std::error_code ignored;
        if (!session.empty()) std::filesystem::remove_all(session, ignored);
        std::fprintf(stderr, "Neighborhood: %s\n", error.what());
        if (std::exchange(editingNeighborhood_, false)) {
            // An edit that failed: the map on screen stays.
            const auto shown = std::exchange(editError_, std::nullopt);
            editCompletion_ = nullptr;
            PresentLocalFeedback(shown ? shown->first : ui_.Strings.MoveInErrorTitle(),
                                 shown ? shown->second : ui_.Strings.EvictFailedMessage());
            return;
        }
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
    if (localDialog_ || saves_ || picker_) {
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
    if (!neighborhood_ || saves_ || picker_) return;
    if (rezoneMode_) {
        rezoneMode_ = false;
        neighborhood_->SetRezoneMode(false);
        BeginRezone(house);
        return;
    }
    if (evictMode_) {
        evictMode_ = false;
        neighborhood_->SetEvictMode(false);
        ConfirmEvict(house);
        return;
    }
    if (familyPlacement_) {
        if (!neighborhood_->IsVacantResidential(house)) return;
        const auto family = *familyPlacement_;
        familyPlacement_.reset();
        neighborhood_->SetMovingInFamily(std::nullopt);
        OfferLot(house, family);
        return;
    }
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
                                 if (code == 0 && neighborhood_) OpenFamilyPicker(house, neighborhood_->Families());
                                 if (code == 1) OpenNeighborhoodHouse(house);
                             });
}

void LiveController::BeginRezone(int house) {
    if (!neighborhood_ || !neighborhood_->HasLot(house)) return;
    const int mode = neighborhood_->Mode();
    const auto yes = ui_.Strings.YesButton(), no = ui_.Strings.NoButton();
    if (neighborhood_->IsOnVacation(house)) {
        PresentLocalFeedback(ui_.Strings.VacationEvictTitle(), ui_.Strings.VacationEvictMessage());
    } else if (const auto family = neighborhood_->Occupant(house)) {
        const auto message = OriginalUIStrings::Format(
            ui_.Strings.RezoneEvictMessage(), {family->Name, OriginalUIStrings::Simoleons(family->NetWorth)});
        PresentLocalConfirmation(ui_.Strings.RezoneEvictTitle(), message, yes, no, std::nullopt,
                                 [this, house, mode](std::uint8_t code) {
                                     if (code != 0) return;
                                     ReloadNeighborhood("evict:" + std::to_string(house), mode, std::nullopt,
                                                        [this, house] { BeginRezone(house); });
                                 });
    } else if (!neighborhood_->IsBulldozed(house)) {
        PresentLocalConfirmation(ui_.Strings.RezoneBulldozeTitle(), ui_.Strings.RezoneBulldozeMessage(), yes, no,
                                 std::nullopt, [this, house, mode](std::uint8_t code) {
                                     if (code != 0) return;
                                     ReloadNeighborhood("bulldoze:" + std::to_string(house), mode, std::nullopt,
                                                        [this, house] { BeginRezone(house); });
                                 });
    } else {
        const int zoning = neighborhood_->ZoningIndex(house);
        const auto message = OriginalUIStrings::Format(ui_.Strings.RezoneMessage(), {ui_.Strings.ZoningType(zoning)});
        PresentLocalConfirmation(ui_.Strings.RezoneTitle(), message, ui_.Strings.ZoningType(0),
                                 ui_.Strings.ZoningType(1), ui_.Strings.CancelButton(),
                                 [this, house, mode, zoning](std::uint8_t code) {
                                     if ((code != 0 && code != 1) || code == zoning) return;
                                     ReloadNeighborhood("rezone:" + std::to_string(house) + ":" +
                                                            std::to_string(code),
                                                        mode);
                                 });
    }
}

void LiveController::ConfirmEvict(int house) {
    const int mode = neighborhood_->Mode();
    if (neighborhood_->IsOnVacation(house)) {
        PresentLocalFeedback(ui_.Strings.VacationEvictTitle(), ui_.Strings.VacationEvictMessage());
        return;
    }
    const bool hasHouse = !neighborhood_->IsBulldozed(house);
    const auto family = neighborhood_->Occupant(house);
    if (!family) {
        if (hasHouse) {
            ConfirmBulldoze(house, mode, false);
            return;
        }
        PresentLocalFeedback(ui_.Strings.NothingToBulldozeTitle(), ui_.Strings.NothingToBulldozeMessage());
        return;
    }
    const auto message = OriginalUIStrings::Format(
        ui_.Strings.EvictMessage(), {family->Name, OriginalUIStrings::Simoleons(family->NetWorth)});
    PresentLocalConfirmation(ui_.Strings.EvictTitle(), message, ui_.Strings.YesButton(), ui_.Strings.NoButton(),
                             std::nullopt, [this, house, mode, hasHouse](std::uint8_t code) {
                                 if (code != 0) return;
                                 if (hasHouse)
                                     ConfirmBulldoze(house, mode, true);
                                 else
                                     ReloadNeighborhood("evict:" + std::to_string(house), mode);
                             });
}

void LiveController::ConfirmBulldoze(int house, int mode, bool evictFirst) {
    PresentLocalConfirmation(ui_.Strings.BulldozeTitle(), ui_.Strings.BulldozeMessage(), ui_.Strings.YesButton(),
                             ui_.Strings.NoButton(), std::nullopt,
                             [this, house, mode, evictFirst](std::uint8_t code) {
                                 const auto number = std::to_string(house);
                                 if (code == 0) {
                                     if (evictFirst)
                                         // Both edits in one reload.
                                         ReloadNeighborhood("evict:" + number + ";bulldoze:" + number, mode);
                                     else
                                         ReloadNeighborhood("bulldoze:" + number, mode);
                                 } else if (evictFirst) {
                                     // Declining the bulldozer still evicts.
                                     ReloadNeighborhood("evict:" + number, mode);
                                 }
                             });
}

void LiveController::OfferImport(int index) {
    if (!neighborhood_ || index < 0 || index >= static_cast<int>(neighborhood_->Imports().size())) return;
    const auto& family = neighborhood_->Imports()[index];
    // The first 32 UTF-16 units; a pair is not split.
    const auto truncate = [](const std::string& text) {
        std::size_t units = 0, end = 0;
        while (end < text.size()) {
            const auto lead = static_cast<unsigned char>(text[end]);
            const std::size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
            const std::size_t width = length == 4 ? 2 : 1;
            if (units + width > 32) break;
            units += width;
            end += length;
        }
        return text.substr(0, end);
    };
    std::string members;
    for (std::size_t i = 0; i < family.Members.size() && i < 8; i++)
        members += (i ? ", " : "") + truncate(family.Members[i]);
    const auto message = truncate(family.FamilyName) + (members.empty() ? std::string() : "\n" + members);
    const int mode = neighborhood_->Mode();
    PresentLocalConfirmation(ui_.Strings.ImportFamilyTitle(), message, ui_.Strings.YesButton(),
                             ui_.Strings.NoButton(), std::nullopt, [this, index, mode](std::uint8_t code) {
                                 if (code == 0)
                                     ReloadNeighborhood("import:" + std::to_string(index), mode,
                                                        std::make_pair(std::string("Error"),
                                                                       std::string("Couldn't import the family")));
                                 else
                                     OfferImport(index + 1);
                             });
}

// The family picker's "Move In" with a lot chosen (OfferLot in LiveController.HouseholdAndOutfits.cs).
void LiveController::OfferLot(int house, const OriginalNeighborhoodOverlay::Family& family) {
    const int price = neighborhood_->Price(house).value_or(std::numeric_limits<int>::max());
    const int requiredMagiCoins = house >= 90 && house <= 92 ? (house == 91 ? 150 : 100) : 0;
    if (family.Budget < price || family.MagiCoins.value_or(0) < requiredMagiCoins) {
        PresentLocalFeedback(ui_.Strings.SorryTitle(), ui_.Strings.CannotAffordMessage());
        return;
    }
    PresentLocalConfirmation(ui_.Strings.PurchaseHouseTitle(), ui_.Strings.PurchaseHouseMessage(),
                             ui_.Strings.YesButton(), ui_.Strings.NoButton(), std::nullopt,
                             [this, house, family](std::uint8_t code) {
                                 if (code != 0) return;
                                 OpenNeighborhoodHouse(house);
                                 if (next_) next_->MoveInFamily = family.Id;
                             });
}

// The family picker (OpenFamilyPicker, CloseFamilyPicker in LiveController.Neighborhood.cs, HandleFamilyPicker in
// LiveController.HouseholdAndOutfits.cs). `house` is 0 to pick a family before a lot. The list is copied.
void LiveController::OpenFamilyPicker(int house, const std::vector<OriginalNeighborhoodOverlay::Family>& families) {
    if (picker_) return;
    try {
        picker_ = std::make_unique<OriginalFamilyPickerOverlay>(house, families, content_, ui_.Strings,
                                                                neighborhood_ && neighborhood_->Mode() == 7,
                                                                ui_.QuickTips);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Family picker: %s\n", error.what());
        PresentLocalFeedback(ui_.Strings.MoveInErrorTitle(), error.what());
        return;
    }
    ui_.Layers.Attach(UILayer::Window, *picker_);
    if (neighborhood_) neighborhood_->UpdateBannerHover({-1000, -1000}, {canvas_.X, canvas_.Y}, Scale());
}

void LiveController::CloseFamilyPicker() {
    if (!picker_) return;
    ui_.Layers.Detach(*picker_);
    picker_.reset();
}

void LiveController::HandleFamilyPicker(const OriginalFamilyPickerOverlay::Action& action) {
    using Kind = OriginalFamilyPickerOverlay::ActionKind;
    if (!neighborhood_ || !picker_) return;
    const int house = picker_->House();
    switch (action.Kind) {
        case Kind::Cancel: CloseFamilyPicker(); break;

        case Kind::CreateFamily: {
            if (house == 0) {
                // The first lot that can host it; the family is left without a home when it is done.
                std::optional<int> host;
                for (int lot = 1; lot <= 99 && !host; lot++)
                    if (neighborhood_->IsVacantResidential(lot)) host = lot;
                for (int lot = 1; lot <= 10 && !host; lot++)
                    if (neighborhood_->HasLot(lot) && neighborhood_->ZoningIndex(lot) == 0) host = lot;
                for (int lot = 1; lot <= 10 && !host; lot++)
                    if (neighborhood_->HasLot(lot)) host = lot;
                for (int lot = 90; lot <= 92 && !host; lot++)
                    if (neighborhood_->HasLot(lot)) host = lot;
                if (!host && neighborhood_->HasLot(1)) host = 1;
                if (!host) {
                    PresentLocalFeedback(ui_.Strings.SorryTitle(), ui_.Strings.MoveInErrorMessage());
                    break;
                }
                CloseFamilyPicker();
                OpenNeighborhoodHouse(*host, true, true);
                break;
            }
            if (!neighborhood_->CanCreateHousehold(house)) {
                PresentLocalFeedback(ui_.Strings.SorryTitle(), ui_.Strings.CannotAffordMessage());
                break;
            }
            CloseFamilyPicker();
            OpenNeighborhoodHouse(house, true, false);
            break;
        }

        case Kind::Delete: {
            if (!action.Chosen) break;
            const auto family = *action.Chosen;
            const int mode = neighborhood_->Mode();
            const auto message = OriginalUIStrings::Format(
                ui_.Strings.PickFamily(7, "Are you sure you want to delete the \"%s\" family?"), {family.Name});
            PresentLocalConfirmation(ui_.Strings.PickFamily(6, "Delete Family?"), message, ui_.Strings.YesButton(),
                                     ui_.Strings.NoButton(), std::nullopt,
                                     [this, family, mode, house](std::uint8_t code) {
                                         if (code != 0) return;
                                         CloseFamilyPicker();
                                         ReloadNeighborhood("delete:" + std::to_string(family.Id), mode, std::nullopt,
                                                            [this, house] {
                                                                if (neighborhood_)
                                                                    OpenFamilyPicker(house, neighborhood_->Families());
                                                            });
                                     });
            break;
        }

        case Kind::MoveIn: {
            if (!action.Chosen) break;
            const auto family = *action.Chosen;
            if (house == 0) CloseFamilyPicker();
            MoveInChosenFamily(house, family);
            break;
        }
    }
}

void LiveController::MoveInChosenFamily(int house, const OriginalNeighborhoodOverlay::Family& family) {
    if (house == 0) {
        // Lots are then chosen on the map; the popups show what each costs this family.
        familyPlacement_ = family;
        if (neighborhood_) neighborhood_->SetMovingInFamily(family);
        std::fprintf(stderr, "Choose a lot for the %s family.\n", family.Name.c_str());
        return;
    }
    OfferLot(house, family);
}

// Sent when the house has loaded; the lot is empty and paused then.
void LiveController::MoveInResponse(const Base::Json& message) {
    if (pendingMoveIn_.empty() || Text(message, "type") != "response" || Text(message, "id") != pendingMoveIn_) return;
    pendingMoveIn_.clear();
    if (Flag(message, "ok").value_or(false)) {
        centreOnSelected_ = options_.AutoCenter;
        if (options_.Speed) bridge_.Send("speed", Base::Json::Object({{"value", *options_.Speed}}));
        return;
    }
    std::fprintf(stderr, "Move in: %s\n", Text(message, "error").c_str());
    PresentLocalFeedback(ui_.Strings.MoveInErrorTitle(), ui_.Strings.MoveInErrorMessage(),
                         [this] { ReturnToNeighborhood(false); });
}

// With createHousehold the lot opens empty on the family creation screen (CreateHousehold in the options); `unhoused`
// sends the family to the family bin and brings the picker back after cancelling.
void LiveController::OpenNeighborhoodHouse(int house, bool createHousehold, bool unhoused) {
    if (house == 7) renderer_.SetZoom(LotZoom::Far);
    next_ = options_;
    next_->MoveInFamily.reset();
    next_->House = house;
    next_->CreateHousehold = createHousehold;
    next_->HouseholdUnhoused = createHousehold && unhoused;
    next_->ReopenFamilyPicker = false;
    if (neighborhood_) {
        next_->MapMode = neighborhood_->Mode();
        // Community lots on the home map and the Magic Town lots above 92 are only visited.
        next_->LotSaveDisabled = neighborhood_->Mode() == 1 &&
                                 (neighborhood_->ZoningIndex(house) != 0 || (house >= 93 && house <= 99));
    }
}

void LiveController::ChooseBannerAction(BannerAction action) {
    switch (action) {
        case BannerAction::ReturnHome: LoadBaseNeighborhood(1); break;
        case BannerAction::Downtown:
        case BannerAction::Vacation:
        case BannerAction::StudioTown:
        case BannerAction::MagicTown: LoadBaseNeighborhood(*BannerActions::MapMode(action)); break;
        case BannerAction::Quit: ConfirmQuit(); break;
        case BannerAction::Neighborhoods: OpenSavesOverlay(); break;
        case BannerAction::Rezone:
            familyPlacement_.reset();
            neighborhood_->SetMovingInFamily(std::nullopt);
            rezoneMode_ = !rezoneMode_;
            if (rezoneMode_) {
                evictMode_ = false;
                neighborhood_->SetEvictMode(false);
            }
            neighborhood_->SetRezoneMode(rezoneMode_);
            break;
        case BannerAction::Bulldoze:
            familyPlacement_.reset();
            neighborhood_->SetMovingInFamily(std::nullopt);
            evictMode_ = !evictMode_;
            if (evictMode_) {
                rezoneMode_ = false;
                neighborhood_->SetRezoneMode(false);
            }
            neighborhood_->SetEvictMode(evictMode_);
            break;
        case BannerAction::ImportFamily: OfferImport(0); break;
        case BannerAction::SelectFamily:
            if (neighborhood_->Mode() != 1 && neighborhood_->Mode() != 7) break;
            familyPlacement_.reset();
            rezoneMode_ = evictMode_ = false;
            neighborhood_->SetRezoneMode(false);
            neighborhood_->SetEvictMode(false);
            neighborhood_->SetMovingInFamily(std::nullopt);
            OpenFamilyPicker(0, neighborhood_->Families());
            break;
        default: std::fprintf(stderr, "That button is not ported yet.\n"); break;
    }
}

// --- the save screen ---------------------------------------------------------------------------------------------

void LiveController::OpenSavesOverlay() {
    if (!OnMap() || saves_ || picker_) return;
    try {
        saves_ = std::make_unique<OriginalSavesOverlay>(content_, options_.Game, options_.DataRoot, options_.Profile,
                                                        options_.Neighborhood, ui_.QuickTips);
        saves_->UIScale = Scale();
        ui_.Layers.Attach(UILayer::Window, *saves_);
        if (neighborhood_) neighborhood_->UpdateBannerHover({-1000, -1000}, {canvas_.X, canvas_.Y}, Scale());
    } catch (const std::exception& error) {
        PresentLocalFeedback(ui_.Strings.MoveInErrorTitle(), error.what());
    }
}

void LiveController::CloseSavesOverlay() {
    if (!saves_) return;
    ui_.Layers.Detach(*saves_);
    saves_.reset();
}

void LiveController::HandleSavesOverlay(const OriginalSavesOverlay::Action& action) {
    using Kind = OriginalSavesOverlay::ActionKind;
    const std::string game = options_.Game, data = options_.DataRoot, profile = options_.Profile;
    const int current = options_.Neighborhood;
    const int target = action.Neighborhood;
    const auto language = static_cast<std::uint8_t>(content_.Language().Code);
    // Changes files, then shows the neighborhood the change names, or shows the error.
    const auto change = [this](const std::function<int()>& mutation) {
        try {
            const int focus = mutation();
            if (saves_) saves_->Refresh(options_.Neighborhood, focus);
        } catch (const std::exception& error) {
            PresentLocalFeedback(ui_.Strings.MoveInErrorTitle(), error.what());
        }
    };
    // For the neighborhood on screen: the next controller reads it anew.
    const auto reload = [this](const std::function<int()>& mutation) {
        CloseSavesOverlay();
        try {
            const int resolved = std::clamp(mutation(), 1, SimsSimulation::Neighborhoods::Maximum);
            SaveManager::StoreActiveNeighborhood(options_.DataRoot, options_.Profile, resolved);
            next_ = options_;
            next_->Neighborhood = resolved;
            next_->House = 0;
            next_->MapMode = 1;
            next_->LotSaveDisabled = false;
        } catch (const std::exception& error) {
            PresentLocalFeedback(ui_.Strings.MoveInErrorTitle(), error.what());
        }
    };

    switch (action.Kind) {
        case Kind::Close: CloseSavesOverlay(); break;

        case Kind::PlayNeighborhood:
            CloseSavesOverlay();
            SwitchToNeighborhood(target);
            break;

        case Kind::RequestCreateNeighborhood:
            PresentLocalConfirmation(
                "New Neighborhood", "How would you like your new neighborhood to start?", "With Sims", "Empty",
                ui_.Strings.CancelButton(), [=](std::uint8_t code) {
                    if (code > 1) return;
                    change([&] {
                        return SaveManager::CreateNeighborhood(game, data, profile, current, code == 0, {}, language)
                            .Number;
                    });
                });
            break;

        case Kind::DuplicateNeighborhood:
            change([&] {
                return SaveManager::DuplicateNeighborhood(game, data, profile, target, current, language).Number;
            });
            break;

        case Kind::RequestRenameNeighborhood:
            PresentLocalInput("Rename Neighborhood", "Enter a name for this neighborhood:", action.Name,
                              [=](const std::string& submitted) {
                                  change([&] {
                                      SaveManager::RenameNeighborhood(game, data, profile, target, submitted);
                                      return target;
                                  });
                              });
            break;

        case Kind::RequestResetNeighborhood:
            PresentLocalConfirmation(
                "Reset Neighborhood", "How would you like to reset \"" + action.Name + "\"?", "With Sims", "Empty",
                ui_.Strings.CancelButton(), [=](std::uint8_t code) {
                    if (code > 1) return;
                    const std::function<int()> mutation = [&] {
                        SaveManager::ResetNeighborhood(game, data, profile, target, code == 0, language);
                        return target;
                    };
                    if (target == current)
                        reload(mutation);
                    else
                        change(mutation);
                });
            break;

        case Kind::RequestDeleteNeighborhood:
            PresentLocalConfirmation(
                "Delete Neighborhood", "Delete \"" + action.Name + "\"?", ui_.Strings.YesButton(),
                ui_.Strings.NoButton(), std::nullopt, [=, this](std::uint8_t code) {
                    if (code != 0) return;
                    const std::function<int()> mutation = [&] {
                        return SaveManager::DeleteNeighborhood(game, data, profile, target, current);
                    };
                    if (target == current) return reload(mutation);
                    // The answer is the neighborhood that is current from now on.
                    change(mutation);
                });
            break;
    }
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

void LiveController::PresentLocalInput(const std::string& title, const std::string& message,
                                       const std::string& initialText,
                                       std::function<void(const std::string&)> submitted) {
    if (localDialog_) return;
    // The text is read before the dialog goes: the response is run while it still exists.
    PresentLocal(GameDialog::LocalPrompt("native-input", title, message, 3, ui_.Strings.OkButton(),
                                         ui_.Strings.CancelButton(), std::nullopt),
                 [this, submitted = std::move(submitted)](std::uint8_t code) {
                     if (code == 0 && !closedDialogs_.empty()) submitted(closedDialogs_.back()->EnteredText());
                 });
    if (localDialog_) localDialog_->SetText(initialText);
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
