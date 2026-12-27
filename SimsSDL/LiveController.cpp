#include "SimsSDL/LiveController.hpp"

#include "Base/Shortage.hpp"
#include "Base/MemMark.hpp"
#include "SimsSimulation/SimulationServer.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace SimsSDL {

namespace {

std::string Text(const Base::Json& message, const char* name) {
    const auto* value = message.Find(name);
    return value && value->IsString() ? value->GetString() : std::string();
}

std::optional<int> Whole(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    return value && value->IsNumber() ? value->TryInt32() : std::nullopt;
}

std::optional<float> Number(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    if (!value || !value->IsNumber()) return std::nullopt;
    const auto number = value->TryDouble();
    return number ? std::optional<float>(static_cast<float>(*number)) : std::nullopt;
}

std::optional<bool> Flag(const Base::Json& object, const char* name) {
    const auto* value = object.Find(name);
    if (value && value->kind() == Base::Json::Kind::True) return true;
    if (value && value->kind() == Base::Json::Kind::False) return false;
    return std::nullopt;
}

}  // namespace

LiveController::LiveController(LotRenderer& renderer, const LiveOptions& options)
    : renderer_(renderer),
      options_(options),
      bridge_(options.Workspace, options.DataRoot, options.Profile, options.Neighborhood),
      content_(options.Game),
      ui_(content_) {
    renderer_.LiveMode = true;
    bridge_.RunInline(options_.InlineBudget);
    // A click on pause while paused goes on at the last speed.
    ui_.SpeedChosen = [this](int speed) {
        if (!blockingDialog_) SendSpeed(speed == 0 && speed_ == 0 ? lastRunningSpeed_ : speed);
    };
    ui_.SimChosen = [this](int id) {
        if (!blockingDialog_) SelectSim(id, true);
    };
    ui_.RelationshipPopupOpened = [this](int neighbor) {
        bridge_.Send("relationshipPopup", Base::Json::Object({{"neighborID", neighbor}}));
    };
    ui_.CancelChosen = [this](const std::string& token) {
        if (blockingDialog_) return;
        DismissMenu();
        bridge_.Send("cancelAction", Base::Json::Object({{"objectID", selectedSim_}, {"token", token}}));
    };
    ui_.ControlChosen = [this](OriginalUniversalControl::Action action) {
        if (blockingDialog_) return;
        using Action = OriginalUniversalControl::Action;
        switch (action) {
            case Action::ZoomIn: Zoom(1); break;
            case Action::ZoomOut: Zoom(-1); break;
            case Action::CameraLeft: RotateCamera(-1); break;
            case Action::CameraRight: RotateCamera(1); break;
            case Action::WallsUp: SetWallMode("up"); break;
            case Action::WallsCutaway: SetWallMode("cutaway"); break;
            case Action::WallsDown: SetWallMode("down"); break;
            case Action::Story1: SelectStory(1); break;
            case Action::Story2: SelectStory(2); break;
            case Action::Roofs: ToggleRoofs(); break;
            case Action::Options:
                if (ui_.OptionsMode)
                    LeaveOptionsMode();
                else
                    EnterOptionsMode();
                break;
            case Action::Live:
                if (ui_.OptionsMode)
                    LeaveOptionsMode();
                else if (!simless_ && (ui_.BuyMode || ui_.BuildMode))
                    LeaveEditingMode();
                break;
            case Action::Buy:
                // A second press changes between the function and the room buttons.
                if (!ui_.BuyMode) {
                    BrowseBuyCatalog();
                } else {
                    CancelHeldEditSelection();
                    ui_.Buy().ToggleMode();
                    RequestCatalog(0);
                }
                break;
            case Action::Build:
                if (!ui_.BuildMode) BrowseBuildCatalog();
                break;
            default: break;  // help is not ported
        }
    };
    ui_.ModePanelPressed = [this](CGPoint point, CGSize canvas) { PressModePanel(point, canvas); };
    chosenSpeed_ = options_.Speed;
    lotSaveDisabled_ = options_.LotSaveDisabled;
    lightingFromCommandLine_ = renderer_.LightingEnabled;
    ui_.OptionsPanel().SetLotSaveDisabled(lotSaveDisabled_);
    LoadPlayOptions();
    // Household creation is for this controller only; what the options carry on to the next must not have it.
    if (options_.CreateHousehold) creationLot_ = options_.House;
    creationUnhoused_ = options_.HouseholdUnhoused;
    reopenPickerOnMap_ = options_.ReopenFamilyPicker;
    options_.CreateHousehold = options_.HouseholdUnhoused = options_.ReopenFamilyPicker = false;
    if (OnMap())
        LoadBaseNeighborhood(options_.MapMode);
    else
        bridge_.Start(options_.Game, options_.House);
}

// --- what the server sends ---------------------------------------------------------------------------------------

void LiveController::ApplyState(const Base::Json& state) {
    if (const auto value = Whole(state, "speed")) {
        speed_ = *value;
        if (speed_ > 0) lastRunningSpeed_ = speed_;
    }
    if (state.Find("roofsVisible")) {  // only a whole state, not the answer to one request
        auto& build = ui_.Build();
        build.SelectedRoofAuto = Whole(state, "roofAuto").value_or(0);
        build.SelectedRoofTrim = Whole(state, "roofTrim").value_or(static_cast<int>(SimsEngine::World::LotRoofPlan::DefaultTrim));
        build.SelectedRoofTrimColor = Whole(state, "roofTrimColor").value_or(0);
        SyncRoofSelection(state.Find("roofSelected"));
        build.SelectedRoofPitch = Number(state, "roofPitch").value_or(0.66f);
        const auto style = Whole(state, "roofStyleIndex") ? Whole(state, "roofStyleIndex") : Whole(state, "roofStyle");
        if (style && *style >= 0 && *style <= 65535) {
            ui_.RoofStyle = static_cast<std::uint16_t>(*style);
            if (build.Kind() == BuildCatalogPage::CatalogKind::Roof) build.Choose(ui_.RoofStyle);
        }
    }
    if (const auto value = Flag(state, "simless")) simless_ = *value;
    if (const auto value = Flag(state, "simlessBuildMode")) simless_ = *value;
    UpdateAwayLotLocks(state);
    if (const auto value = Text(state, "wallMode"); !value.empty()) wallMode_ = value;
    if (const auto* dialogs = state.Find("dialogs"); dialogs && dialogs->IsArray())
        blockingDialog_ = !dialogs->Items().empty() && Flag(dialogs->Items().front(), "blocking").value_or(false);
    ui_.IsModalDialogBlocking = blockingDialog_;

    if (const auto* sims = state.Find("sims"); sims && sims->IsArray()) {
        simIds_.clear();
        sims_.clear();
        for (const auto& entry : sims->Items()) {
            const auto id = Whole(entry, "id");
            if (!id) continue;
            if (Flag(entry, "household").value_or(false)) simIds_.push_back(*id);
            auto tooltipName = Text(entry, "tooltipName");
            if (tooltipName.empty()) tooltipName = Text(entry, "name");
            sims_[*id] = {Number(entry, "x").value_or(0), Number(entry, "y").value_or(0),
                          Whole(entry, "level").value_or(1), tooltipName, Flag(entry, "hideHover").value_or(false)};
        }
    }
    if (const auto value = Whole(state, "selectedSim")) selectedSim_ = *value;
    ApplyEditingState(state);
    if (creationLot_ && !creation_) ApplyHouseholdState(state);  // as above: not otherwise its business
    ReadDialog(state);
}

void LiveController::ReadDialog(const Base::Json& state) {
    const auto* dialogs = state.Find("dialogs");
    if (!dialogs || !dialogs->IsArray()) return;
    if (dialogs->Items().empty()) {
        CloseDialog();
        if (outfit_ || !pendingOutfitPreviewId_.empty()) CloseOutfitPicker();
        return;
    }
    // Kinds 6 and 9 ask for an outfit or a pet, on a panel of their own.
    if (const auto kind = Whole(dialogs->Items().front(), "kind"); kind == 6 || kind == 9) {
        CloseDialog();
        const auto token = Text(dialogs->Items().front(), "token");
        if (!answeredDialogs_.count(token) && !(outfit_ && outfit_->Token() == token) &&
            pendingOutfitChoicesToken_ != token)
            OpenOutfitPicker(token);
        return;
    }
    // The first blocking one, or else the first.
    const Base::Json* first = &dialogs->Items().front();
    for (const auto& entry : dialogs->Items()) {
        if (!Flag(entry, "blocking").value_or(false)) continue;
        first = &entry;
        break;
    }
    const auto token = Text(*first, "token");
    if (token == dialog_) return;
    CloseDialog();
    if (answeredDialogs_.count(token)) return;
    dialog_ = token;
    dialogKind_ = Whole(*first, "kind").value_or(0);
    std::fprintf(stderr, "dialog \"%s\": %s\n", Text(*first, "title").c_str(), Text(*first, "message").c_str());
    try {
        dialogOverlay_ = std::make_unique<OriginalDialogOverlay>(
            GameDialog::FromJson(*first), ui_, renderer_.SceneRoot(),
            [this](std::uint8_t code, const std::string& text) { Respond(code, text); });
        ui_.Layers.Attach(UILayer::Dialog, *dialogOverlay_);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Game dialog: %s\n(press Enter)\n", error.what());
    }
    if (options_.AnswerDialogs) AnswerDialog();
}

void LiveController::CloseDialog() {
    dialog_.clear();
    if (!dialogOverlay_) return;
    ui_.Layers.Detach(*dialogOverlay_);
    dialogOverlay_.reset();
}

// The dialog stays up until a state no longer has it.
void LiveController::Respond(int code, const std::string& text) {
    if (dialog_.empty() || !answeredDialogs_.insert(dialog_).second) return;
    bridge_.Send("dialogResponse", Base::Json::Object({{"token", dialog_}, {"code", code}, {"text", text}}));
    if (dialogOverlay_) dialogOverlay_->Submitting = true;
}

// The first button answers 0 in every kind of dialog. Kind 10 is the phone book, which wants a choice.
void LiveController::AnswerDialog() { Respond(0, dialogKind_ == 10 ? "-1" : ""); }

void LiveController::SimulationEvent(const Base::Json& message) {
    const auto type = Text(message, "type");
    if (type == "error") {
        failed_ = Text(message, "error");
        std::fprintf(stderr, "host error: %s\n", failed_->c_str());
        return;
    }
    if (type == "hello") {
        bridge_.Send("audio", Base::Json::Object({{"enabled", false}}));
        bridge_.Send("stream", Base::Json::Object({{"enabled", true}}));
        // Free will, the picture in picture and the voxel map, as the options say.
        ApplyPlayOptions();
        if (options_.MoveInFamily) {
            // The lot is empty and paused. The speed is set once the family is in.
            pendingMoveIn_ =
                bridge_.Send("moveInFamily", Base::Json::Object({{"family", *options_.MoveInFamily}}));
            options_.MoveInFamily.reset();
        } else if (options_.Speed && !creationLot_) {
            bridge_.Send("speed", Base::Json::Object({{"value", *options_.Speed}}));
        }
    }
    const auto ok = Flag(message, "ok");
    if (ok == false && dialogOverlay_) dialogOverlay_->Submitting = false;
    if (ok == false)
        std::fprintf(stderr, "%s failed: %s\n", Text(message, "operation").c_str(), Text(message, "error").c_str());
    // A dialog pauses the game.
    if (chosenSpeed_ && !ui_.BuyMode && !ui_.BuildMode && ok == true && Text(message, "operation") == "dialogResponse")
        bridge_.Send("speed", Base::Json::Object({{"value", *chosenSpeed_}}));

    for (const char* name : {"state", "result"})
        if (const auto* state = message.Find(name); state && state->IsObject()) ApplyState(*state);

    if (pendingMenu_ && type == "response" && Text(message, "id") == pendingMenu_->Id) MenuResponse(message);
    if (pie_ && pie_->SelectedSim != selectedSim_) DismissMenu();
    if (!pendingHeadId_.empty() && type == "response" && Text(message, "id") == pendingHeadId_) PieHeadResponse(message);

    // Each is asked only while it waits for something, so that its code can stay unloaded (ps2/overlay.hpp).
    if (ShowsCatalogPanel()) EditingResponse(message);
    if (!pendingMoveIn_.empty()) MoveInResponse(message);
    if (!pendingCreationId_.empty() || !pendingAppearanceCatalogId_.empty() || !pendingAppearancePreviewId_.empty())
        HouseholdResponse(message);
    if (!pendingOutfitChoicesId_.empty() || !pendingOutfitPreviewId_.empty()) OutfitResponse(message);
    SaveResponse(message);
    OptionsResponse(message);

    // The server writes the changed scene before it answers, so by now it has been loaded.
    if (const auto id = Text(message, "id"); !id.empty() && type == "response") {
        if (id == pendingViewId_) {
            pendingViewId_.clear();
            pending_ = {};
        }
        if (id == cutawayId_) cutawayId_.clear();
    }

    const auto scene = Text(message, "scene");
    if (scene.empty()) return;
    Base::MemMark("scene message received");
    const auto* number = message.Find("revision");
    const long long revision = number ? number->TryInt64().value_or(0) : 0;
    if (revision < sceneRevision_) return;
    try {
        // A cutaway only changes walls, so the surroundings can stay.
        if (!Base::Redo([&] { renderer_.LoadScene(scene, message.Find("cutawayBase") != nullptr); })) {
            renderer_.DropRebuildable();  // half loaded
            return;
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "scene %lld: %s\n", revision, error.what());
        return;
    }
    sceneRevision_ = revision;
    renderer_.SetSceneRevision(revision);
    if (revision > 0) bridge_.Send("sceneAck", Base::Json::Object({{"revision", revision}}));
}

// The images a state names are beside the scene, so nothing is shown before the first one is loaded.
void LiveController::UpdatePanel(const Base::Json& message) {
    if (!renderer_.Scene()) {
        if (const auto* state = message.Find("state"); state && state->Find("sims")) panelState_ = *state;
        return;
    }
    const Base::Json* found = nullptr;
    for (const char* name : {"state", "result"})
        if (const auto* state = message.Find(name); state && state->Find("sims") && state->Find("hours")) found = state;
    if (!found && panelState_) found = &*panelState_;
    if (!found) return;
    try {
        ui_.Gameplay().Update(GameplayPanelState::FromJson(*found), renderer_.SceneRoot());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Control panel: %s\n", error.what());
    }
    panelState_.reset();
}

bool LiveController::DropRebuildable() {
    auto* server = bridge_.Server();
    if (!server || sceneRevision_ == 0) return false;
    bridge_.TakeAnimation();
    renderer_.DropRebuildable();
    server->DropRebuildable();
    return true;
}

void LiveController::RebuildDropped() {
    auto* server = bridge_.Server();
    if (!server) return;
    server->RebuildScene();
    for (const auto& message : bridge_.Received()) {
        SimulationEvent(message);
        UpdatePanel(message);
    }
}

// --- what is read from an inline server ---------------------------------------------------------------------------

std::string LiveController::Clock() const {
    const auto* state = const_cast<LiveController*>(this)->ui_.Gameplay().State();
    if (!state) return "-";
    char text[16];
    std::snprintf(text, sizeof text, "%d:%02d", state->Hours, state->Minutes);
    return text;
}

std::string LiveController::TakeStepReport() {
    auto* server = bridge_.Server();
    if (!server) return {};
    const auto worst = std::exchange(server->Worst, {});
    const auto read = std::exchange(longestRead_, 0);
    char text[240];
    std::snprintf(text, sizeof text,
                  "worst: tick %.0f ms, request %.0f ms %s, export %.0f ms, animation %.0f ms, read %.0f ms",
                  worst.Tick * 1000, worst.Command * 1000, worst.SlowestCommand.c_str(), worst.Export * 1000,
                  worst.Animation * 1000, read * 1000);
    return text;
}

void LiveController::ReadDirect() {
    auto* server = bridge_.Server();
    if (!server) return;
    const auto began = std::chrono::steady_clock::now();
    DirectState direct(*server);
    const Uint64 now = SDL_GetTicks();

    // Only changes are applied: a request still waiting its turn must not be undone by the value before it.
    if (auto values = direct.ReadValues(); !direct_.Values || !(*direct_.Values == values)) {
        ApplyState(values.ToJson());
        blockingDialog_ = values.BlockingDialog;
        ui_.IsModalDialogBlocking = blockingDialog_;
        direct_.Values = std::move(values);
        direct_.PanelStale = true;
    }

    const auto sims = direct.Sims();
    simIds_.clear();
    sims_.clear();
    bool household = false;
    for (const auto& sim : sims) {
        if (sim.Household) simIds_.push_back(sim.Id);
        household = household || sim.Household;
        sims_[sim.Id] = {sim.X, sim.Y, sim.Level, sim.TooltipName, sim.HideHover};
    }
    // ApplyHouseholdState: the lot is up and nobody lives on it.
    if (creationLot_ && !creation_ && !household && direct_.Values->House == *creationLot_) {
        OpenHouseholdCreationOverlay(*creationLot_);
        PrewarmHouseholdAppearanceCatalog();
    }

    auto dialogs = direct.DialogTokens();
    // Read again while one is up with nothing to answer it by, as each state would have been.
    const bool retry = !dialogs.empty() && !dialogOverlay_ && !outfit_ && now - direct_.DialogAt >= 1000;
    if (dialogs != direct_.Dialogs || retry) {
        direct_.Dialogs = std::move(dialogs);
        direct_.DialogAt = now;
        ReadDialog(direct.Dialogs());
    }

    ReadDirectPanel(direct);
    ReadDirectEditing(direct);
    longestRead_ = std::max(longestRead_,
                            std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
}

void LiveController::ReadDirectPanel(DirectState& direct) {
    // The images the panel names are beside the scene.
    if (!renderer_.Scene()) return;
    const auto shown = ui_.Gameplay().CurrentSubpanel();
    const Uint64 now = SDL_GetTicks();
    const Uint64 interval = speed_ > 0 ? 250 : 1000;
    if (!direct_.PanelStale && direct_.Panel == shown && direct_.SelectedSim == selectedSim_ &&
        now - direct_.PanelAt < interval)
        return;
    direct_.PanelStale = false;
    direct_.Panel = shown;
    direct_.SelectedSim = selectedSim_;
    direct_.PanelAt = now;
    try {
        ui_.Gameplay().Update(direct.Panel(shown), renderer_.SceneRoot());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Control panel: %s\n", error.what());
    }
}

// Objects, buildable tiles and roofs: only buy and build mode (or a held object) look at them.
void LiveController::ReadDirectEditing(DirectState& direct) {
    const bool editing = ui_.BuyMode || ui_.BuildMode || selection_.Target().has_value();
    if (!editing) {
        direct_.Editing = false;
        return;
    }
    const bool entered = !direct_.Editing || direct_.Revision != sceneRevision_;
    const Uint64 now = SDL_GetTicks();
    if (!entered && now - direct_.EditingAt < 250) return;
    direct_.EditingAt = now;
    direct_.Editing = true;
    direct_.Revision = sceneRevision_;

    if (const auto signature = direct.ObjectsSignature(); entered || signature != direct_.Objects) {
        direct_.Objects = signature;
        editableObjects_.clear();
        objectNames_.clear();
        placedMeta_.clear();
        for (const auto& entry : direct.Objects()) {
            if (entry.Id == 0) continue;
            EditableLotObject object;
            object.Id = entry.Id;
            object.Guid = entry.Guid;
            object.Level = entry.Level;
            object.Direction = entry.Direction;
            object.Movable = entry.Movable;
            object.Sellable = entry.Sellable;
            if (entry.BuildModeType >= 1 && entry.BuildModeType <= 7) object.CatalogCategory = entry.BuildModeType + 7;
            object.MultiTileMasterID = entry.MultiTileMasterId;
            editableObjects_.push_back(object);
            objectNames_.emplace_back(entry.Id, entry.Name);
            placedMeta_[entry.Id] = {entry.BuildModeType, entry.ResaleValue, entry.CatalogName};
        }
        selection_.Reconcile(editableObjects_);
        SyncDisposePanel();
    }

    auto grid = direct.Buildable();
    auto level1 = BuildableArea::Create(grid.Width, grid.Height, std::move(grid.Level1));
    auto level2 = BuildableArea::Create(grid.Width, grid.Height, std::move(grid.Level2));
    if (level1) buildable_ = std::move(level1);
    if (level2) buildableLevel2_ = std::move(level2);
    renderer_.SetBuildableAreas(buildable_, buildableLevel2_);

    if (const auto roof = direct.Roof(); !roof.IsNull())
        if (auto text = roof.ToString(); entered || text != direct_.Roof) {
            direct_.Roof = std::move(text);
            ApplyState(roof);
        }
}

// --- requests ----------------------------------------------------------------------------------------------------

void LiveController::SendSpeed(int value) {
    if (simless_) return;
    if (value > 0) lastRunningSpeed_ = value;
    // The game stands still in buy and build mode; this is the speed to go back to.
    if (ui_.BuyMode || ui_.BuildMode || ui_.OptionsMode) {
        resumeSpeed_ = value;
        return;
    }
    speed_ = value;
    chosenSpeed_ = value;
    bridge_.Send("speed", Base::Json::Object({{"value", value}}));
}

void LiveController::SendView(const char* operation, Base::Json parameters) {
    pendingViewId_ = bridge_.Send(operation, std::move(parameters));
}

bool LiveController::RoofsVisible() const {
    const auto* scene = renderer_.Scene();
    return pending_.Roofs.value_or(scene && scene->RoofsVisible.value_or(false));
}

int LiveController::ViewLevel() const {
    const auto* scene = renderer_.Scene();
    return pending_.Level.value_or(scene ? scene->SelectedLevel() : 1);
}

void LiveController::SetWallMode(const std::string& mode) {
    pending_.WallMode = mode;
    pending_.Roofs = false;
    auto parameters = Base::Json::Object({{"mode", mode}, {"wallpaperTool", WallpaperToolActive()}});
    cutawayKey_.clear();
    if (mode == "cutaway" && pointer_) {
        if (const auto tile = CutawayTileAt(*pointer_)) {
            parameters.Set("x", tile->X);
            parameters.Set("y", tile->Y);
            parameters.Set("zoom", static_cast<int>(AssetZoom(renderer_.Zoom())));
        }
    }
    SendView("walls", std::move(parameters));
}

void LiveController::ToggleRoofs() {
    const bool visible = !RoofsVisible();
    pending_.Roofs = visible;
    auto parameters = Base::Json::Object({{"visible", visible}});
    if (visible) {
        pending_.WallMode = "up";
        const int stories = renderer_.Scene() ? renderer_.Scene()->Stories.value_or(2) : 2;
        if (stories > 1) {
            pending_.Level = stories;
            parameters.Set("level", stories);
        }
    }
    SendView("roofs", std::move(parameters));
}

// Walls down, cut away, up, and roofs, in that order.
void LiveController::StepWallView(int delta) {
    const auto mode = WallMode();
    const int current = RoofsVisible() ? 3 : mode == "down" ? 0 : mode == "cutaway" ? 1 : 2;
    const int next = std::clamp(current + delta, 0, 3);
    if (next == current) return;
    if (next == 3)
        ToggleRoofs();
    else
        SetWallMode(next == 0 ? "down" : next == 1 ? "cutaway" : "up");
}

void LiveController::SelectStory(int level, std::optional<bool> doorWindowTool) {
    const auto* scene = renderer_.Scene();
    // Basements and more than two stories are not ported.
    if (blockingDialog_ || !scene || level < 1 || level > scene->Stories.value_or(2)) return;
    // The roof tool keeps the roofs on view.
    const bool keepRoofs = RoofToolShowsRoofs();
    if (level == ViewLevel() && RoofsVisible() == keepRoofs && !doorWindowTool) return;
    CancelRoofStroke();
    if (keepRoofs) levelBeforeRoofTool_.reset();
    ClearFloorBrush();
    pending_.Level = level;
    pending_.Roofs = keepRoofs;
    auto parameters = Base::Json::Object({{"value", level}, {"roofs", keepRoofs}, {"wallpaperTool", WallpaperToolActive()}});
    if (doorWindowTool) parameters.Set("doorWindowTool", *doorWindowTool);
    SendView("level", std::move(parameters));
}

void LiveController::RotateCamera(int delta) {
    const auto* scene = renderer_.Scene();
    if (blockingDialog_ || !scene) return;
    const int current = pending_.Camera.value_or(static_cast<int>(scene->Camera()));
    const int next = ((current + delta) % 4 + 4) % 4;
    pending_.Camera = next;
    DismissMenu();
    SendView("cameraOrientation", Base::Json::Object({{"value", next}}));
}

void LiveController::SelectSim(int id, bool centre) {
    selectedSim_ = id;
    centreOnSelected_ = centre && options_.AutoCenter;
    bridge_.Send("selectSim", Base::Json::Object({{"objectID", id}}));
}

void LiveController::NextSim() {
    if (simIds_.empty()) return;
    const auto found = std::find(simIds_.begin(), simIds_.end(), selectedSim_);
    const auto next = found == simIds_.end() ? 0 : (found - simIds_.begin() + 1) % static_cast<long>(simIds_.size());
    SelectSim(simIds_[static_cast<std::size_t>(next)], true);
}

void LiveController::CentreOnSelectedSimIfPending() {
    if (!centreOnSelected_ || selectedSim_ == 0) return;
    const auto found = sims_.find(selectedSim_);
    if (found == sims_.end() || !renderer_.Scene() || !pendingViewId_.empty()) return;
    const auto& sim = found->second;
    if (sim.Level != ViewLevel()) {
        SelectStory(sim.Level);
        return;
    }
    const float lift = 8.0f * std::sqrt(6.0f) * Factor(renderer_.Zoom()) * Scale();
    if (!renderer_.CentreOn(sim.X, sim.Y, lift, canvas_)) return;
    centreOnSelected_ = false;
    if (RoofsVisible()) ToggleRoofs();
}

// For scripts: looks over the whole canvas, so it is slow.
std::optional<Base::Vector2> LiveController::PointOnSim(int id) {
    std::vector<Base::Vector2> hits;
    for (float y = 2; y < canvas_.Y; y += 4)
        for (float x = 2; x < canvas_.X; x += 4)
            if (renderer_.ObjectAt({x, y}, canvas_) == id) hits.push_back({x, y});
    if (hits.empty()) return std::nullopt;
    return hits[hits.size() / 2];
}

// The zoom and the interface's mode are simulation variables, and are saved with the house.
void LiveController::SyncSimulatorView() {
    if (sceneRevision_ == 0) return;
    if (const int zoom = static_cast<int>(AssetZoom(renderer_.Zoom())); zoom != simulatorZoom_) {
        bridge_.Send("zoom", Base::Json::Object({{"scale", zoom}}));
        simulatorZoom_ = zoom;
    }
    const std::string mode = ui_.BuyMode ? "buy" : ui_.BuildMode ? "build" : "live";
    if (mode != simulatorMode_) {
        bridge_.Send("mode", Base::Json::Object({{"mode", mode}}));
        simulatorMode_ = mode;
    }
}

// Cuts the walls away around the room the pointer is over.
void LiveController::UpdateCutaway() {
    if (WallMode() != "cutaway") {
        cutawayKey_.clear();
        cutawayId_.clear();
        return;
    }
    const bool wallpaperTool = WallpaperToolActive();
    if (rightOrigin_ || renderer_.IsZoomInterpolating() || !pendingViewId_.empty() ||
        (wallpaperTool && (!pointer_ || OverPanelControls(*pointer_) || wallpaperStroke_)))
        return;
    const Uint64 now = SDL_GetTicks();
    if (!cutawayId_.empty() && now - cutawaySent_ < 250) return;

    std::optional<GroundTile> tile;
    if (pointer_ && !blockingDialog_) tile = CutawayTileAt(*pointer_);
    const int zoom = static_cast<int>(AssetZoom(renderer_.Zoom()));
    const auto key = tile ? std::to_string(ViewLevel()) + ":" + std::to_string(zoom) + ":" + std::to_string(tile->X) +
                                ":" + std::to_string(tile->Y) + ":" + (wallpaperTool ? "1" : "0")
                          : std::string();
    if (key == cutawayKey_ || now - cutawaySent_ < 16) return;
    cutawayKey_ = key;
    cutawaySent_ = now;
    auto parameters = Base::Json::Object({{"x", tile ? tile->X : -1}, {"y", tile ? tile->Y : -1}});
    if (tile) parameters.Set("zoom", zoom);
    if (wallpaperTool) parameters.Set("wallpaperTool", true);
    cutawayId_ = bridge_.Send("cutaway", std::move(parameters));
}

// --- input -------------------------------------------------------------------------------------------------------

bool LiveController::HandleKeyDown(SDL_Keycode key, bool shift) {
    if (creation_ && !localDialog_ && !dialogOverlay_) return HouseholdCreationKey(key, shift);
    if (ui_.Layers.KeyDown(key, shift)) return true;
    // The map takes no keys, and a dialog of the client's own takes them all.
    if (OnMap() || localDialog_) return true;
    if (key >= SDLK_KP_1 && key <= SDLK_KP_3) key = SDLK_1 + (key - SDLK_KP_1);
    if (key == SDLK_KP_0) key = SDLK_0;
    switch (key) {
        case SDLK_GRAVE:
        case SDLK_TILDE:
        case SDLK_0: SendSpeed(0); return true;
        case SDLK_P: SendSpeed(speed_ == 0 ? lastRunningSpeed_ : 0); return true;
        case SDLK_1: SendSpeed(1); return true;
        case SDLK_2: SendSpeed(3); return true;
        case SDLK_3: SendSpeed(10); return true;
        case SDLK_SPACE:
        case SDLK_TAB: NextSim(); return true;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (!dialog_.empty() && !dialogOverlay_)
                AnswerDialog();
            else if (selectedSim_ != 0)
                centreOnSelected_ = true;
            return true;
        case SDLK_W:
            SetWallMode(WallMode() == "up" ? "down" : "up");
            return true;
        case SDLK_PAGEUP: SelectStory(ViewLevel() + 1); return true;
        case SDLK_PAGEDOWN: SelectStory(ViewLevel() - 1); return true;
        case SDLK_HOME: StepWallView(1); return true;
        case SDLK_END: StepWallView(-1); return true;
        case SDLK_S: SaveGame(); return true;
        case SDLK_L: LoadGame(); return true;
        case SDLK_B: BrowseBuyCatalog(); return true;
        case SDLK_F1: ui_.ControlChosen(OriginalUniversalControl::Action::Live); return true;
        case SDLK_F2: ui_.ControlChosen(OriginalUniversalControl::Action::Buy); return true;
        case SDLK_F3: ui_.ControlChosen(OriginalUniversalControl::Action::Build); return true;
        case SDLK_DELETE:
        case SDLK_BACKSPACE:
            if (RoofPieceSelected()) {
                EditSelectedRoof("delete", true);
                return true;
            }
            DeleteOrCancelHeldObject();
            return true;
        case SDLK_F: BrowseBuildCatalog(); return true;
        case SDLK_R: RotateHeld(1); return true;
        case SDLK_ESCAPE:
            if (RoofPieceSelected()) {
                ClearRoofSelection();
                return true;
            }
            return CancelHeldEditSelection();
        // With an object held these turn it, not the camera.
        case SDLK_COMMA:
        case SDLK_LESS:
            if (TryTurnRoof(-1)) return true;
            if (ObjectEditing() && selection_.Target()) RotateHeld(-1);
            else RotateCamera(-1);
            return true;
        case SDLK_PERIOD:
        case SDLK_GREATER:
            if (TryTurnRoof(1)) return true;
            if (ObjectEditing() && selection_.Target()) RotateHeld(1);
            else RotateCamera(1);
            return true;
        case SDLK_LEFTBRACKET: RotateCamera(-1); return true;
        case SDLK_RIGHTBRACKET: RotateCamera(1); return true;
        case SDLK_LEFT:
            if (shift) RotateCamera(-1);
            return shift;
        case SDLK_RIGHT:
            if (shift) RotateCamera(1);
            return shift;
        case SDLK_EQUALS:
        case SDLK_PLUS:
        case SDLK_KP_PLUS: Zoom(1); return true;
        case SDLK_MINUS:
        case SDLK_KP_MINUS: Zoom(-1); return true;
        default: return false;
    }
}

void LiveController::Zoom(int steps) {
    DismissMenu();
    renderer_.SetZoom(Stepped(renderer_.Zoom(), steps), false);
}

void LiveController::Pan(Base::Vector2 delta) {
    if (!blockingDialog_) renderer_.SetPan(renderer_.Pan() + delta);
}

void LiveController::Hover(Base::Vector2 point) {
    pointer_ = point;
    if (creation_ && !localDialog_ && !dialogOverlay_) {
        creation_->Hover({point.X, point.Y}, {canvas_.X, canvas_.Y}, ui_.QuickTips, Scale());
        return;
    }
    ui_.Layers.Hover({point.X, point.Y});
    if (OnMap()) return HoverNeighborhood(point);
    if (outfit_) {
        const UIFrame frame = MenuFrame();
        ui_.Gameplay().ClearInventoryHover();
        const auto tip = outfit_->Tooltip(frame.Logical());
        ui_.Gameplay().SetHoveredPeopleTip(tip ? std::optional(OriginalGameplayOverlay::TipAnchor{tip->first, tip->second})
                                               : std::nullopt);
        return;
    }
    HoverPanel(point);
}

void LiveController::Leave() {
    pointer_.reset();
    ui_.Layers.Leave();
    ui_.HoveredUniversalControl.reset();
    ui_.Buy().Hover(std::nullopt);
    ui_.OptionsPanel().ClearHover();
    ui_.CatalogPopup().Hover(std::nullopt, ui_.CurrentUptime());
    if (OnMap()) HoverNeighborhood({-1000, -1000});
    ui_.Gameplay().SetPanelTip(std::nullopt);
    ui_.Gameplay().SetHoveredNeed(std::nullopt);
    ui_.Gameplay().ClearInventoryHover();
}

std::vector<std::pair<std::string, CGRect>> LiveController::ScriptControls() {
    if (creation_) return creation_->Controls({canvas_.X, canvas_.Y}, Scale());
    if (outfit_) {
        auto controls = outfit_->Controls(MenuFrame().Logical());
        for (auto& [label, rect] : controls)
            rect = {rect.X * Scale(), rect.Y * Scale(), rect.Width * Scale(), rect.Height * Scale()};
        return controls;
    }
    if (OnMap()) {
        if (saves_) return saves_->Controls({canvas_.X, canvas_.Y});
        if (picker_) return picker_->Controls({canvas_.X, canvas_.Y});
        if (!neighborhood_) return {};
        const CGSize canvas{canvas_.X, canvas_.Y};
        auto controls = neighborhood_->BannerControls(canvas);
        for (auto& control : neighborhood_->Controls(canvas)) controls.push_back(std::move(control));
        return controls;
    }
    auto& gameplay = ui_.Gameplay();
    const CGSize canvas = MenuFrame().Logical();
    auto controls = ui_.BuyMode       ? ui_.Buy().Controls(canvas)
                    : ui_.BuildMode   ? ui_.Build().Controls(canvas)
                    : ui_.OptionsMode ? ui_.OptionsPanel().Controls(canvas)
                                      : gameplay.Controls(canvas, ui_.PanelMinimized);
    if (ui_.ShowsDisposePanel()) {
        std::erase_if(controls, [](const auto& control) { return control.second.X >= 220; });
        controls.emplace_back("Dispose Object", LiveUI::DisposePanelRect(canvas));
    }
    for (std::size_t i = 0; i < OriginalUniversalControl::All.size(); i++)
        controls.emplace_back(OriginalUniversalControl::All[i].Label, gameplay.ControlRect(i, canvas));
    controls.emplace_back("Budget", OriginalGameplayOverlay::FundsRect.OffsetBy(0, canvas.Height - 150));
    const double scale = Scale();
    for (auto& [label, rect] : controls)
        rect = {rect.X * scale, rect.Y * scale, rect.Width * scale, rect.Height * scale};
    return controls;
}

// The part of the C#'s Hover that is about the control panel and its tooltips.
void LiveController::HoverPanel(Base::Vector2 point) {
    auto& gameplay = ui_.Gameplay();
    const UIFrame frame = MenuFrame();
    const CGSize canvas = frame.Logical();
    const CGPoint local = frame.Local({point.X, point.Y});
    ui_.HoveredUniversalControl.reset();
    if (dialogOverlay_ && (blockingDialog_ || (!pie_ && dialogOverlay_->Covers(frame, {point.X, point.Y})))) {
        ui_.HoveredSpeedControl.reset();
        gameplay.ClearInventoryHover();
        if (ShowsCatalogPanel()) HoverCatalog(local, canvas, true);
        return;
    }

    const bool suppress = dialogOverlay_ || pie_;
    const bool modes = ui_.BuyMode || ui_.BuildMode || ui_.OptionsMode || ui_.CameraVisible;
    const bool hidden = suppress || modes || ui_.PanelMinimized;
    const double top = canvas.Height - 150;
    if (suppress || modes || ui_.PanelMinimized)
        gameplay.SetHoveredPerson(std::nullopt);
    else
        gameplay.UpdatePersonHover(local, canvas);
    const CGPoint panel{local.X, local.Y - top};
    gameplay.HoveredPanelPoint = hidden ? std::nullopt : std::optional(panel);

    std::optional<std::pair<int, CGRect>> panelTip;
    if (!suppress) {
        for (std::size_t i = 0; i < OriginalUniversalControl::All.size(); i++) {
            const CGRect rect = gameplay.ControlRect(i, canvas);
            if (!rect.Contains(local)) continue;
            const auto& control = OriginalUniversalControl::All[i];
            if (control.Kind != OriginalUniversalControl::Action::Live || !ui_.LiveModeLocked) {
                ui_.HoveredUniversalControl = control.Kind;
                panelTip = {control.TooltipIndex(), rect};
            }
            break;
        }
        const auto speed = modes ? std::nullopt
                                 : OriginalSpeedControl::Hit({point.X, point.Y}, {canvas_.X, canvas_.Y}, Scale());
        const auto* state = gameplay.State();
        if (panelTip) {
        } else if (speed) {
            for (const auto& control : OriginalSpeedControl::All)
                if (control.Speed == *speed)
                    panelTip = {control.TooltipIndex(),
                                {control.Position.X,
                                 control.Position.Y + canvas.Height - OriginalSpeedControl::PanelHeight,
                                 control.Size.Width, control.Size.Height}};
        } else if (state && state->FamilyFriends &&
                   gameplay.FamilyFriendsRect(*state->FamilyFriends).OffsetBy(0, top).Contains(local)) {
            panelTip = {20, gameplay.FamilyFriendsRect(*state->FamilyFriends).OffsetBy(0, top)};
        } else if (state && state->Budget && OriginalGameplayOverlay::FundsRect.OffsetBy(0, top).Contains(local)) {
            panelTip = {14, OriginalGameplayOverlay::FundsRect.OffsetBy(0, top)};
        }
    }
    gameplay.SetPanelTip(panelTip);
    gameplay.SetHoveredNeed(hidden ? std::nullopt : gameplay.NeedIndexAtPanelPoint(panel, canvas));
    auto peopleTip = suppress || modes ? std::nullopt : gameplay.PeopleTooltip(local, canvas, ui_.PanelMinimized);
    // The name of the Sim under the pointer on the lot.
    if (!suppress && !modes && !peopleTip && (ui_.PanelMinimized || local.Y < top) &&
        !ui_.Layers.Covers({point.X, point.Y})) {
        if (const auto target = renderer_.ObjectAt(point, canvas_)) {
            const auto found = sims_.find(*target);
            if (found != sims_.end() && !found->second.HideHover && !found->second.TooltipName.empty())
                peopleTip = OriginalGameplayOverlay::TipAnchor{found->second.TooltipName,
                                                               {local.X + 17, local.Y - 4, 0, 0}};
        }
    }
    gameplay.SetHoveredPeopleTip(std::move(peopleTip));
    if (ShowsCatalogPanel()) HoverCatalog(local, canvas, suppress);
    gameplay.HoverInventory(suppress || ui_.PanelMinimized ? CGPoint{-1000, -1000} : local, canvas);
}

void LiveController::Press(Base::Vector2 point) {
    ui_.Gameplay().DismissTooltips();
    if (creation_ && !localDialog_ && !dialogOverlay_) return ClickHouseholdCreation(point);
    if (OnMap() && !localDialog_ && !saves_ && !picker_) return ClickNeighborhood(point);
    if (ui_.Layers.Press({point.X, point.Y}) || localDialog_) return;
    if (ui_.BuyMode || ui_.BuildMode)
        EditingPress(point);
    else
        RequestMenu(point);
}

void LiveController::Drag(Base::Vector2 point) {
    pointer_ = point;
    ui_.Layers.Drag({point.X, point.Y});
    EditingDrag(point);
}

void LiveController::Release(Base::Vector2 point) {
    ui_.Layers.Release({point.X, point.Y});
    if (ShowsCatalogPanel() || placementAnchor_) EditingRelease(point);  // only editing holds anything
}

bool LiveController::Wheel(Base::Vector2 point, int steps) {
    return ui_.Layers.Wheel({point.X, point.Y}, steps) || OnMap() || localDialog_;
}

// The right button selects a Sim, scrolls when dragged, or centres on the tile clicked.
void LiveController::RightDown(Base::Vector2 point) {
    ui_.Gameplay().DismissTooltips();
    // On the panel it puts back what is held.
    if ((ui_.BuyMode || ui_.BuildMode) && !blockingDialog_ && OverPanelControls(point)) CancelHeldEditSelection();
    if (ui_.Layers.RightPress({point.X, point.Y}) || blockingDialog_ || OnMap() || localDialog_) return;
    rightOrigin_ = point;
    rightCurrent_ = point;
    rightScrolling_ = false;
    rightSelectedSim_ = false;
    const auto target = renderer_.ObjectAt(point, canvas_);
    if (!ui_.BuyMode && !ui_.BuildMode && target && std::find(simIds_.begin(), simIds_.end(), *target) != simIds_.end()) {
        if (*target != selectedSim_) SelectSim(*target, true);
        rightSelectedSim_ = true;
    }
}

void LiveController::RightMove(Base::Vector2 point) {
    if (!rightOrigin_) return;
    rightCurrent_ = point;
    if (!rightScrolling_ && (std::abs(point.X - rightOrigin_->X) > 8.0f * Scale() ||
                             std::abs(point.Y - rightOrigin_->Y) > 8.0f * Scale()))
        rightScrolling_ = true;
}

void LiveController::RightUp(Base::Vector2 point) {
    if (rightOrigin_ && !rightScrolling_ && !rightSelectedSim_ && !blockingDialog_ &&
        !((ui_.BuyMode || ui_.BuildMode) && CancelHeldEditSelection())) {
        if (const auto tile = renderer_.GroundTileAt(point, canvas_))
            renderer_.CentreGroundTile(tile->X, tile->Y, canvas_);
    }
    rightOrigin_.reset();
    rightScrolling_ = false;
    rightSelectedSim_ = false;
}

void LiveController::Tick(Base::Vector2 canvas) {
    canvas_ = canvas;
    closedDialogs_.clear();
    if (OnMap()) return TickNeighborhood();
    closedPies_.clear();
    if (creation_) SyncFamilyPortraits();  // its code may be unloaded otherwise (ps2/overlay.hpp)
    if (pie_) pie_->TickDeadzoneRotation();
    RequestPieHead();
    for (const auto& message : bridge_.Poll()) {
        SimulationEvent(message);
        UpdatePanel(message);
        // An answered request may have changed anything shown.
        if (options_.InlineBudget > 0 && message.Find("id")) direct_.PanelStale = true;
    }
    if (options_.InlineBudget > 0) ReadDirect();
    ui_.WallMode = wallMode_;
    ui_.RoofsVisible = RoofsVisible();
    ui_.ViewLevel = ViewLevel();
    ui_.TooltipsHidden = pie_ || dialogOverlay_;
    if (auto frame = bridge_.TakeAnimation()) renderer_.QueueAnimation(std::move(*frame));
    CentreOnSelectedSimIfPending();
    UpdateCutaway();
    // Not under the family creation screen, which covers the lot: the catalog and the build grid (3 MB in one piece on a
    // whole lot) would be there for nothing, and the PS2 has no room for them beside the screen.
    if (simless_ && !creationLot_) EnsureSimlessEditingMode();
    if (ui_.BuyMode || ui_.BuildMode || placementAnchor_) {
        UpdateEditing();
    } else {
        // What it would come to with nothing being edited, without its code (ps2/overlay.hpp).
        ui_.CatalogSelected.reset();
        renderer_.ShowsPlacement = renderer_.ShowsGhost = renderer_.ShowsBuildCursor = false;
        builtPreviewFor_.reset();
    }
    SyncSimulatorView();

    const Uint64 now = SDL_GetTicks();
    const float seconds = std::min<Uint64>(now - lastTick_, 100) / 1000.0f;
    lastTick_ = now;

    // Dragging with the right button scrolls, faster the further it is dragged.
    if (rightScrolling_ && rightOrigin_) {
        edgeRegion_.reset();
        Pan((*rightOrigin_ - rightCurrent_) * (5.0f * seconds));
        return;
    }

    // The pointer at an edge of the lot scrolls; the lot ends where the control panel starts.
    const float bottom = canvas.Y - static_cast<float>(ui_.Layers.BottomInset()) * Scale();
    if (!options_.EdgeScroll || !pointer_ || blockingDialog_ || pointer_->Y >= bottom ||
        ui_.Layers.Covers({pointer_->X, pointer_->Y})) {
        edgeRegion_.reset();
        return;
    }
    const float margin = 32.0f * Scale();
    const int x = pointer_->X < margin ? -1 : pointer_->X >= canvas.X - margin ? 1 : 0;
    const int y = pointer_->Y < margin ? -1 : pointer_->Y >= bottom - margin ? 1 : 0;
    if (x == 0 && y == 0) {
        edgeRegion_.reset();
        return;
    }
    if (edgeRegion_ != x * 3 + y) {
        edgeRegion_ = x * 3 + y;
        edgeStart_ = now;
    }
    constexpr float Speed = 562.5f;
    Base::Vector2 velocity{-x * Speed * (y == 0 ? 1.0f : 2.0f), -y * Speed};
    velocity = velocity * std::min(1.0f, static_cast<float>(now - edgeStart_) / 1500.0f);
    const float length = std::hypot(velocity.X, velocity.Y);
    if (length > Speed) velocity = velocity * (Speed / length);
    Pan(velocity * (Scale() * seconds));
}

}  // namespace SimsSDL
