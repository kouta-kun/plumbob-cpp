#pragma once

// LiveController*.cs: ties the simulation to the renderer. Loads a house, applies what the server sends, and turns
// keys and the pointer into requests. The interface gets the pointer and the keys first (LiveUI). Buy and build mode
// are in LiveController.BuyBuild.cpp (build mode: terrain, pools, walls, floors, wallpaper, foundations, roofs, and the
// objects of the build catalog; the roofs and the foundation quote are in LiveController.Roofs.cpp).
#include <SDL3/SDL.h>

#include <functional>
#include <future>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_set>
#include <vector>

#include "Base/Json.hpp"
#include "SimsSDL/Client/DirectState.hpp"
#include "SimsSDL/Client/SimulationBridge.hpp"
#include "SimsSDL/Core/BuildBrushes.hpp"
#include "SimsSDL/Core/CatalogAndPlacementModels.hpp"
#include "SimsSDL/LiveUI.hpp"
#include "SimsSDL/LotRenderer.hpp"
#include "SimsSDL/UI/OriginalNeighborhoodOverlay.hpp"
#include "SimsSDL/UI/OriginalFamilyPickerOverlay.hpp"
#include "SimsSDL/UI/OriginalSavesOverlay.hpp"
#include "SimsSDL/UI/OriginalPieOverlay.hpp"
#include "SimsSDL/UI/OriginalDialogOverlay.hpp"
// MERGE: replace with "SimsSDL/UI/OriginalHouseholdCreationOverlay.hpp" and delete the stubs header.
#include "SimsSDL/UI/OriginalHouseholdCreationOverlay.hpp"
#include "SimsSDL/UI/OriginalOutfitPickerOverlay.hpp"

namespace SimsSDL {

// LiveController.BuildRefusals.cpp: what the server's reasons for refusing a foundation or a basement are told as.
extern const char* const OutsideLotRefusal;
std::string FoundationRefusalText(const std::string& reason);
std::string BasementRefusalText(const std::string& reason);

struct LiveOptions {
    std::string Game, Workspace, DataRoot, Profile = "player";
    int Neighborhood = 1;
    int House = 0;    // 0: the neighborhood screen
    int MapMode = 1;  // which map that screen shows first
    std::optional<int> Speed;
    // The simulation is stepped from Tick, for about this many seconds, and read directly (SimulationBridge's
    // RunInline). 0: it runs on its own thread and sends its state.
    double InlineBudget = 0;
    bool AnswerDialogs = false;  // press the first button of every dialog
    bool EdgeScroll = true;
    bool AutoCenter = true;  // move to a Sim when it is selected
    bool LotSaveDisabled = false;  // set by the map for a lot that is only visited
    std::optional<int> MoveInFamily;  // a family (by id) to move into the house once it has loaded
    // Household creation (LiveController.HouseholdAndOutfits.cpp). CreateHousehold: the empty lot House opens on the
    // creation screen. HouseholdUnhoused: the family goes to the family bin and cancelling reopens the family picker
    // (the C#'s _householdCreationUnhoused). ReopenFamilyPicker: the map opens with the picker on it.
    bool CreateHousehold = false, HouseholdUnhoused = false, ReopenFamilyPicker = false;
};

class LiveController {
public:
    LiveController(LotRenderer& renderer, const LiveOptions& options);

    // Handles what the simulation has sent and anything held down. Call once a frame with the canvas in pixels.
    void Tick(Base::Vector2 canvas);
    // Inline: the longest of each step the server could not interrupt since the last call (seconds), how long the
    // world has been read at most, and the clock. Empty when the server runs on its own thread.
    std::string TakeStepReport();
    bool SceneReady() const { return sceneRevision_ > 0 && pendingViewId_.empty(); }
    // Experimental (ps2/client.cpp): drops the drawn scene and what it was made from, leaving the simulation as it is,
    // and makes them again. Only with an inline server, between frames, and RebuildDropped before the next Tick.
    bool DropRebuildable();
    void RebuildDropped();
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
    bool PrimaryGesture() const {
        return ui_.Layers.Captured() || placementAnchor_ || wallStroke_ || floorStroke_ || wallpaperStroke_ ||
               terrainStrokeMode_ || roofStroke_;
    }
    // The house or the neighborhood to show instead of this; the program makes a new controller for it.
    const std::optional<LiveOptions>& Next() const { return next_; }
    bool QuitRequested() const { return quitRequested_; }
    // A house with nothing over it: no neighbourhood, family, buying or building screen, and no dialog waiting.
    bool OnlyPlaying() const {
        return !OnMap() && !neighborhood_ && !creation_ && !outfit_ && !localDialog_ && !neighborhoodExport_.valid() &&
               !next_ && !ui_.BuyMode && !ui_.BuildMode;
    }
    // Whether there is anything for HoverCatalog to hover. It is buy and build mode's code (ps2/overlay.hpp).
    bool ShowsCatalogPanel() const { return ui_.OptionsMode || ui_.BuyMode || ui_.BuildMode; }
    bool NeighborhoodShown() const { return neighborhood_ != nullptr; }  // with or without something over it
    // For scripts: the map is up and nothing is over it; a dialog waits for an answer.
    bool OnNeighborhoodScreen() const { return neighborhood_ && !localDialog_ && !neighborhoodExport_.valid(); }
    bool DialogUp() const { return localDialog_ || (dialogOverlay_ && !dialogOverlay_->Submitting); }
    // Tells the player something the program around the client has to say; false while another dialog is up.
    bool Notify(const std::string& title, const std::string& message) {
        if (localDialog_ || dialogOverlay_) return false;
        PresentLocalFeedback(title, message);
        return true;
    }
    // Typed text, for a dialog that asks for some.
    bool AcceptsText() const { return (creation_ && !TextDialog()) || (TextDialog() && TextDialog()->AcceptsTextInput()); }
    void TextInput(std::string_view text) {
        if (TextDialog())
            TextDialog()->TextInput(text);
        else if (creation_)
            HouseholdCreationText(text);
    }
    // The options panel (LiveController.Options.cpp).
    void EnterOptionsMode();
    void LeaveOptionsMode();
    void LoadPlayOptions();
    void ApplyPlayOptions();
    // The window changed by itself; the panel's switch follows it.
    void SyncFullscreenFromWindow(bool isFullscreen, bool persist = false);
    void SyncUIScaleFromShortcut(std::optional<float> customScale, float effectiveScale);
    void SetWindowActive(bool active);
    const OriginalOptionsPanelOverlay::PlayOptionsState& PlayOptions() const { return ui_.OptionsPanel().PlayOptions(); }
    // Asked of the program, which owns the window and the scale.
    std::function<void(std::optional<float>)> UIScaleChangeRequested;
    std::function<void(bool)> FullscreenChangeRequested;
    // Saving, loading and leaving (LiveController.Saves.cpp). The options panel and the save screen call these.
    void SaveGame();  // asks, then saves the house
    void LoadGame();  // asks, then loads the save
    // Leaves the house for the map, after saving it if `saving` is set; stays if the save fails.
    void ReturnToNeighborhood(bool saving, std::optional<int> mode = std::nullopt);
    // The question the panel's Neighborhood button asks, which offers to save.
    void OfferReturnToNeighborhood();
    // The save screen, from the map's Neighborhoods button (LiveController.Neighborhood.cpp).
    void OpenSavesOverlay();
    // The window is being closed: asks, offering to save a house.
    void ConfirmQuit();
    // Plays another neighborhood (SaveManager lists them).
    void SwitchToNeighborhood(int target);
    bool HasPendingSaves() const { return !pendingSaves_.empty(); }
    bool LotSaveDisabled() const { return lotSaveDisabled_; }
    // True if the interface used the wheel.
    bool Wheel(Base::Vector2 point, int steps);
    LiveUI& Ui() { return ui_; }
    int Speed() const { return speed_; }
    // The game's time as the panel has it, "h:mm"; for logs.
    std::string Clock() const;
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

    // Buy and build mode (LiveController.BuyBuild.cpp). This is what the catalog overlays call.
    void BrowseBuyCatalog();  // enters the mode, or leaves it for live mode
    void BrowseBuildCatalog();
    void ActivateBuyMode(bool allowDuringDialog = false);
    void ActivateBuildMode();
    void LeaveEditingMode();
    // What is held over the lot. Choose through HoldCatalogObject, so that the preview follows at once.
    const BuySelection& Selection() const { return selection_; }
    void HoldCatalogObject(std::uint32_t guid);
    void RotateHeld(int steps);
    // Puts down what is held; false if nothing was. Call it too after a purchase or a move.
    bool CancelHeldEditSelection();
    void SellHeldObject();
    // The Delete key: sells a placed object, puts back a catalog one.
    void DeleteOrCancelHeldObject();
    struct HeldPlacement {
        GroundTile Tile;
        int Level = 0, Direction = 1;
        std::optional<int> WallDirection;
    };
    // Where and which way the held object would go if it were put down here.
    std::optional<HeldPlacement> HeldPlacementAt(Base::Vector2 point);
    // The ghost of a build tool at a vertex or tile (buildCursor). The camera and scene revision are filled in.
    struct BuildCursorKey {
        std::uint32_t Guid = 0;
        int Graphic = 0, X = 0, Y = 0, Level = 1, Direction = 1;
        bool Centered = false, Fill = false;
        std::optional<std::uint16_t> Pattern;
        int WallDirection = 0;
        std::optional<int> WallEdge, WallSide;
        LotCamera Orientation{};
        long long Revision = 0;
        friend bool operator==(const BuildCursorKey&, const BuildCursorKey&) = default;
    };
    void ShowBuildCursor(BuildCursorKey key);
    void ClearBuildCursor();

    // For scripts: what holding Ctrl or Alt (deleting) and Shift would do.
    bool ScriptDeleteModifier = false, ScriptShiftModifier = false;
    bool ScriptPlacementChecked() const;
    // An object or a build pattern is chosen.
    bool ScriptHolding() const {
        return selection_.Target() || (ui_.BuildMode && (ui_.Build().Selected() || ui_.Build().SelectedObjectGUID()));
    }
    bool ScriptPlacementValid() const { return ScriptPlacementChecked() && renderer_.PlacementIsValid() == true; }
    bool ScriptCatalogReady();
    bool ScriptOutfitPickerShown() const { return outfit_ != nullptr; }
    bool ScriptHouseholdCreationShown() const { return creation_ && !localDialog_ && !dialogOverlay_; }
    bool ScriptCardOpen() { return ui_.CatalogPopup().IsFullyOpen(ui_.CurrentUptime()); }
    long long ScriptSceneRevision() const { return sceneRevision_; }
    bool ScriptBuildCursorShown() const;
    // The middle of the catalog thumbnail with that text in the item's name.
    std::optional<Base::Vector2> PointOnCatalogItem(const std::string& name);
    std::optional<Base::Vector2> PointOnObject(const std::string& name);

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
    // ReloadNeighborhood in the C#: applies a map edit ("evict:7", "bulldoze:7", "rezone:7:1", "import:0") to the
    // profile, then shows the changed map. `completion` runs once the new map is up; a failure shows `error`.
    void ReloadNeighborhood(const std::string& edit, int mode,
                            std::optional<std::pair<std::string, std::string>> error = std::nullopt,
                            std::function<void()> completion = nullptr);
    void BeginRezone(int house);
    void ConfirmEvict(int house);
    void ConfirmBulldoze(int house, int mode, bool evictFirst);
    void OfferImport(int index);
    void OfferLot(int house, const OriginalNeighborhoodOverlay::Family& family);
    // The family picker is block 21. This is its hook: `house` is 0 to choose a lot afterwards. Until the picker is
    // ported it picks the first family that can pay for the lot (the first one at all if none can) and goes on as
    // the picker's "Move In" button would (LiveController.HouseholdAndOutfits.cs, HandleFamilyPicker).
    void OpenFamilyPicker(int house, const std::vector<OriginalNeighborhoodOverlay::Family>& families);
    void CloseFamilyPicker();
    void HandleFamilyPicker(const OriginalFamilyPickerOverlay::Action& action);
    void MoveInChosenFamily(int house, const OriginalNeighborhoodOverlay::Family& family);
    void MoveInResponse(const Base::Json& message);
    void TickNeighborhood();
    void HandleSavesOverlay(const OriginalSavesOverlay::Action& action);
    void CloseSavesOverlay();
    void PresentLocalInput(const std::string& title, const std::string& message, const std::string& initialText,
                           std::function<void(const std::string&)> submitted);
    OriginalDialogOverlay* TextDialog() const { return localDialog_ ? localDialog_.get() : dialogOverlay_.get(); }
    void HoverNeighborhood(Base::Vector2 point);
    void ClickNeighborhood(Base::Vector2 point);
    void SelectNeighborhoodHouse(int house);
    void OfferVacantResidentialLot(int house);
    void OpenNeighborhoodHouse(int house, bool createHousehold = false, bool unhoused = false);
    void ChooseBannerAction(BannerAction action);
    void PresentLocal(GameDialog dialog, std::function<void(std::uint8_t)> response);
    void PresentLocalFeedback(const std::string& title, const std::string& message,
                              std::function<void()> dismissed = nullptr);
    void PresentLocalConfirmation(const std::string& title, const std::string& message, const std::string& yes,
                                  const std::string& no, std::optional<std::string> cancel,
                                  std::function<void(std::uint8_t)> response);

    struct PlacementKey {
        BuySelection::SelectionTarget Target;
        int X = 0, Y = 0, Direction = 1;
        long long Revision = 0;
        int Level = 1;
        LotCamera Orientation{};
        std::optional<int> WallDirection;
        friend bool operator==(const PlacementKey&, const PlacementKey&) = default;
    };

    // LiveController.HouseholdAndOutfits.cpp: creating a family. The C# opens it over a lot of the daemon or in a
    // controller of its own; here the controller of a lot opened with LiveOptions::CreateHousehold shows it.
    void OpenHouseholdCreationOverlay(int lot);
    void ApplyHouseholdState(const Base::Json& state);
    void ConfirmCancelHouseholdCreation();
    void CancelHouseholdCreation();
    void RequestHouseholdAppearanceCatalog(const std::string& gender, const std::string& age, const std::string& skin);
    void PrewarmHouseholdAppearanceCatalog();
    void RequestHouseholdAppearancePreview(const std::string& gender, const std::string& age, const std::string& skin,
                                           const std::string& head, const std::string& body);
    void SubmitHouseholdCreation(const HouseholdCreationRequest& request);
    void ClickHouseholdCreation(Base::Vector2 point);
    bool HouseholdCreationKey(SDL_Keycode key, bool shift);
    void HouseholdCreationText(std::string_view text);
    void SyncFamilyPortraits();
    void LoadAppearancePreview(const Base::Json& message, int key = 0);
    void ClearAppearancePreview(std::optional<int> key = std::nullopt);
    // Answers to appearanceCatalog, appearancePreview and createHousehold (NeighborhoodResponse in the C#).
    void HouseholdResponse(const Base::Json& message);
    using PreviewSelection = OriginalHouseholdCreationOverlay::AppearanceSelection;
    static std::string Signature(const PreviewSelection& selection);

    // LiveController.HouseholdAndOutfits.cpp: the outfit picker (dialogs of kind 6 and 9).
    void OpenOutfitPicker(const std::string& token);
    void FinishOpeningOutfitPicker(const Base::Json& message, const std::string& token);
    void RequestOutfitPreview();
    void HandleOutfitPicker(const OriginalOutfitPickerOverlay::Action& action);
    void CloseOutfitPicker();
    void OutfitResponse(const Base::Json& message);
    void SendOutfitAnswer(const std::string& token, int code, const std::string& text);

    // LiveController.Saves.cpp.
    void SendSaveRequest(std::function<void(bool)> completion = nullptr);
    void SaveResponse(const Base::Json& message);
    void UpdateAwayLotLocks(const Base::Json& state);
    int NeighborhoodModeForCurrentLot() const;

    // LiveController.BuyBuild.cpp.
    void EnterEditingMode(bool buy, bool allowDuringDialog);
    void EnsureSimlessEditingMode();
    void RequestCatalog(int offset);
    void PressModePanel(CGPoint point, CGSize canvas);
    void HoverCatalog(CGPoint point, CGSize canvas, bool suppress);
    // Shows what is in hand on the panel. markDirty is set when it has just been picked up.
    void SyncDisposePanel(std::optional<bool> markDirty = std::nullopt);
    bool ObjectEditing() const;
    void UpdateEditing();
    void ApplyEditingState(const Base::Json& state);
    void EditingResponse(const Base::Json& message);
    bool OverPanelControls(Base::Vector2 point);
    std::optional<std::pair<GroundTile, std::optional<int>>> ResolvePlacementTarget(
        Base::Vector2 point, const BuySelection::SelectionTarget& target);
    void UpdatePlacement(Base::Vector2 point);
    void RequestPlacement();
    void RequestBuildCursor();
    // The build tools (LiveController.BuyBuild.cpp). Points are in pixels of the canvas.
    struct WallStrokeMode {
        bool Rectangle = false, Deleting = false;
        friend bool operator==(const WallStrokeMode&, const WallStrokeMode&) = default;
    };
    struct WallStrokeSegment {
        WallBrushSelection Selection;
        std::uint16_t Style = 0, Pattern = 0;
    };
    struct WallStroke {
        LotVertex Start;
        std::uint16_t Style = 0, Pattern = 0;
        WallStrokeMode Mode;
        std::vector<WallStrokeSegment> Completed;
    };
    struct FloorStroke {
        GroundTile Start;
        std::uint16_t Pattern = 0;
        std::optional<std::uint16_t> Selection;
        bool Deleting = false;
    };
    using WallSideKey = std::tuple<int, int, int, int, int, int, int>;
    struct WallpaperStroke {
        bool Deleting = false;
        std::uint16_t Pattern = 0;
        std::set<WallSideKey> Visited;
    };
    void RequestBuildCatalog(int offset);
    bool HoldBuildObject(std::uint32_t guid);
    // The price and the catalog category of an object that can be held, from whichever page has it.
    std::optional<std::pair<int, int>> CatalogItemInfo(std::uint32_t guid) const;
    void PressBuildPanel(CGPoint point, CGSize canvas);
    bool BuildToolsReady() const;
    bool WallpaperToolActive() const;
    // The tile the cutaway is made around: with the wallpaper tool, the one in front of the wall pointed at.
    std::optional<GroundTile> CutawayTileAt(Base::Vector2 point);
    bool CanEditBuildObject(const EditableLotObject& object) const;
    bool DeleteBuildObject(Base::Vector2 point);
    std::optional<FloorTileHit> FloorHit(Base::Vector2 point);
    bool FillRoom(Base::Vector2 point, bool removing);
    bool IsFoundationTool() const { return ui_.Build().Kind() == BuildCatalogPage::CatalogKind::Foundation; }
    bool RaisingHouse() const { return IsFoundationTool() && ui_.Build().FoundationHouse() && FloorToolReady(); }
    bool FloorToolReady() const;
    void PaintFoundationSide(const FoundationSide& side, bool deleting, std::uint16_t pattern, bool whole);
    std::pair<std::optional<LotScene::WallSide>, std::optional<FoundationSide>> WallpaperTargetAt(Base::Vector2 point);
    // Terrain (the C#'s LiveController.BuyBuild.cs).
    struct TerrainPoint {
        GroundTile Point;
        bool Buildable = true;
    };
    std::optional<TerrainPoint> TerrainStrokePoint(Base::Vector2 point, TerrainBrushMode mode);
    bool StartTerrainStroke(Base::Vector2 point);
    void UpdateTerrainStroke(Base::Vector2 point);
    void FinishTerrainStroke(Base::Vector2 point);
    void FlushPendingGrassStroke(const std::string& strokeId);
    void SendTerrainBatch(const std::vector<ArchitectureCommandRequest>& requests, const std::string& strokeId);
    void UpdateTerrainLevelPreview();
    void ClearTerrainLevelPreview();
    void CancelTerrainStroke();
    // Roofs and the foundation quote (LiveController.Roofs.cpp, LiveController.FoundationPreview.cs).
    bool RoofToolReady() const;
    bool RoofToolShowsRoofs() const;
    bool DormerChosen() const;
    bool RoofSelectReady() const { return RoofToolReady(); }
    bool RoofPieceSelected() const { return ui_.Build().SelectedRoofPiece.has_value(); }
    bool RoofEraseHeld() const { return DeleteHeld(); }
    bool PickRoof(Base::Vector2 point);
    void EditSelectedRoof(const char* field, Base::Json value);
    void ClearRoofSelection();
    void SyncRoofSelection(const Base::Json* selected);
    std::optional<GroundTile> RoofTile(Base::Vector2 point);
    void ChooseRoofDrawShape(int shape);
    void ChooseDormerWindow(std::uint32_t guid);
    void ChooseAutoRoof(int style);
    void ChooseRoofTrim(int choice);
    bool StartRoofStroke(Base::Vector2 point, bool deleting);
    bool TryTurnRoof(int steps);
    struct RoofRect {
        int X = 0, Y = 0, Width = 0, Depth = 0;
    };
    std::optional<RoofRect> RoofRectangle() const;
    std::optional<Base::Json> RoofPayload();
    void UpdateRoofPreview(Base::Vector2 point);
    void SendRoofPreview(std::optional<Base::Json> preview);
    void RoofAnswered(const Base::Json& message, bool ok);
    void FinishRoofStroke(Base::Vector2 point);
    void ClearRoofHover();
    void CancelRoofStroke();
    Base::Json FoundationPayload(const FloorBrushRectangle& rectangle, const FloorBrushSelection& selection, bool deleting);
    void UpdateFoundationPreview(const FloorBrushRectangle& rectangle, const FloorBrushSelection& selection, bool deleting);
    void SendFoundationQuote(const std::string& key, Base::Json payload);
    void FoundationQuoteAnswered(const Base::Json& message, bool ok);
    void ForgetFoundationQuote();
    void UpdateBuildPreview(Base::Vector2 point);
    void UpdateBuildCursor(Base::Vector2 point);
    void RefuseBuild();
    void SendArchitecture(Base::Json parameters);
    bool StartWallStroke(Base::Vector2 point, bool rectangle, bool deleting);
    std::optional<WallBrushSelection> WallLine(Base::Vector2 point);
    void UpdateWallPreview(Base::Vector2 point);
    void FinishWallStroke(Base::Vector2 point);
    bool StartWallpaperStroke(Base::Vector2 point, bool deleting);
    void UpdateWallpaperStroke(Base::Vector2 point);
    void FinishWallpaperStroke() { wallpaperStroke_.reset(); }
    void ApplyWallpaperAtWall(const LotScene::WallSide& wall, bool deleting, std::uint16_t pattern);
    bool StartFloorStroke(Base::Vector2 point, bool deleting);
    std::optional<std::pair<FloorBrushRectangle, FloorBrushSelection>> FloorSelection(Base::Vector2 point);
    void UpdateFloorPreview(Base::Vector2 point);
    void FinishFloorStroke(Base::Vector2 point);
    void ClearFloorBrush();
    bool ShiftHeld() const;
    bool DeleteHeld() const;
    // LiveController.WallScaffold.cpp: the walls being dragged, shown as they would be built.
    void UpdateWallScaffold(const std::optional<WallBrushSelection>& line);
    void SendWallScaffold(std::optional<Base::Json> preview);
    void WallScaffoldAnswered(const Base::Json& message);
    void FinishWallScaffold(bool committing);
    // LiveController.BuildRefusals.cpp.
    static std::string BuildRefusalText(const Base::Json* result);
    void ShowBuildRefusal(const std::optional<std::string>& text);
    void DismissBuildRefusal();
    void EditingPress(Base::Vector2 point);
    void EditingDrag(Base::Vector2 point);
    void EditingRelease(Base::Vector2 point);
    void EditObject(Base::Vector2 point);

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
    // Inline only: what ApplyState and UpdatePanel take from messages, read from the world.
    void ReadDirect();
    void ReadDirectPanel(DirectState& direct);
    void ReadDirectEditing(DirectState& direct);
    void ReadDialog(const Base::Json& state);
    void AnswerDialog();
    void Respond(int code, const std::string& text);
    void CloseDialog();

    void SendSpeed(int value);
    void SendView(const char* operation, Base::Json parameters);
    void SetWallMode(const std::string& mode);
    void ToggleRoofs();
    void StepWallView(int delta);
    void SelectStory(int level, std::optional<bool> doorWindowTool = std::nullopt);
    void RotateCamera(int delta);
    void SelectSim(int id, bool centre);
    void NextSim();
    void CentreOnSelectedSimIfPending();
    void UpdateCutaway();
    void SyncSimulatorView();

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
    std::unique_ptr<OriginalSavesOverlay> saves_;
    std::unique_ptr<OriginalFamilyPickerOverlay> picker_;
    std::future<std::string> neighborhoodExport_;  // the session directory it wrote
    std::unique_ptr<OriginalDialogOverlay> localDialog_;
    std::vector<std::unique_ptr<OriginalDialogOverlay>> closedDialogs_;
    std::optional<LiveOptions> next_;
    // Household creation. creationLot_ is set from the options until the screen has been used (opened, then finished).
    std::unique_ptr<OriginalHouseholdCreationOverlay> creation_;
    std::unique_ptr<UIOverlay> creationScreen_;  // draws creation_ and places the Sim pictures (HouseholdCreationScreen)
    // The outfit picker, a dialog of the simulation that the client answers itself.
    std::unique_ptr<OriginalOutfitPickerOverlay> outfit_;
    std::string pendingOutfitChoicesId_, pendingOutfitChoicesToken_, pendingOutfitPreviewId_;
    std::vector<int> outfitPickerValues_;
    Uint64 outfitTicks_ = 0;
    std::optional<int> creationLot_;
    bool creationUnhoused_ = false, reopenPickerOnMap_ = false;
    std::string pendingCreationId_, pendingAppearanceCatalogId_, pendingAppearancePreviewId_;
    std::string pendingAppearanceCatalogKey_;
    bool prewarmingAppearanceCatalog_ = false;
    std::map<std::string, HouseholdAppearanceCatalog> cachedAppearanceCatalogs_;
    std::optional<std::tuple<std::string, std::string, std::string>> queuedAppearanceCatalog_;  // gender, age, skin
    std::optional<std::tuple<std::string, std::string, std::string, std::string, std::string>>
        queuedAppearancePreview_;  // gender, age, skin, head, body
    int pendingAppearancePreviewKey_ = 0;
    std::string pendingAppearancePreviewSignature_;
    std::map<int, std::string> familyPortraits_;
    bool rezoneMode_ = false, evictMode_ = false;
    std::optional<OriginalNeighborhoodOverlay::Family> familyPlacement_;  // moving in: a lot is to be chosen
    bool editingNeighborhood_ = false;  // the export that is running applies an edit
    std::optional<std::pair<std::string, std::string>> editError_;
    std::function<void()> editCompletion_;
    std::string pendingMoveIn_;  // request id
    bool quitRequested_ = false;

    Base::Vector2 canvas_;
    std::optional<Base::Vector2> pointer_;

    int speed_ = 0, lastRunningSpeed_ = 1;
    std::optional<int> chosenSpeed_;  // by --speed or a key
    int selectedSim_ = 0;
    std::optional<Base::Json> panelState_;  // waiting for the scene
    // Inline: what was last read, and when the panel, the editing state and an unanswered dialog are read again.
    struct DirectRead {
        std::optional<DirectState::Values> Values;
        std::string Dialogs, Roof;
        std::optional<OriginalGameplayOverlay::Subpanel> Panel;
        int SelectedSim = 0;
        std::uint64_t Objects = 0;
        long long Revision = -1;
        Uint64 PanelAt = 0, EditingAt = 0, DialogAt = 0;
        bool PanelStale = true, Editing = false;
    };
    DirectRead direct_;
    double longestRead_ = 0;  // seconds
    std::vector<int> simIds_;
    std::map<int, SimPlace> sims_;
    std::string wallMode_ = "down";
    bool simless_ = false, blockingDialog_ = false, centreOnSelected_ = false;

    std::map<std::string, std::function<void(bool)>> pendingSaves_;  // by request id
    std::unordered_set<std::string> pendingLoads_;
    std::optional<int> homeHouse_;
    int simulatorZoom_ = 0;  // what the server was last told
    std::string simulatorMode_;
    int lotTransitInfo_ = 0;
    bool lotSaveDisabled_ = false;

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

    BuySelection selection_;
    // What the state says about a placed object, for the panel.
    struct PlacedObjectMeta {
        int BuildModeType = 0, ResaleValue = 0;
        std::string CatalogName;
    };
    std::map<int, PlacedObjectMeta> placedMeta_;
    std::optional<std::pair<std::string, int>> pendingDisposePreview_;  // the request and the object
    bool awayLocked_ = false, emergencyLocked_ = false;  // no buying or building here
    std::string pendingCatalog_;
    int resumeSpeed_ = 0;  // the speed to go back to from buy, build or options mode
    // The options panel.
    void CloseOptionsOverlay();
    void PressOptionsPanel(CGPoint point, CGSize canvas);
    void ChooseOption(OriginalOptionsPanelOverlay::Button button);
    void TogglePlayOption(OriginalOptionsPanelOverlay::PlayOption option);
    void SetDetail(OriginalOptionsPanelOverlay::DetailSetting setting, int level);
    void StepUIScaleOption(int stepDirection);
    void SavePlayOptions(OriginalOptionsPanelOverlay::PlayOptionsState updated);
    void ApplyRendererOptions(const OriginalOptionsPanelOverlay::PlayOptionsState& state);
    void SyncSimulatorBlock();
    std::string PlayOptionsURL() const;
    std::string NeighborhoodUserData() const;
    void CopyTutorialToImport();
    void FinishResetTutorial();
    void OfferResetTutorialSave();
    void OptionsResponse(const Base::Json& message);
    std::string pendingResetTutorialState_;
    bool windowActive_ = true, simulatorBlocked_ = false, simlessResumeBuild_ = false;
    bool lightingFromCommandLine_ = true;  // the lot's --no-lighting, which the option cannot turn on again
    std::optional<std::pair<std::string, PlacementKey>> pendingPlacement_;
    std::optional<PlacementKey> desiredPlacement_, checkedPlacement_;
    std::optional<std::pair<PlacementKey, int>> snappedPlacementDirection_;
    std::optional<std::pair<Base::Vector2, GroundTile>> placementAnchor_;  // the press that may turn the object
    std::optional<std::pair<std::string, BuildCursorKey>> pendingBuildCursor_;
    std::optional<BuildCursorKey> desiredBuildCursor_, checkedBuildCursor_;
    std::vector<EditableLotObject> editableObjects_;
    std::vector<std::pair<int, std::string>> objectNames_;
    std::optional<BuildableArea> buildable_, buildableLevel2_;

    std::string pendingBuildCatalog_;
    std::optional<WallStroke> wallStroke_;
    std::optional<WallBrushSelection> wallBrush_;
    std::optional<FloorStroke> floorStroke_;
    std::optional<FloorBrushSelection> floorBrush_;
    bool floorBrushDeleting_ = false;
    std::optional<std::string> floorBrushTexture_;
    std::optional<WallpaperStroke> wallpaperStroke_;
    std::set<std::tuple<int, int, int>> paintedFoundationSides_;
    // Terrain strokes.
    std::optional<TerrainBrushMode> terrainStrokeMode_;
    std::optional<Base::Vector2> terrainStrokeStartPoint_;
    std::optional<std::string> terrainStrokeId_;
    std::optional<std::uint8_t> terrainStrokeBaseHeight_;
    std::optional<std::int16_t> lastStreamedTerrainDelta_;
    TerrainBrushGesture terrainGesture_;
    // Roofs.
    std::optional<std::pair<GroundTile, bool>> roofStroke_;  // where it started, and whether it erases
    std::optional<GroundTile> roofStrokeEnd_;
    std::optional<int> roofFacing_, levelBeforeRoofTool_;
    std::optional<std::string> roofPreviewKey_, roofPreviewRequest_, roofDrawRequest_;
    std::optional<std::optional<Base::Json>> queuedRoofPreview_;  // outer: something waits; inner: null takes it away
    int roofLevel_ = 1;
    bool roofHoverErasing_ = false;
    // The foundation's price and refusal, asked for as the rectangle is dragged.
    struct FoundationQuote {
        std::string Key;
        int Charge = 0;
        std::string Refusal;
        bool Lowers = false;
    };
    std::optional<std::string> foundationQuoteKey_, foundationQuoteRequest_, foundationQuoteRequestKey_, foundationBrushKey_;
    std::optional<std::pair<std::string, Base::Json>> queuedFoundationQuote_;
    std::optional<FoundationQuote> foundationQuote_;
    bool housePriceShown_ = false;
    std::optional<int> lastWallpaperCursorDirection_;
    Uint64 lastBuildRefusal_ = 0;
    std::set<std::string> pendingArchitecture_;  // requests whose answer may be a refusal
    std::optional<std::string> wallScaffoldKey_, wallScaffoldRequest_;
    std::optional<std::optional<Base::Json>> queuedWallScaffold_;  // outer: something is waiting; inner: null clears
    std::optional<CGPoint> buildRefusalPoint_;
    // What the build preview was last made for, so that it is only made again when that changes.
    std::optional<std::tuple<float, float, long long, int, int>> builtPreviewFor_;
};

}  // namespace SimsSDL
