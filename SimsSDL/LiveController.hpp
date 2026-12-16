#pragma once

// LiveController*.cs: ties the simulation to the renderer. Loads a house, applies what the server sends, and turns
// keys and the pointer into requests. The interface gets the pointer and the keys first (LiveUI). Of it, only the
// speed control, the pause banner and the dialogs are here.
#include <SDL3/SDL.h>

#include <functional>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include "Base/Json.hpp"
#include "SimsSDL/Client/SimulationBridge.hpp"
#include "SimsSDL/LiveUI.hpp"
#include "SimsSDL/LotRenderer.hpp"
#include "SimsSDL/UI/OriginalNeighborhoodOverlay.hpp"
#include "SimsSDL/UI/OriginalPieOverlay.hpp"
#include "SimsSDL/UI/OriginalDialogOverlay.hpp"

namespace SimsSDL {

struct LiveOptions {
    std::string Game, Workspace, DataRoot, Profile = "player";
    int Neighborhood = 1;
    int House = 0;    // 0: the neighborhood screen
    int MapMode = 1;  // which map that screen shows first
    std::optional<int> Speed;
    bool AnswerDialogs = false;  // press the first button of every dialog
    bool EdgeScroll = true;
    bool AutoCenter = true;  // move to a Sim when it is selected
};

class LiveController {
public:
    LiveController(LotRenderer& renderer, const LiveOptions& options);

    // Handles what the simulation has sent and anything held down. Call once a frame with the canvas in pixels.
    void Tick(Base::Vector2 canvas);
    bool SceneReady() const { return sceneRevision_ > 0 && pendingViewId_.empty(); }
    // Set when the simulation cannot go on.
    const std::optional<std::string>& Failed() const { return failed_; }

    // True if the key means something to the game.
    bool HandleKeyDown(SDL_Keycode key, bool shift);
    void Hover(Base::Vector2 point);
    void Leave();
    // The left button: the interface, or the menu of what was clicked.
    void Press(Base::Vector2 point);
    void Drag(Base::Vector2 point);
    void Release(Base::Vector2 point);
    // The left button is held on something that follows it.
    bool PrimaryGesture() const { return ui_.Layers.Captured(); }
    // The house or the neighborhood to show instead of this; the program makes a new controller for it.
    const std::optional<LiveOptions>& Next() const { return next_; }
    bool QuitRequested() const { return quitRequested_; }
    // For scripts: the map is up and nothing is over it; a dialog waits for an answer.
    bool OnNeighborhoodScreen() const { return neighborhood_ && !localDialog_ && !neighborhoodExport_.valid(); }
    bool DialogUp() const { return localDialog_ || (dialogOverlay_ && !dialogOverlay_->Submitting); }
    // Typed text, for a dialog that asks for some.
    bool AcceptsText() const { return dialogOverlay_ && dialogOverlay_->AcceptsTextInput(); }
    void TextInput(std::string_view text) {
        if (dialogOverlay_) dialogOverlay_->TextInput(text);
    }
    // True if the interface used the wheel.
    bool Wheel(Base::Vector2 point, int steps);
    LiveUI& Ui() { return ui_; }
    int Speed() const { return speed_; }
    void RightDown(Base::Vector2 point);
    void RightMove(Base::Vector2 point);
    void RightUp(Base::Vector2 point);
    bool RightScrollActive() const { return rightScrolling_; }
    void Pan(Base::Vector2 delta);
    void Zoom(int steps);

    // Moves the pointer to a place on the canvas.
    std::function<void(Base::Vector2)> WarpPointer;
    bool MenuOpen() const { return pie_ != nullptr; }
    // For scripts.
    std::optional<Base::Vector2> PointOnMenuEntry(const std::string& label);
    std::vector<std::string> MenuLabels() const;

    // For scripts: what the panel's buttons are called and where they are in canvas pixels.
    std::vector<std::pair<std::string, CGRect>> ScriptControls();

    // The household's Sims.
    const std::vector<int>& SimIDs() const { return simIds_; }
    // A pixel where the pointer is on the Sim, if it can be seen.
    std::optional<Base::Vector2> PointOnSim(int id);

private:
    struct SimPlace {
        float X = 0, Y = 0;
        int Level = 1;
        std::string TooltipName;
        bool HideHover = false;
    };
    // A view setting that has been asked for and not yet seen.
    struct PendingView {
        std::optional<std::string> WallMode;
        std::optional<bool> Roofs;
        std::optional<int> Level, Camera;
    };

    struct MenuRequest {
        std::string Id;
        int Object = 0, Caller = 0;
        CGPoint Anchor;
        std::optional<GroundTile> Tile;  // for a menu of the ground
        int Level = 0;
    };

    // LiveController.Neighborhood.cpp.
    bool OnMap() const { return options_.House == 0; }
    void LoadBaseNeighborhood(int mode);
    void TickNeighborhood();
    void HoverNeighborhood(Base::Vector2 point);
    void ClickNeighborhood(Base::Vector2 point);
    void SelectNeighborhoodHouse(int house);
    void OfferVacantResidentialLot(int house);
    void OpenNeighborhoodHouse(int house);
    void ChooseBannerAction(BannerAction action);
    void ConfirmQuit();
    void OfferReturnToNeighborhood();
    void PresentLocal(GameDialog dialog, std::function<void(std::uint8_t)> response);
    void PresentLocalFeedback(const std::string& title, const std::string& message,
                              std::function<void()> dismissed = nullptr);
    void PresentLocalConfirmation(const std::string& title, const std::string& message, const std::string& yes,
                                  const std::string& no, std::optional<std::string> cancel,
                                  std::function<void(std::uint8_t)> response);

    // LiveController.PieMenu.cpp.
    void RequestMenu(Base::Vector2 point);
    void MenuResponse(const Base::Json& message);
    void SettleMenu(CGPoint clicked);
    void DismissMenu();
    void ChooseFromMenu(CGPoint point);
    bool MenuKey(SDL_Keycode key);
    UIFrame MenuFrame() const;
    void RequestPieHead();
    void PieHeadResponse(const Base::Json& message);

    void SimulationEvent(const Base::Json& message);
    void HoverPanel(Base::Vector2 point);
    void UpdatePanel(const Base::Json& message);
    void ApplyState(const Base::Json& state);
    void ReadDialog(const Base::Json& state);
    void AnswerDialog();
    void Respond(int code, const std::string& text);
    void CloseDialog();

    void SendSpeed(int value);
    void SendView(const char* operation, Base::Json parameters);
    void SetWallMode(const std::string& mode);
    void ToggleRoofs();
    void StepWallView(int delta);
    void SelectStory(int level);
    void RotateCamera(int delta);
    void SelectSim(int id, bool centre);
    void NextSim();
    void CentreOnSelectedSimIfPending();
    void UpdateCutaway();

    std::string WallMode() const { return pending_.WallMode.value_or(wallMode_); }
    bool RoofsVisible() const;
    int ViewLevel() const;
    float Scale() const { return renderer_.UIScale; }

    LotRenderer& renderer_;
    LiveOptions options_;
    SimulationBridge bridge_;
    GameContent content_;
    LiveUI ui_;
    long long sceneRevision_ = 0;
    std::unordered_set<std::string> answeredDialogs_;
    std::string dialog_;  // the token of the one on show
    int dialogKind_ = 0;
    std::unique_ptr<OriginalDialogOverlay> dialogOverlay_;  // none if it could not be drawn
    std::optional<std::string> failed_;

    std::unique_ptr<OriginalNeighborhoodOverlay> neighborhood_;
    std::future<std::string> neighborhoodExport_;  // the session directory it wrote
    std::unique_ptr<OriginalDialogOverlay> localDialog_;
    std::vector<std::unique_ptr<OriginalDialogOverlay>> closedDialogs_;
    std::optional<LiveOptions> next_;
    bool quitRequested_ = false;

    Base::Vector2 canvas_;
    std::optional<Base::Vector2> pointer_;

    int speed_ = 0, lastRunningSpeed_ = 1;
    std::optional<int> chosenSpeed_;  // by --speed or a key
    int selectedSim_ = 0;
    std::optional<Base::Json> panelState_;  // waiting for the scene
    std::vector<int> simIds_;
    std::map<int, SimPlace> sims_;
    std::string wallMode_ = "down";
    bool simless_ = false, blockingDialog_ = false, centreOnSelected_ = false;

    std::optional<MenuRequest> pendingMenu_;
    std::unique_ptr<OriginalPieOverlay> pie_;
    std::vector<std::unique_ptr<OriginalPieOverlay>> closedPies_;
    std::optional<GroundTile> menuTile_;
    int menuLevel_ = 0;
    std::string pendingHeadId_;
    std::pair<const OriginalPieOverlay*, Base::Vector2> headFor_{};  // what was last asked for

    PendingView pending_;
    std::string pendingViewId_;

    std::string cutawayKey_, cutawayId_;
    Uint64 cutawaySent_ = 0;

    std::optional<Base::Vector2> rightOrigin_;
    Base::Vector2 rightCurrent_;
    bool rightScrolling_ = false, rightSelectedSim_ = false;

    Uint64 lastTick_ = 0, edgeStart_ = 0;
    std::optional<int> edgeRegion_;
};

}  // namespace SimsSDL
