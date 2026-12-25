// LiveController.cs, the options part: the mode, the panel's buttons and the settings in options.json. Left out: the
// sound page, the plugin pages, the sharp text option and the FSR option.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "Base/File.hpp"
#include "SimsSDL/LiveController.hpp"

namespace SimsSDL {

namespace {

using Panel = OriginalOptionsPanelOverlay;

std::string Text(const Base::Json& object, std::string_view name) {
    const auto* value = object.Find(name);
    return value && value->IsString() ? value->GetString() : std::string();
}

}  // namespace

// --- the mode ----------------------------------------------------------------------------------------------------

void LiveController::CloseOptionsOverlay() {
    if (!ui_.OptionsMode) return;
    ui_.OptionsMode = false;
    ui_.OptionsPanel().Select(Panel::Page::None);
}

void LiveController::EnterOptionsMode() {
    if (blockingDialog_ || OnMap()) return;
    ui_.PanelMinimized = false;
    DismissMenu();
    ui_.OptionsPanel().SetLotSaveDisabled(lotSaveDisabled_);
    ui_.OptionsPanel().Select(Panel::Page::None);
    ui_.OptionsPanel().ClearHover();
    if (ui_.BuyMode || ui_.BuildMode) {
        // The lot goes back to the speed it had before the editing began, which is then held.
        simlessResumeBuild_ = ui_.BuildMode;
        ui_.OptionsMode = true;
        LeaveEditingMode();
    } else {
        resumeSpeed_ = speed_;
        ui_.OptionsMode = true;
        bridge_.Send("speed", Base::Json::Object({{"value", 0}}));
        speed_ = 0;
    }
}

void LiveController::LeaveOptionsMode() {
    if (!ui_.OptionsMode) return;
    CloseOptionsOverlay();
    if (simless_) {
        if (simlessResumeBuild_)
            ActivateBuildMode();
        else
            ActivateBuyMode(true);
        return;
    }
    if (resumeSpeed_ > 0) SendSpeed(resumeSpeed_);
}

// --- the panel's buttons -----------------------------------------------------------------------------------------

void LiveController::PressOptionsPanel(CGPoint point, CGSize canvas) {
    auto& panel = ui_.OptionsPanel();
    if (const auto button = panel.ButtonAt(point, canvas)) {
        if (panel.IsEnabled(*button)) ChooseOption(*button);
        return;
    }
    if (const auto arrow = panel.SubpageArrowAt(point, canvas); arrow != 0) {
        panel.StepSubpage(arrow);
        return;
    }
    if (const auto option = panel.OptionAt(point, canvas)) return TogglePlayOption(*option);
    if (const auto step = panel.UIScaleStepAt(point, canvas)) return StepUIScaleOption(*step);
    if (const auto radio = panel.RadioAt(point, canvas)) SetDetail(radio->first, radio->second);
}

void LiveController::ChooseOption(Panel::Button button) {
    auto& panel = ui_.OptionsPanel();
    switch (button) {
        case Panel::Button::Save: SaveGame(); break;
        case Panel::Button::Sound: break;  // no audio
        case Panel::Button::Neighborhood: OfferReturnToNeighborhood(); break;
        case Panel::Button::Quit: ConfirmQuit(); break;
        case Panel::Button::ResetTutorial:
            PresentLocalConfirmation(ui_.Strings.ResetTutorialTitle(), ui_.Strings.ResetTutorialMessage(),
                                     ui_.Strings.YesButton(), ui_.Strings.NoButton(), std::nullopt,
                                     [this](std::uint8_t code) {
                                         if (code != 0) return;
                                         pendingResetTutorialState_ = bridge_.Send("tutorialResetState");
                                     });
            break;
        case Panel::Button::Play:
        case Panel::Button::Graphics: {
            const auto target = button == Panel::Button::Play ? Panel::Page::Play : Panel::Page::Graphics;
            panel.Select(panel.CurrentPage() != target ? target : Panel::Page::None);
            break;
        }
    }
}

std::string LiveController::NeighborhoodUserData() const {
    return (std::filesystem::path(options_.DataRoot.empty() ? options_.Workspace : options_.DataRoot) / "runtime" /
            "profiles" / options_.Profile /
            ("UserData" + (options_.Neighborhood == 1 ? std::string() : std::to_string(options_.Neighborhood))))
        .string();
}

void LiveController::CopyTutorialToImport() {
    namespace fs = std::filesystem;
    const fs::path imports = fs::path(NeighborhoodUserData()) / "Import";
    fs::create_directories(imports);
    const fs::path base = fs::path(options_.DataRoot.empty() ? options_.Workspace : options_.DataRoot) / "runtime" /
                          "profiles" / options_.Profile / "UserData" / "Tutorial.FAM";
    const fs::path source = fs::exists(base) ? base : fs::path(options_.Game) / "UserData" / "Tutorial.FAM";
    const fs::path destination = imports / "Tutorial.FAM";
    // File.Copy without overwriting throws when the file is there.
    if (fs::exists(destination)) throw Base::IOException("The file '" + destination.string() + "' already exists.");
    fs::copy_file(source, destination);
    fs::permissions(destination, fs::perms::owner_write, fs::perm_options::add);
}

void LiveController::FinishResetTutorial() {
    try {
        CopyTutorialToImport();
        ReturnToNeighborhood(false, 1);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Reset Tutorial: %s\n", error.what());
        PresentLocalFeedback(ui_.Strings.ResetTutorialTitle(), ui_.Strings.ResetTutorialFailedMessage());
    }
}

void LiveController::OfferResetTutorialSave() {
    PresentLocalConfirmation(ui_.Strings.SaveMenuTitle(), ui_.Strings.SaveConfirmationMessage(),
                             ui_.Strings.YesButton(), ui_.Strings.NoButton(), ui_.Strings.CancelButton(),
                             [this](std::uint8_t save) {
                                 if (save > 1) return;
                                 FinishResetTutorial();
                             });
}

void LiveController::OptionsResponse(const Base::Json& message) {
    if (Text(message, "type") != "response" || pendingResetTutorialState_.empty() ||
        Text(message, "id") != pendingResetTutorialState_)
        return;
    pendingResetTutorialState_.clear();
    const auto* ok = message.Find("ok");
    if (!ok || !ok->IsBool() || !ok->GetBoolean()) {
        std::fprintf(stderr, "Reset Tutorial: could not read save state\n");
        return;
    }
    const auto* result = message.Find("result");
    const auto* requires_ = result ? result->Find("requiresSave") : nullptr;
    if (requires_ && requires_->IsBool() && requires_->GetBoolean())
        OfferResetTutorialSave();
    else
        FinishResetTutorial();
}

// --- options.json ------------------------------------------------------------------------------------------------

std::string LiveController::PlayOptionsURL() const {
    const std::filesystem::path root = !options_.DataRoot.empty()
                                           ? std::filesystem::path(options_.DataRoot)
                                           : std::filesystem::path(options_.Workspace) / "runtime" / "data";
    return (root / "Settings" / "options.json").string();
}

void LiveController::LoadPlayOptions() {
    auto loaded = ui_.OptionsPanel().PlayOptions();
    try {
        const std::string path = PlayOptionsURL();
        if (std::filesystem::exists(path)) {
            const auto bytes = Base::ReadAllBytes(path);
            const auto json = Base::Json::Parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
            bool hadSchemaVersion = false, migrated = true;
            if (json.IsObject())
                if (const auto* version = json.Find("schemaVersion"))
                    if (const auto number = version->TryInt32()) {
                        hadSchemaVersion = true;
                        migrated = *number < Panel::PlayOptionsState::CurrentSchemaVersion;
                    }
            if (json.IsObject()) {
                loaded = Panel::PlayOptionsState::NormalizeLoaded(Panel::PlayOptionsState::FromJson(json), hadSchemaVersion);
                if (migrated) {
                    try {
                        const auto text = loaded.ToJson().ToString();
                        Base::WriteAllBytes(path, Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
                    } catch (const std::exception&) {
                    }
                }
            }
        }
    } catch (const std::exception&) {
    }

    // What the command line says wins over the file.
    if (!options_.EdgeScroll) loaded.EdgeScrolling = false;
    if (!options_.AutoCenter) loaded.AutoCenter = false;
    ui_.OptionsPanel().SetPlayOptions(loaded);
    ui_.OptionsPanel().EffectiveUIScale = renderer_.UIScale;
    ApplyRendererOptions(loaded);
}

// What the settings change in the client itself.
void LiveController::ApplyRendererOptions(const Panel::PlayOptionsState& state) {
    ui_.QuickTips = state.QuickTips;
    ui_.InterfaceEffects = state.InterfaceEffects;
    options_.EdgeScroll = state.EdgeScrolling;
    options_.AutoCenter = state.AutoCenter;
    renderer_.LightingEnabled = state.Lighting && lightingFromCommandLine_;
    renderer_.AntiAliasedSprites = state.AntiAlias;
    renderer_.SmoothSpriteEdges = state.SmoothEdges;
    renderer_.ShadowsEnabled = state.Shadows;
    renderer_.TerrainDetail = state.Detail(Panel::DetailSetting::Terrain);
    renderer_.CharacterDetail = state.Detail(Panel::DetailSetting::Character);
}

void LiveController::SavePlayOptions(Panel::PlayOptionsState updated) {
    ui_.OptionsPanel().SetPlayOptions(updated);
    ui_.OptionsPanel().EffectiveUIScale = renderer_.UIScale;
    try {
        const std::string path = PlayOptionsURL();
        std::filesystem::create_directories(std::filesystem::path(path).parent_path());
        updated.SchemaVersion = Panel::PlayOptionsState::CurrentSchemaVersion;
        const auto text = updated.ToJson().ToString();
        const std::string temp = (std::filesystem::path(path).parent_path() / ".options.tmp").string();
        try {
            Base::WriteAllBytes(temp, Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
            Base::MoveFile(temp, path, true);
        } catch (...) {
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
            throw;
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Play options: %s\n", error.what());
    }
    ApplyPlayOptions();
    ApplyRendererOptions(updated);
    SyncSimulatorBlock();
}

// What the server is told: free will, the picture in picture and the lighting's voxel map.
void LiveController::ApplyPlayOptions() {
    const auto& state = ui_.OptionsPanel().PlayOptions();
    bridge_.Send("freeWill", Base::Json::Object({{"enabled", state.FreeWill}}));
    bridge_.Send("pictureInPicture", Base::Json::Object({{"live", state.LivePIP}}));
    // The C++ renderer has no pass that reads the voxel (orthogonal depth shadow) map yet, and it is 18 MB of pixels for a lot
    // plus its base64 text. Ask for it again when the lighting pass uses it.
    constexpr bool rendererUsesVoxelMap = false;
    bridge_.Send("voxelMap", Base::Json::Object({{"enabled", rendererUsesVoxelMap && state.Lighting && lightingFromCommandLine_}}));
}

void LiveController::TogglePlayOption(Panel::PlayOption option) {
    const auto updated = Panel::Toggled(option, ui_.OptionsPanel().PlayOptions());
    if (option == Panel::PlayOption::Fullscreen && FullscreenChangeRequested) FullscreenChangeRequested(updated.Fullscreen);
    SavePlayOptions(updated);
}

void LiveController::SetDetail(Panel::DetailSetting setting, int level) {
    auto updated = ui_.OptionsPanel().PlayOptions();
    if (setting == Panel::DetailSetting::Terrain)
        updated.TerrainDetail = level;
    else
        updated.CharacterDetail = level;
    SavePlayOptions(updated);
}

void LiveController::StepUIScaleOption(int stepDirection) {
    auto updated = ui_.OptionsPanel().PlayOptions();
    if (stepDirection == 0) {
        updated.UIScale.reset();
    } else {
        const float baseScale = updated.UIScale.value_or(renderer_.UIScale);
        const float snapped = std::round(baseScale * 4.0f) / 4.0f;
        const float next = std::clamp(snapped + static_cast<float>(stepDirection) * 0.25f, 0.75f, 3.0f);
        updated.UIScale = std::round(next * 100.0f) / 100.0f;
    }
    if (UIScaleChangeRequested) UIScaleChangeRequested(updated.UIScale);
    ui_.OptionsPanel().EffectiveUIScale = renderer_.UIScale;
    SavePlayOptions(updated);
}

void LiveController::SyncFullscreenFromWindow(bool isFullscreen, bool persist) {
    auto current = ui_.OptionsPanel().PlayOptions();
    if (current.Fullscreen == isFullscreen) return;
    current.Fullscreen = isFullscreen;
    if (persist)
        SavePlayOptions(current);
    else
        ui_.OptionsPanel().SetPlayOptions(current);
}

void LiveController::SyncUIScaleFromShortcut(std::optional<float> customScale, float effectiveScale) {
    ui_.OptionsPanel().EffectiveUIScale = effectiveScale;
    auto updated = ui_.OptionsPanel().PlayOptions();
    if (updated.UIScale == customScale) return;
    updated.UIScale = customScale;
    SavePlayOptions(updated);
}

void LiveController::SetWindowActive(bool active) {
    if (windowActive_ == active) return;
    windowActive_ = active;
    SyncSimulatorBlock();
}

void LiveController::SyncSimulatorBlock() {
    const bool blocked = !windowActive_ && !ui_.OptionsPanel().PlayOptions().SimInBackground;
    if (blocked == simulatorBlocked_) return;
    simulatorBlocked_ = blocked;
    bridge_.Send("blockSimulator", Base::Json::Object({{"blocked", blocked}}));
}

}  // namespace SimsSDL
