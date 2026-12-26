// LiveController.BuyBuild.cs and the parts of the other LiveController files that place objects: buy and build mode,
// the held object's preview, buying, moving, selling, the build cursor, and the build tools for walls, floors and
// wallpaper, terrain, pools, foundations and roofs (the roofs in LiveController.Roofs.cpp). Plugin catalog tabs are not ported.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <random>
#include <filesystem>
#include <set>

#include "Base/File.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsSDL/Core/WallpaperBrush.hpp"
#include "SimsSDL/LiveController.hpp"

namespace SimsSDL {

namespace {

int Whole(const Base::Json& object, std::string_view name, int fallback = 0) {
    const auto* value = object.Find(name);
    return value && value->kind() == Base::Json::Kind::Number ? value->TryInt32().value_or(fallback) : fallback;
}

bool Flag(const Base::Json& object, std::string_view name) {
    const auto* value = object.Find(name);
    return value && value->kind() == Base::Json::Kind::True;
}

std::string Text(const Base::Json& object, std::string_view name) {
    const auto* value = object.Find(name);
    return value && value->IsString() ? value->GetString() : std::string();
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return c < 128 ? static_cast<char>(std::tolower(c)) : static_cast<char>(c); });
    return text;
}

// The picture of the object in hand; empty if it cannot be loaded.
UIImage LoadDisposePreview(const Base::Json& reference, const std::string& root) {
    const std::filesystem::path file(Text(reference, "file"));
    if (file.empty() || file.filename() != file) return {};
    try {
        const SimsBitmap bitmap(Base::ReadAllBytes((std::filesystem::path(root) / file).string()));
        if (bitmap.Width() > 512 || bitmap.Height() > 512) return {};
        return CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), true);
    } catch (const std::exception&) {
        return {};
    }
}

}  // namespace

// --- the modes ---------------------------------------------------------------------------------------------------

void LiveController::EnterEditingMode(bool buy, bool allowDuringDialog) {
    if ((!allowDuringDialog && blockingDialog_) || awayLocked_ || emergencyLocked_) return;
    DismissMenu();
    if (ui_.OptionsMode)
        CloseOptionsOverlay();  // the speed to go back to is already kept
    else if (!ui_.BuyMode && !ui_.BuildMode)
        resumeSpeed_ = speed_;
    ui_.BuildMode = !buy;
    ui_.BuyMode = buy;
    ui_.PanelMinimized = false;
    ui_.CatalogPopup().Hover(std::nullopt, ui_.CurrentUptime());
    ui_.CatalogPopup().ShowPlacementError(std::nullopt);
    ui_.Gameplay().SetHoveredPeopleTip(std::nullopt);
    bridge_.Send("view", Base::Json::Object({{"editing", true}}));
    // The game stands still while the lot is edited.
    bridge_.Send("speed", Base::Json::Object({{"value", 0}}));
    speed_ = 0;
}

void LiveController::ActivateBuyMode(bool allowDuringDialog) {
    EnterEditingMode(true, allowDuringDialog);
    if (!ui_.BuyMode) return;
    CancelHeldEditSelection();
    ui_.Buy().ClearCategory(0);
    RequestCatalog(0);
}

void LiveController::ActivateBuildMode() {
    CancelHeldEditSelection();
    EnterEditingMode(false, false);
    if (!ui_.BuildMode) return;
    pendingCatalog_.clear();
    pendingBuildCatalog_.clear();
    ui_.Buy().ClearPage();
    ui_.Build().ChangeKind(BuildCatalogPage::CatalogKind::Floor);
    RequestBuildCatalog(0);
}

void LiveController::LeaveEditingMode() {
    DismissMenu();
    CancelHeldEditSelection();
    ClearBuildCursor();
    wallStroke_.reset();
    floorStroke_.reset();
    wallpaperStroke_.reset();
    wallBrush_.reset();
    CancelRoofStroke();
    ClearRoofSelection();
    CancelTerrainStroke();
    ForgetFoundationQuote();
    FinishWallScaffold(false);
    ClearFloorBrush();
    renderer_.UpdateWallBrush(std::nullopt);
    ShowBuildRefusal(std::nullopt);
    ui_.BuyMode = false;
    ui_.BuildMode = false;
    ui_.PanelMinimized = false;
    pendingCatalog_.clear();
    pendingBuildCatalog_.clear();
    ui_.Buy().ClearPage();
    ui_.Build().Clear();
    ui_.Build().ClearHover();
    ui_.Buy().Hover(std::nullopt);
    ui_.CatalogPopup().Hover(std::nullopt, ui_.CurrentUptime());
    ui_.CatalogPopup().ShowPlacementError(std::nullopt);
    ui_.Gameplay().SetHoveredPeopleTip(std::nullopt);
    bridge_.Send("view", Base::Json::Object({{"editing", false}}));
    if (resumeSpeed_ > 0) SendSpeed(resumeSpeed_);
}

// A lot without a household is only there to be furnished and built on.
void LiveController::EnsureSimlessEditingMode() {
    if (simless_ && !ui_.BuyMode && !ui_.BuildMode && !ui_.OptionsMode && renderer_.Scene() && SceneReady() &&
        canvas_.X > 1)
        ActivateBuyMode(true);
}

void LiveController::BrowseBuyCatalog() {
    if (blockingDialog_) return;
    if (!ui_.BuyMode)
        ActivateBuyMode();
    else if (!simless_)
        LeaveEditingMode();
}

void LiveController::BrowseBuildCatalog() {
    if (blockingDialog_) return;
    if (!ui_.BuildMode)
        ActivateBuildMode();
    else if (!simless_)
        LeaveEditingMode();
}

// --- the catalog -------------------------------------------------------------------------------------------------

void LiveController::RequestCatalog(int offset) {
    const auto& buy = ui_.Buy();
    auto parameters = Base::Json::Object({{"category", buy.Category()},
                                          {"offset", offset},
                                          {"count", OriginalBuyLayout::Capacity(MenuFrame().Logical())}});
    if (buy.RoomMode()) parameters.Set("room", buy.Room());
    if (buy.FunctionSubSorting()) parameters.Set("subsort", buy.FunctionSubsort());
    pendingCatalog_ = bridge_.Send("catalogPage", std::move(parameters));
}

const char* BuildCatalogKindRawValue(BuildCatalogPage::CatalogKind kind) {
    using Kind = BuildCatalogPage::CatalogKind;
    switch (kind) {
        case Kind::Floor: return "floor";
        case Kind::Wall: return "wall";
        case Kind::WallStyle: return "wallStyle";
        case Kind::Water: return "water";
        case Kind::Roof: return "roof";
        case Kind::Foundation: return "foundation";
    }
    return "floor";
}

void LiveController::RequestBuildCatalog(int offset) {
    const auto& build = ui_.Build();
    const int count = !build.ObjectTool() && build.Kind() == BuildCatalogPage::CatalogKind::Roof
                          ? OriginalBuildOverlay::RoofCapacity(MenuFrame().Logical())
                          : OriginalBuildLayout::Capacity(MenuFrame().Logical());
    std::optional<int> objectCategory;
    if (build.ObjectTool())
        objectCategory = OriginalBuildObjectToolExtensions::Category(*build.ObjectTool());
    else if (RoofToolShowsRoofs() && DormerChosen())
        objectCategory = OriginalBuildObjectToolExtensions::Category(OriginalBuildObjectTool::Window);
    if (objectCategory) {
        pendingBuildCatalog_ = bridge_.Send(
            "catalogPage", Base::Json::Object({{"category", *objectCategory}, {"offset", offset}, {"count", count}}));
    } else {
        pendingBuildCatalog_ = bridge_.Send(
            "buildCatalogPage",
            Base::Json::Object({{"kind", BuildCatalogKindRawValue(build.Kind())}, {"offset", offset}, {"count", count}}));
    }
}

// A press on the build panel: a tool, a page, a pattern or an object to hold.
void LiveController::PressBuildPanel(CGPoint point, CGSize canvas) {
    auto& build = ui_.Build();
    const auto action = build.ActionAt(point, canvas);
    if (!action) return;
    using Kind = OriginalBuildOverlay::Action::Kind;
    switch (action->What) {
        case Kind::Page: RequestBuildCatalog(action->Offset); break;
        case Kind::Select:
            CancelHeldEditSelection();
            build.Choose(action->Id);
            if (build.Kind() == BuildCatalogPage::CatalogKind::Roof)
                bridge_.Send("roof", Base::Json::Object({{"style", static_cast<int>(action->Id)}}));
            if (pointer_) UpdateBuildPreview(*pointer_);
            break;
        case Kind::FoundationHeight: build.FoundationHeightIndex = action->Index; break;
        case Kind::FoundationMode:
            build.FoundationModeIndex = action->Index;
            floorBrush_.reset();
            ForgetFoundationQuote();
            ShowBuildRefusal(std::nullopt);
            break;
        case Kind::RoofAuto: ChooseAutoRoof(action->Index); break;
        case Kind::RoofTrim: ChooseRoofTrim(action->Index); break;
        case Kind::RoofDraw: ChooseRoofDrawShape(action->Index); break;
        case Kind::RoofPitch:
            if (RoofPieceSelected()) {
                EditSelectedRoof("pitch", action->Pitch);
                break;
            }
            build.SelectedRoofPitch = action->Pitch;
            bridge_.Send("roof", Base::Json::Object({{"pitch", action->Pitch}}));
            break;
        case Kind::Terrain:
        case Kind::TerrainMode: {
            DismissMenu();
            CancelHeldEditSelection();
            build.ChangeTerrainMode(action->What == Kind::Terrain ? TerrainBrushMode::Raise : action->Mode);
            ClearBuildCursor();
            ClearFloorBrush();
            if (ViewLevel() != 1 || RoofsVisible()) {
                SelectStory(1, false);
            } else {
                bridge_.Send("view", Base::Json::Object({{"editing", true}, {"doorWindowTool", false}, {"wallpaperTool", false}}));
            }
            break;
        }
        case Kind::SelectObject:
            if (RoofToolShowsRoofs()) {
                ChooseDormerWindow(action->Guid);
                break;
            }
            ClearBuildCursor();
            ClearFloorBrush();
            if (!HoldBuildObject(action->Guid)) break;
            bridge_.Send("cursorObjectCreated");
            break;
        case Kind::Kind: {
            const auto catalog = action->Catalog;
            CancelRoofStroke();
            ClearRoofSelection();
            DismissMenu();
            CancelHeldEditSelection();
            ClearBuildCursor();
            wallpaperStroke_.reset();
            ClearFloorBrush();
            const bool leavingRoof = build.Kind() == BuildCatalogPage::CatalogKind::Roof &&
                                     catalog != BuildCatalogPage::CatalogKind::Roof;
            const int grounded = catalog == BuildCatalogPage::CatalogKind::Water ||
                                         catalog == BuildCatalogPage::CatalogKind::Foundation
                                     ? 1
                                 : leavingRoof ? levelBeforeRoofTool_.value_or(ViewLevel())
                                               : ViewLevel();
            if (catalog == BuildCatalogPage::CatalogKind::Roof) {
                // The roof tool looks at the roofs from the top storey.
                if (build.Kind() != BuildCatalogPage::CatalogKind::Roof) levelBeforeRoofTool_ = ViewLevel();
                pending_.Roofs = true;
                pending_.WallMode = "up";
                auto parameters = Base::Json::Object({{"visible", true}, {"doorWindowTool", false}});
                const int stories = renderer_.StoryCount();
                if (stories > 1) {
                    pending_.Level = stories;
                    parameters.Set("level", stories);
                }
                SendView("roofs", std::move(parameters));
            } else if (grounded != ViewLevel()) {
                build.ChangeKind(catalog);
                SelectStory(grounded, false);
            } else if (RoofsVisible()) {
                pending_.Roofs = false;
                SendView("roofs", Base::Json::Object({{"visible", false}, {"doorWindowTool", false}}));
            }
            build.ChangeKind(catalog);
            RequestBuildCatalog(0);
            break;
        }
        case Kind::ObjectTool: {
            const auto tool = action->Tool;
            DismissMenu();
            CancelHeldEditSelection();
            const bool doorWindow = tool == OriginalBuildObjectTool::Door || tool == OriginalBuildObjectTool::Window;
            const bool category = OriginalBuildObjectToolExtensions::Category(tool).has_value();
            if (doorWindow && RoofsVisible()) {
                pending_.Roofs = false;
                pending_.WallMode = "up";
                SendView("walls", Base::Json::Object({{"mode", "up"}, {"doorWindowTool", true}}));
            } else if (doorWindow) {
                bridge_.Send("view", Base::Json::Object({{"editing", true}, {"doorWindowTool", true}}));
            } else if (tool == OriginalBuildObjectTool::Plants && ViewLevel() != 1) {
                SelectStory(1, false);
            } else if (tool == OriginalBuildObjectTool::Stairs && renderer_.Scene() &&
                       renderer_.Scene()->Stories.value_or(2) > 1 && (ViewLevel() < 2 || RoofsVisible())) {
                SelectStory(std::max(2, ViewLevel()), false);
            } else if (!category) {
                if (RoofsVisible()) {
                    pending_.Roofs = false;
                    SendView("roofs", Base::Json::Object({{"visible", false},
                                                          {"doorWindowTool", false},
                                                          {"wallpaperTool", false}}));
                } else {
                    bridge_.Send("view", Base::Json::Object({{"editing", true},
                                                             {"doorWindowTool", false},
                                                             {"wallpaperTool", false}}));
                }
            }
            build.ChangeObjectTool(tool);
            ui_.Buy().ClearCategory(OriginalBuildObjectToolExtensions::Category(tool).value_or(0));
            pendingBuildCatalog_.clear();
            if (category) RequestBuildCatalog(0);
            break;
        }
        case Kind::History: {
            const auto* state = ui_.Gameplay().State();
            if (!(action->Undo ? state && state->CanUndo.value_or(false) : state && state->CanRedo.value_or(false))) break;
            DismissMenu();
            const auto selected = build.Selected();
            if (selected) build.Choose(*selected);
            bridge_.Send(action->Undo ? "undo" : "redo");
            break;
        }
    }
}

void LiveController::PressModePanel(CGPoint point, CGSize canvas) {
    if (blockingDialog_) return;
    if (ui_.OptionsMode) return PressOptionsPanel(point, canvas);
    if (ui_.ShowsDisposePanel() && LiveUI::DisposePanelRect(canvas).Contains(point)) return SellHeldObject();
    if (ui_.BuildMode && !(ui_.ShowsDisposePanel() && point.X >= 220)) return PressBuildPanel(point, canvas);
    if (!ui_.BuyMode || (ui_.ShowsDisposePanel() && point.X >= 220)) return;
    auto& buy = ui_.Buy();
    const auto action = buy.ActionAt(point, canvas);
    if (!action) return;

    using Kind = OriginalBuyOverlay::Action::Kind;
    if (action->What == Kind::Select) {
        if (buy.Item(action->Guid)) HoldCatalogObject(action->Guid);
        return;
    }
    if (action->What == Kind::Page) return RequestCatalog(action->Value);

    CancelHeldEditSelection();
    switch (action->What) {
        case Kind::Category: buy.ClearCategory(action->Value); break;
        case Kind::FunctionCategory: buy.ClearFunctionCategory(action->Value); break;
        case Kind::FunctionSubsort: buy.ClearFunctionSubsort(action->Value); break;
        case Kind::FunctionBack: buy.LeaveFunctionSubsort(); break;
        case Kind::Room: buy.ClearRoom(action->Value); break;
        case Kind::SubSort: buy.ClearSubSort(action->Value); break;
        case Kind::Back: buy.LeaveSubSort(); break;
        default: break;
    }
    RequestCatalog(0);
}

// The tooltip and the card of what the pointer is on in the catalog.
void LiveController::HoverCatalog(CGPoint point, CGSize canvas, bool suppress) {
    if (ui_.OptionsMode) {
        if (suppress)
            ui_.OptionsPanel().ClearHover();
        else
            ui_.OptionsPanel().Hover(point, canvas);
        return;
    }
    if (ui_.BuildMode) {
        auto& build = ui_.Build();
        const bool overDispose = ui_.ShowsDisposePanel() && LiveUI::DisposePanelRect(canvas).Contains(point);
        const bool here = !suppress && !overDispose;
        build.Hover(here ? std::optional(point) : std::nullopt);
        const auto* state = ui_.Gameplay().State();
        if (here)
            if (const auto tip = build.ToolTipAt(point, canvas, state && state->CanUndo.value_or(false),
                                                 state && state->CanRedo.value_or(false)))
                ui_.Gameplay().SetHoveredPeopleTip(OriginalGameplayOverlay::TipAnchor{tip->first, tip->second});
        const auto popup = here ? build.PopupAt(point, canvas) : std::nullopt;
        if (popup)
            ui_.CatalogPopup().Hover(popup->Item, ui_.CurrentUptime(), popup->Icon, popup->AnchorMidX);
        else
            ui_.CatalogPopup().Hover(std::nullopt, ui_.CurrentUptime());
        return;
    }
    auto& buy = ui_.Buy();
    const bool overDispose = ui_.ShowsDisposePanel() && LiveUI::DisposePanelRect(canvas).Contains(point);
    const bool here = ui_.BuyMode && !suppress && !overDispose;
    buy.Hover(here ? std::optional(point) : std::nullopt);
    if (here)
        if (const auto tip = buy.ToolTipAt(point, canvas))
            ui_.Gameplay().SetHoveredPeopleTip(OriginalGameplayOverlay::TipAnchor{tip->first, tip->second});
    const auto popup = here ? buy.PopupAt(point, canvas) : std::nullopt;
    if (popup)
        ui_.CatalogPopup().Hover(popup->Item, ui_.CurrentUptime(), popup->Icon, popup->AnchorMidX);
    else
        ui_.CatalogPopup().Hover(std::nullopt, ui_.CurrentUptime());
}

void LiveController::SyncDisposePanel(std::optional<bool> markDirty) {
    const auto& target = selection_.Target();
    if (!target || !target->IsPlaced || !target->PlacedObject) {
        ui_.DisposePanel.reset();
        pendingDisposePreview_.reset();
        return;
    }
    const auto& object = *target->PlacedObject;
    const auto meta = placedMeta_.find(object.Id);
    LiveUI::DisposePanelState next;
    next.ObjectID = object.Id;
    next.Sellable = object.Sellable;
    if (meta != placedMeta_.end()) {
        next.CatalogName = meta->second.CatalogName;
        next.ResaleValue = meta->second.ResaleValue;
        next.BuildModeType = meta->second.BuildModeType;
    } else if (object.CatalogCategory) {
        next.BuildModeType = std::max(0, *object.CatalogCategory - 7);
    }
    if (ui_.DisposePanel && ui_.DisposePanel->ObjectID == object.Id) next.Preview = ui_.DisposePanel->Preview;
    const bool havePreview = static_cast<bool>(next.Preview.Texture);
    ui_.DisposePanel = std::move(next);

    const bool asked = pendingDisposePreview_ && pendingDisposePreview_->second == object.Id;
    if (!markDirty && (havePreview || asked)) return;
    const auto request = bridge_.Send(
        "cursorObjectCreated", Base::Json::Object({{"objectID", object.Id}, {"dirty", markDirty.value_or(false)}}));
    pendingDisposePreview_ = std::pair{request, object.Id};
}

void LiveController::SellHeldObject() {
    const auto target = selection_.Target();
    if (!ObjectEditing() || speed_ != 0 || blockingDialog_ || !target || !target->IsPlaced || !target->PlacedObject ||
        !target->PlacedObject->Sellable)
        return;
    bridge_.Send("sellObject", Base::Json::Object({{"objectID", target->PlacedObject->Id}}));
    CancelHeldEditSelection();
}

void LiveController::DeleteOrCancelHeldObject() {
    if (!ObjectEditing() || speed_ != 0 || blockingDialog_ || !selection_.Target()) return;
    if (selection_.Target()->IsPlaced)
        SellHeldObject();
    else
        CancelHeldEditSelection();
}

// What is chosen decides whether a click works on objects or on the architecture.
bool LiveController::ObjectEditing() const {
    if (ui_.BuyMode) return true;
    if (!ui_.BuildMode) return false;
    const auto& build = ui_.Build();
    return build.ObjectTool() || build.SelectedObjectGUID() || selection_.Target() ||
           (!build.TerrainMode() && !build.Selected() &&
            (build.Kind() == BuildCatalogPage::CatalogKind::WallStyle || build.Kind() == BuildCatalogPage::CatalogKind::Water));
}

bool LiveController::BuildToolsReady() const {
    return ui_.BuildMode && !ui_.Build().ObjectTool() && !ui_.Build().SelectedObjectGUID() && !selection_.Target() &&
           speed_ == 0 && !blockingDialog_;
}

bool LiveController::WallpaperToolActive() const {
    return BuildToolsReady() && !ui_.Build().TerrainMode() && ui_.Build().Kind() == BuildCatalogPage::CatalogKind::Wall;
}

std::optional<GroundTile> LiveController::CutawayTileAt(Base::Vector2 point) {
    if (WallpaperToolActive()) {
        const auto wall = renderer_.WallAt(point, canvas_);
        if (wall && wall->EdgeBit() && wall->Level == ViewLevel()) {
            if (const auto* scene = renderer_.Scene()) {
                const auto [x, y] = WallpaperBrush::ViewerSideTile(wall->X, wall->Y, *wall->EdgeBit(), *scene);
                return GroundTile(x, y);
            }
            return GroundTile(wall->X, wall->Y);
        }
    }
    return renderer_.GroundTileAt(point, canvas_);
}

bool LiveController::CanEditBuildObject(const EditableLotObject& object) const {
    if (!ui_.BuildMode) return true;
    const auto& build = ui_.Build();
    if (const auto tool = build.ObjectTool())
        return *tool == OriginalBuildObjectTool::Hand ||
               object.CatalogCategory == OriginalBuildObjectToolExtensions::Category(*tool);
    switch (build.Kind()) {
        case BuildCatalogPage::CatalogKind::WallStyle: return object.CatalogCategory == 13;
        case BuildCatalogPage::CatalogKind::Water: return object.CatalogCategory == 14;
        default: return false;
    }
}

std::optional<std::pair<int, int>> LiveController::CatalogItemInfo(std::uint32_t guid) const {
    if (const auto* item = ui_.Buy().Item(guid)) return std::pair{item->Price, item->Category};
    const auto& build = ui_.Build();
    if (const auto& page = build.ObjectPage())
        for (const auto& item : page->Items)
            if (item.Guid == guid) return std::pair{item.Price, item.Category};
    if (const auto& page = build.Page())
        for (const auto& item : page->Items)
            if (item.Guid == guid) return std::pair{item.Price, 13};
    return std::nullopt;
}

// The Choose of LiveUI.ChooseCatalogObject for a build page.
bool LiveController::HoldBuildObject(std::uint32_t guid) {
    auto& build = ui_.Build();
    build.ChooseObject(guid);
    if (build.SelectedObjectGUID() != guid) return false;
    CancelHeldEditSelection();
    build.ChooseObject(guid);
    selection_.ChooseCatalog(guid);
    if (pointer_) UpdatePlacement(*pointer_);
    return true;
}

// Called every frame, after the messages.
void LiveController::UpdateEditing() {
    const auto& held = selection_.Target();
    ui_.CatalogSelected = held && held->IsCatalog() ? std::optional(held->CatalogGuid) : std::nullopt;
    renderer_.ShowsPlacement = ui_.BuyMode || ui_.BuildMode;
    renderer_.ShowsGhost = ObjectEditing();
    renderer_.ShowsBuildCursor = ui_.BuildMode && !ObjectEditing() && desiredBuildCursor_.has_value();
    // Follows what moves under a still pointer: the camera, the scene and the held object's direction.
    if (placementAnchor_) {
        UpdatePlacement(placementAnchor_->first);
    } else if (pointer_) {
        // The build tools' preview is made again only when the pointer, the scene or the tool has changed. (The
        // roof tool erases while Ctrl is held, so that is part of the key.)
        if (ui_.BuildMode && !ObjectEditing()) {
            const auto& build = ui_.Build();
            const int tool = static_cast<int>(build.Kind()) * 1000 + build.Selected().value_or(0) +
                             (build.TerrainMode() ? 100000 * (1 + static_cast<int>(*build.TerrainMode())) : 0);
            const auto key = std::tuple{pointer_->X, pointer_->Y, sceneRevision_, tool,
                                        (ShiftHeld() ? 1 : 0) + (DeleteHeld() ? 2 : 0) + (wallStroke_ ? 4 : 0) +
                                            (roofStroke_ ? 8 : 0) + (terrainStrokeMode_ ? 16 : 0) +
                                            32 * (build.RoofDrawShape + 8 * build.FoundationModeIndex)};
            if (builtPreviewFor_ == key) return;
            builtPreviewFor_ = key;
        } else {
            builtPreviewFor_.reset();
        }
        UpdatePlacement(*pointer_);
    }
}

// What a state says about what can be edited.
void LiveController::ApplyEditingState(const Base::Json& state) {
    if (simless_) {
        awayLocked_ = emergencyLocked_ = false;
    } else {
        if (const auto* away = state.Find("away")) awayLocked_ = away->kind() == Base::Json::Kind::True;
        if (const auto* emergency = state.Find("emergencyBuyBuildLocked"))
            emergencyLocked_ = emergency->kind() == Base::Json::Kind::True;
        if ((awayLocked_ || emergencyLocked_) && (ui_.BuyMode || ui_.BuildMode)) LeaveEditingMode();
    }

    auto level1 = BuildableArea::Create(state);
    auto level2 = BuildableArea::Create(state, "buildableLevel2");
    if (level1 || level2) {
        if (level1) buildable_ = std::move(level1);
        if (level2) buildableLevel2_ = std::move(level2);
        renderer_.SetBuildableAreas(buildable_, buildableLevel2_);
    }

    const auto* objects = state.Find("objects");
    if (!objects || !objects->IsArray()) return;
    editableObjects_.clear();
    objectNames_.clear();
    placedMeta_.clear();
    for (const auto& entry : objects->Items()) {
        const int id = Whole(entry, "id");
        if (id == 0 || Flag(entry, "avatar")) continue;
        const auto* guid = entry.Find("guid");
        const auto* category = entry.Find("catalogCategory");
        const auto* master = entry.Find("multiTileMasterID");
        EditableLotObject object;
        object.Id = id;
        object.Guid = guid ? static_cast<std::uint32_t>(guid->TryInt64().value_or(0)) : 0;
        object.Level = Whole(entry, "level", 1);
        object.Direction = Whole(entry, "direction");
        object.Movable = Flag(entry, "movable");
        object.Sellable = Flag(entry, "sellable");
        if (category && category->kind() == Base::Json::Kind::Number) object.CatalogCategory = category->TryInt32();
        if (master && master->kind() == Base::Json::Kind::Number) object.MultiTileMasterID = master->TryInt32();
        editableObjects_.push_back(object);
        objectNames_.emplace_back(id, Text(entry, "name"));
        const int buildModeType =
            Whole(entry, "buildModeType",
                  object.CatalogCategory ? std::max(0, *object.CatalogCategory - 7) : 0);
        placedMeta_[id] = {buildModeType, Whole(entry, "resaleValue"), Text(entry, "catalogName")};
    }
    selection_.Reconcile(editableObjects_);
    SyncDisposePanel();
}

// Answers to what is asked for here.
void LiveController::EditingResponse(const Base::Json& message) {
    const auto id = Text(message, "id");
    if (id.empty() || Text(message, "type") != "response") return;
    const auto* result = Flag(message, "ok") ? message.Find("result") : nullptr;
    if (result && !result->IsObject()) result = nullptr;
    RoofAnswered(message, Flag(message, "ok"));
    FoundationQuoteAnswered(message, Flag(message, "ok"));

    try {
        if (Text(message, "operation") == "moveObject") {
            // The scene with the object in its new place comes with this message and is loaded before the next frame.
            if (Flag(message, "ok"))
                CancelHeldEditSelection();
            else if (pointer_)
                UpdatePlacement(*pointer_);
        } else if (pendingDisposePreview_ && id == pendingDisposePreview_->first) {
            const int object = pendingDisposePreview_->second;
            pendingDisposePreview_.reset();
            const auto* preview = result ? result->Find("preview") : nullptr;
            if (preview && preview->IsObject() && ui_.DisposePanel && ui_.DisposePanel->ObjectID == object)
                ui_.DisposePanel->Preview = LoadDisposePreview(*preview, renderer_.SceneRoot());
        } else if (id == pendingBuildCatalog_) {
            pendingBuildCatalog_.clear();
            if (result && ui_.BuildMode && renderer_.Scene()) {
                auto& build = ui_.Build();
                const bool objectPage = result->Find("category") != nullptr;
                const bool roofPanel = !build.ObjectTool() && build.Kind() == BuildCatalogPage::CatalogKind::Roof;
                if (roofPanel && objectPage != DormerChosen()) {
                    RequestBuildCatalog(0);
                } else if (roofPanel && objectPage) {
                    build.UpdateDormerWindows(BuyCatalogPage::FromJson(*result), renderer_.SceneRoot());
                } else if (objectPage) {
                    auto page = BuyCatalogPage::FromJson(*result);
                    const auto tool = build.ObjectTool();
                    if (tool && OriginalBuildObjectToolExtensions::Category(*tool) == page.Category) {
                        build.UpdateObjects(page, renderer_.SceneRoot());
                        ui_.Buy().Update(std::move(page), renderer_.SceneRoot(), true);
                    }
                } else {
                    auto page = BuildCatalogPage::FromJson(*result);
                    const auto kind = page.Kind;
                    build.Update(std::move(page), renderer_.SceneRoot());
                    if (kind == BuildCatalogPage::CatalogKind::Roof) build.Choose(ui_.RoofStyle);
                    if (kind == BuildCatalogPage::CatalogKind::Water && !build.SelectedObjectGUID()) selection_.Cancel();
                }
                if (pointer_) Hover(*pointer_);
            }
        } else if (wallScaffoldRequest_ && id == *wallScaffoldRequest_) {
            WallScaffoldAnswered(message);
        } else if (pendingArchitecture_.erase(id) > 0) {
            if (Flag(message, "ok")) {
                const auto text = BuildRefusalText(result);
                if (!text.empty()) ShowBuildRefusal(text);
            }
        } else if (id == pendingCatalog_) {
            pendingCatalog_.clear();
            if (result && ui_.BuyMode && renderer_.Scene()) {
                ui_.Buy().Update(BuyCatalogPage::FromJson(*result), renderer_.SceneRoot());
                const auto& held = selection_.Target();
                if (held && held->IsCatalog() && !ui_.Buy().Item(held->CatalogGuid)) CancelHeldEditSelection();
                if (pointer_) Hover(*pointer_);
            }
        } else if (pendingBuildCursor_ && id == pendingBuildCursor_->first) {
            const auto key = pendingBuildCursor_->second;
            pendingBuildCursor_.reset();
            checkedBuildCursor_ = key;
            if (desiredBuildCursor_ && ui_.BuildMode && key.Guid == desiredBuildCursor_->Guid &&
                key.Revision == desiredBuildCursor_->Revision) {
                const auto ghost = [&](const char* name) -> std::optional<PlacementPreview::GhostData> {
                    const auto* found = result ? result->Find(name) : nullptr;
                    if (!found || !found->IsObject()) return std::nullopt;
                    return PlacementPreview::GhostData::FromJson(*found);
                };
                renderer_.UpdateBuildCursor(ghost("ghost"));
                renderer_.UpdateWallPaintPreview(ghost("wallPreview"));
            }
            RequestBuildCursor();
        } else if (pendingPlacement_ && id == pendingPlacement_->first) {
            const auto key = pendingPlacement_->second;
            pendingPlacement_.reset();
            checkedPlacement_ = key;
            if (result && desiredPlacement_ && ObjectEditing() && key.Target == desiredPlacement_->Target &&
                key.Level == desiredPlacement_->Level && key.Orientation == desiredPlacement_->Orientation &&
                key.Revision == desiredPlacement_->Revision) {
                const auto preview = PlacementPreview::FromJson(*result);
                snappedPlacementDirection_.reset();
                if (key == *desiredPlacement_ && key.WallDirection && preview.Direction &&
                    (*preview.Direction == 1 || *preview.Direction == 4 || *preview.Direction == 16 ||
                     *preview.Direction == 64))
                    snappedPlacementDirection_ = std::pair{key, *preview.Direction};
                renderer_.UpdatePlacement(&preview);
            }
            RequestPlacement();
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "preview: %s\n", error.what());
    }
}

// --- the held object ---------------------------------------------------------------------------------------------

bool LiveController::OverPanelControls(Base::Vector2 point) {
    // A stroke goes on over the panel.
    if (floorStroke_ || wallStroke_) return false;
    return ((ui_.BuyMode || ui_.BuildMode) && point.Y >= canvas_.Y - 150.0f * Scale()) ||
           ui_.Layers.Covers({point.X, point.Y});
}

// The tile under the pointer; a door or window also takes the wall it is over.
std::optional<std::pair<GroundTile, std::optional<int>>> LiveController::ResolvePlacementTarget(
    Base::Vector2 point, const BuySelection::SelectionTarget& target) {
    const auto category = target.PlacedObject ? target.PlacedObject->CatalogCategory : std::nullopt;
    bool portal = category == 8 || category == 9 || category == 12;
    if (!target.IsPlaced)
        if (const auto info = CatalogItemInfo(target.CatalogGuid))
            portal = info->second == 8 || info->second == 9 || info->second == 12;
    if (portal) {
        if (const auto wall = renderer_.WallAt(point, canvas_);
            wall && wall->Level == ViewLevel() && !wall->Edge && wall->Direction >= 0 && wall->Direction <= 3)
            return std::pair{GroundTile{wall->X, wall->Y}, std::optional<int>(wall->Direction)};
    }
    const auto tile = renderer_.GroundTileAt(point, canvas_);
    if (!tile) return std::nullopt;
    return std::pair{*tile, std::optional<int>()};
}

void LiveController::UpdatePlacement(Base::Vector2 point) {
    if (ui_.BuildMode && !ObjectEditing()) return UpdateBuildPreview(point);
    const auto& target = selection_.Target();
    const auto resolved = target ? ResolvePlacementTarget(point, *target) : std::nullopt;

    // The error of an unaffordable item stays while it is over the lot.
    const auto info = target && target->IsCatalog() ? CatalogItemInfo(target->CatalogGuid) : std::nullopt;
    const auto* state = ui_.Gameplay().State();
    const int budget = state ? state->Budget.value_or(0) : 0;
    const bool toolRefusalShown = buildRefusalPoint_ && BuildToolsReady();
    if (!toolRefusalShown && (!info || info->first <= budget || !resolved))
        ui_.CatalogPopup().ShowPlacementError(std::nullopt);

    const auto clear = [&] {
        if (desiredPlacement_) renderer_.UpdatePlacement(nullptr);
        desiredPlacement_.reset();
        checkedPlacement_.reset();
        snappedPlacementDirection_.reset();
    };

    if (!ObjectEditing() || speed_ != 0 || blockingDialog_ || OverPanelControls(point) || !target || !resolved ||
        (target->IsPlaced && !(target->PlacedObject && target->PlacedObject->Movable))) {
        clear();
        return;
    }

    const auto [tile, wallDirection] = *resolved;
    if (wallDirection) {
        const int primary = *wallDirection == 1 ? 1 : *wallDirection == 2 ? 4 : *wallDirection == 3 ? 16 : 64;
        const int opposite = *wallDirection == 1 ? 16 : *wallDirection == 2 ? 64 : *wallDirection == 3 ? 1 : 4;
        if (selection_.Direction() != primary && selection_.Direction() != opposite) {
            const bool flip = desiredPlacement_ && desiredPlacement_->WallDirection == wallDirection &&
                              desiredPlacement_->Direction == primary;
            selection_.SetDirection(flip ? opposite : primary);
        }
    }

    const auto* scene = renderer_.Scene();
    if (!scene) return;
    const PlacementKey key{*target,         tile.X,          tile.Y,      selection_.Direction(), sceneRevision_,
                           ViewLevel(),     scene->Camera(), wallDirection};
    if (!desiredPlacement_ || !(*desiredPlacement_ == key)) {
        snappedPlacementDirection_.reset();
        if (desiredPlacement_ && (!(desiredPlacement_->Target == key.Target) || desiredPlacement_->Level != key.Level ||
                                  desiredPlacement_->Orientation != key.Orientation))
            renderer_.UpdatePlacement(nullptr);
    }
    desiredPlacement_ = key;
    RequestPlacement();
}

void LiveController::RequestPlacement() {
    if (pendingPlacement_ || !desiredPlacement_ || desiredPlacement_ == checkedPlacement_) return;
    const auto& key = *desiredPlacement_;
    // GroundTile.PlacementX/Y: the server counts in sixteenths of a tile and takes the middle.
    auto parameters = Base::Json::Object({{"x", key.X * 16 + 8},
                                          {"y", key.Y * 16 + 8},
                                          {"level", key.Level},
                                          {"direction", key.Direction}});
    if (key.WallDirection) parameters.Set("wallDirection", *key.WallDirection);
    if (key.Target.IsPlaced && key.Target.PlacedObject)
        parameters.Set("objectID", key.Target.PlacedObject->Id);
    else
        parameters.Set("guid", key.Target.CatalogGuid);
    pendingPlacement_ = std::pair{bridge_.Send("previewObject", std::move(parameters)), key};
}

std::optional<LiveController::HeldPlacement> LiveController::HeldPlacementAt(Base::Vector2 point) {
    const auto& target = selection_.Target();
    if (!ObjectEditing() || speed_ != 0 || blockingDialog_ || OverPanelControls(point) || !target) return std::nullopt;
    const auto resolved = ResolvePlacementTarget(point, *target);
    if (!resolved) return std::nullopt;
    const auto [tile, wallDirection] = *resolved;
    int direction = selection_.Direction();
    if (wallDirection) {
        const auto& snapped = snappedPlacementDirection_;
        if (snapped && snapped->first.Target == *target && snapped->first.X == tile.X && snapped->first.Y == tile.Y &&
            snapped->first.WallDirection == wallDirection) {
            direction = snapped->second;
        } else {
            const int primary = *wallDirection == 1 ? 1 : *wallDirection == 2 ? 4 : *wallDirection == 3 ? 16 : 64;
            const int opposite = *wallDirection == 1 ? 16 : *wallDirection == 2 ? 64 : *wallDirection == 3 ? 1 : 4;
            if (direction != primary && direction != opposite) direction = primary;
        }
    }
    return HeldPlacement{tile, ViewLevel(), direction, wallDirection};
}

void LiveController::HoldCatalogObject(std::uint32_t guid) {
    CancelHeldEditSelection();
    selection_.ChooseCatalog(guid);
    if (pointer_) UpdatePlacement(*pointer_);
}

void LiveController::RotateHeld(int steps) {
    if (!ObjectEditing() || !selection_.Target() || blockingDialog_) return;
    selection_.Rotate(steps);
    snappedPlacementDirection_.reset();
    if (pointer_) UpdatePlacement(*pointer_);
}

bool LiveController::CancelHeldEditSelection() {
    const auto& build = ui_.Build();
    const bool hasBuildObject = ui_.BuildMode && build.SelectedObjectGUID();
    const bool hasBuildPattern =
        ui_.BuildMode && build.Selected() && build.Kind() != BuildCatalogPage::CatalogKind::Roof;
    if (!selection_.Target() && !hasBuildObject && !hasBuildPattern) return false;
    placementAnchor_.reset();
    if (hasBuildObject || hasBuildPattern) ui_.Build().CancelSelection();
    selection_.Cancel();
    ui_.CatalogSelected.reset();
    SyncDisposePanel();
    ui_.CatalogPopup().ShowPlacementError(std::nullopt);
    renderer_.UpdatePlacement(nullptr);
    desiredPlacement_.reset();
    checkedPlacement_.reset();
    snappedPlacementDirection_.reset();
    ClearBuildCursor();
    ClearFloorBrush();
    if (ui_.BuildMode && pointer_) UpdateBuildPreview(*pointer_);
    return true;
}

// A press in buy or build mode: a held object can be turned by dragging; with none, one on the lot is picked up.
void LiveController::EditingPress(Base::Vector2 point) {
    if (speed_ != 0 || blockingDialog_ || OverPanelControls(point)) return;
    if (ui_.BuildMode) {
        const bool deleting = DeleteHeld(), shift = ShiftHeld();
        if (deleting && DeleteBuildObject(point)) return;
        // A held object is turned by dragging, as in buy mode (below).
        if (!selection_.Target()) {
            if (((shift || RaisingHouse()) && FillRoom(point, deleting)) || StartTerrainStroke(point) ||
                StartRoofStroke(point, deleting) || StartWallStroke(point, shift, deleting) ||
                StartWallpaperStroke(point, deleting) || StartFloorStroke(point, deleting))
                return;
        }
    }
    if (!ObjectEditing()) return;
    if (selection_.Target()) {
        if (const auto tile = renderer_.GroundTileAt(point, canvas_)) placementAnchor_ = std::pair{point, *tile};
        return;
    }
    EditObject(point);
}

void LiveController::EditingDrag(Base::Vector2 point) {
    if (!placementAnchor_) {
        if (ui_.BuildMode) {
            UpdateTerrainStroke(point);
            UpdateWallpaperStroke(point);
            UpdateBuildPreview(point);
        }
        return;
    }
    const auto& [anchor, from] = *placementAnchor_;
    if (const auto tile = renderer_.GroundTileAt(point, canvas_)) selection_.Face(tile->X - from.X, tile->Y - from.Y);
    UpdatePlacement(anchor);
}

void LiveController::EditingRelease(Base::Vector2 point) {
    if (!placementAnchor_) {
        FinishTerrainStroke(point);
        FinishRoofStroke(point);
        FinishWallStroke(point);
        FinishWallpaperStroke();
        FinishFloorStroke(point);
        return;
    }
    const auto anchor = placementAnchor_->first;
    placementAnchor_.reset();
    EditObject(anchor);
    UpdatePlacement(point);
}

// Puts down what is held, buying or moving it, or picks up what is under the pointer.
void LiveController::EditObject(Base::Vector2 point) {
    if (!ObjectEditing() || speed_ != 0 || blockingDialog_ || OverPanelControls(point)) return;

    if (const auto target = selection_.Target()) {
        const auto held = HeldPlacementAt(point);
        if (!held) return;
        // The server counts in sixteenths of a tile and takes the middle.
        auto parameters = Base::Json::Object({{"x", held->Tile.X * 16 + 8},
                                              {"y", held->Tile.Y * 16 + 8},
                                              {"level", held->Level},
                                              {"direction", held->Direction}});
        if (!target->IsPlaced) {
            const auto info = CatalogItemInfo(target->CatalogGuid);
            const auto* state = ui_.Gameplay().State();
            if (info && info->first <= (state ? state->Budget.value_or(0) : 0)) {
                parameters.Set("guid", target->CatalogGuid);
                bridge_.Send("buyObject", std::move(parameters));
            } else {
                ui_.CatalogPopup().ShowPlacementError(ui_.Strings.InsufficientFunds(),
                                                      {point.X / Scale(), point.Y / Scale()});
            }
        } else if (target->PlacedObject && target->PlacedObject->Movable) {
            parameters.Set("objectID", target->PlacedObject->Id);
            bridge_.Send("moveObject", std::move(parameters));
        }
        return;
    }

    const auto id = renderer_.ObjectAt(point, canvas_);
    if (!id) return;
    for (const auto& object : editableObjects_) {
        const bool here = object.Level == ViewLevel() ||
                          (object.MultiTileMasterID.value_or(0) != 0 &&
                           (object.CatalogCategory == 10 || object.CatalogCategory == 12));
        if (object.Id != *id || !here || !CanEditBuildObject(object)) continue;
        selection_.ChooseObject(object);
        SyncDisposePanel(object.Movable);
        return;
    }
}

// --- the build cursor --------------------------------------------------------------------------------------------

void LiveController::ShowBuildCursor(BuildCursorKey key) {
    const auto* scene = renderer_.Scene();
    if (!scene) return;
    key.Orientation = scene->Camera();
    key.Revision = sceneRevision_;
    desiredBuildCursor_ = key;
    RequestBuildCursor();
}

void LiveController::RequestBuildCursor() {
    if (pendingBuildCursor_ || !desiredBuildCursor_ || desiredBuildCursor_ == checkedBuildCursor_) return;
    const auto& key = *desiredBuildCursor_;
    auto parameters = Base::Json::Object({{"guid", key.Guid},
                                          {"graphic", key.Graphic},
                                          {"x", key.X},
                                          {"y", key.Y},
                                          {"level", key.Level},
                                          {"direction", key.Direction}});
    if (key.Centered) parameters.Set("centered", true);
    if (key.Pattern) {
        parameters.Set("pattern", static_cast<int>(*key.Pattern));
        parameters.Set("wallDirection", key.WallDirection);
        if (key.WallEdge) parameters.Set("wallEdge", *key.WallEdge);
        if (key.WallSide) parameters.Set("wallSide", *key.WallSide);
        parameters.Set("fill", key.Fill);
    }
    pendingBuildCursor_ = std::pair{bridge_.Send("buildCursor", std::move(parameters)), key};
}

void LiveController::ClearBuildCursor() {
    desiredBuildCursor_.reset();
    checkedBuildCursor_.reset();
    lastWallpaperCursorDirection_.reset();
    renderer_.UpdateFoundationSideBrush(std::nullopt, false);
    renderer_.BuildCursorTip.reset();
    renderer_.UpdateBuildCursor(std::nullopt);
    renderer_.UpdateWallPaintPreview(std::nullopt);
}

// --- the build tools ---------------------------------------------------------------------------------------------

bool LiveController::ShiftHeld() const { return (SDL_GetModState() & SDL_KMOD_SHIFT) != 0 || ScriptShiftModifier; }

bool LiveController::DeleteHeld() const {
    return (SDL_GetModState() & (SDL_KMOD_ALT | SDL_KMOD_CTRL)) != 0 || ScriptDeleteModifier;
}

void LiveController::RefuseBuild() {
    // The game's error sound is not played here; the refusals are shown as text.
    lastBuildRefusal_ = SDL_GetTicks();
}

void LiveController::SendArchitecture(Base::Json parameters) {
    pendingArchitecture_.insert(bridge_.Send("architecture", std::move(parameters)));
}

void LiveController::ClearFloorBrush() {
    if (!floorBrush_) return;
    floorBrush_.reset();
    floorBrushDeleting_ = false;
    floorBrushTexture_.reset();
    renderer_.UpdateFloorBrush(std::nullopt);
}

// A click on an object that the tool at hand deals with sells it.
bool LiveController::DeleteBuildObject(Base::Vector2 point) {
    const auto& build = ui_.Build();
    if (!ui_.BuildMode ||
        !(build.ObjectTool() || (!build.TerrainMode() && (build.Kind() == BuildCatalogPage::CatalogKind::WallStyle ||
                                                          build.Kind() == BuildCatalogPage::CatalogKind::Water))) ||
        speed_ != 0 || blockingDialog_ || OverPanelControls(point))
        return false;
    const auto id = renderer_.ObjectAt(point, canvas_);
    if (!id) return false;
    for (const auto& object : editableObjects_) {
        if (object.Id != *id) continue;
        const bool here = object.Level == ViewLevel() ||
                          (object.MultiTileMasterID.value_or(0) != 0 &&
                           (object.CatalogCategory == 10 || object.CatalogCategory == 12));
        if (!here || !CanEditBuildObject(object)) return false;
        if (!object.Sellable) return true;
        bridge_.Send("sellObject", Base::Json::Object({{"objectID", object.Id}}));
        return true;
    }
    return false;
}

std::optional<FloorTileHit> LiveController::FloorHit(Base::Vector2 point) {
    if (OverPanelControls(point)) return std::nullopt;
    if (const auto hit = renderer_.FloorHitAt(point, canvas_)) return hit;
    // The side of a foundation counts as its tile.
    if (const auto side = renderer_.FoundationSideAt(point, canvas_)) return FloorTileHit{GroundTile(side->X, side->Y), 0};
    return std::nullopt;
}

// A room is filled with the pattern in one click.
bool LiveController::FillRoom(Base::Vector2 point, bool removing) {
    const auto& build = ui_.Build();
    if (!BuildToolsReady() || build.TerrainMode() || !(removing || build.SelectedItem()) || OverPanelControls(point))
        return false;
    const auto hit = renderer_.FloorHitAt(point, canvas_);
    const auto* chosen = build.SelectedItem();
    if (build.Kind() == BuildCatalogPage::CatalogKind::Wall)
        if (const auto side = renderer_.FoundationSideAt(point, canvas_)) {
            PaintFoundationSide(*side, removing, chosen ? chosen->Id : SimsEngine::World::LotFoundation::DefaultPattern, true);
            return true;
        }
    if (IsFoundationTool()) {
        // One click raises the whole house.
        if (build.FoundationSteps() || build.FoundationBasement() || ViewLevel() != 1 || !hit) return false;
        floorStroke_.reset();
        ClearFloorBrush();
        SendArchitecture(Base::Json::Object(
            {{"command", removing ? "FOUNDATION_HOUSE_ERASE" : "FOUNDATION_HOUSE"},
             {"x", hit->Tile.X},
             {"y", hit->Tile.Y},
             {"height", build.FoundationHeight()},
             {"pattern", chosen ? static_cast<int>(chosen->Id) : static_cast<int>(SimsEngine::World::LotFoundation::DefaultPattern)},
             {"level", 1},
             {"x2", 0},
             {"y2", 0}}));
        return true;
    }
    const auto fill = BuildRoomFill::Create(build.Kind(), chosen ? chosen->Id : 0,
                                            hit ? std::optional(hit->Tile) : std::nullopt,
                                            renderer_.WallAt(point, canvas_), hit ? hit->Half : 0, removing, ViewLevel());
    if (!fill) return false;
    floorStroke_.reset();
    ClearFloorBrush();
    SendArchitecture(Base::Json::Object({{"command", fill->Command},
                                         {"x", fill->X},
                                         {"y", fill->Y},
                                         {"level", fill->Level},
                                         {"x2", 0},
                                         {"y2", 0},
                                         {"pattern", static_cast<int>(fill->Pattern)},
                                         {"style", 0},
                                         {"half", fill->Half}}));
    return true;
}

void LiveController::UpdateBuildPreview(Base::Vector2 point) {
    if (!wallStroke_ && !floorStroke_ && !roofStroke_) DismissBuildRefusal();
    if (ObjectEditing()) return UpdatePlacement(point);
    if (ui_.Build().TerrainMode()) {
        if (!terrainStrokeMode_) UpdateBuildCursor(point);
        return;
    }
    switch (ui_.Build().Kind()) {
        case BuildCatalogPage::CatalogKind::Foundation:
            ClearBuildCursor();
            UpdateFloorPreview(point);
            break;
        case BuildCatalogPage::CatalogKind::WallStyle: UpdateWallPreview(point); break;
        case BuildCatalogPage::CatalogKind::Wall:
            ClearFloorBrush();
            UpdateBuildCursor(point);
            break;
        case BuildCatalogPage::CatalogKind::Roof:
            ClearBuildCursor();
            UpdateRoofPreview(point);
            break;
        default:  // floors and water
            ClearBuildCursor();
            UpdateFloorPreview(point);
            break;
    }
}

// The pattern brush beside a wall, or the wall tool's cursor at a corner.
void LiveController::UpdateBuildCursor(Base::Vector2 point) {
    const auto& build = ui_.Build();
    const bool deleting = DeleteHeld();
    const auto terrain = build.TerrainMode();
    if (BuildToolsReady() && !OverPanelControls(point) && !terrain && build.Kind() == BuildCatalogPage::CatalogKind::Wall &&
        (deleting || build.SelectedItem())) {
        const auto [wall, slab] = WallpaperTargetAt(point);
        const auto hitTile = [&]() -> std::optional<GroundTile> {
            const auto hit = FloorHit(point);
            return hit ? std::optional(hit->Tile) : std::nullopt;
        }();
        renderer_.UpdateFoundationSideBrush(slab, deleting);
        renderer_.BuildCursorTip = point;
        int tileX = 0, tileY = 0, level = 1;
        std::optional<WallpaperBrush::Anchor> anchor;
        if (wall) {
            tileX = wall->X;
            tileY = wall->Y;
            level = wall->Level;
            anchor = WallpaperBrush::OnWall(*wall->EdgeBit(), wall->Side.value_or(0));
        } else if (slab) {
            tileX = slab->X;
            tileY = slab->Y;
            level = 1;
            anchor = WallpaperBrush::OnFoundationSide(slab->Side);
        } else if (hitTile) {
            tileX = hitTile->X;
            tileY = hitTile->Y;
            level = ViewLevel();
        } else {
            return ClearBuildCursor();
        }
        const std::optional<std::uint16_t> pattern =
            wall ? std::optional<std::uint16_t>(deleting ? std::uint16_t{0} : build.SelectedItem()->Id) : std::nullopt;
        const auto* scene = renderer_.Scene();
        const int orientation = scene ? static_cast<int>(scene->Camera()) : 0;
        int direction;
        const auto leans = anchor && scene ? WallpaperBrush::LeansLeft(*anchor, tileX, tileY, *scene) : std::nullopt;
        if (leans) {
            direction = WallpaperBrush::Direction(*leans, orientation);
            lastWallpaperCursorDirection_ = direction;
        } else {
            direction = lastWallpaperCursorDirection_.value_or(1 << (((4 - orientation) % 4) * 2));
        }
        BuildCursorKey key;
        key.Guid = 0x439u;
        key.Graphic = 2;
        key.X = tileX;
        key.Y = tileY;
        key.Level = level;
        key.Direction = direction;
        key.Centered = true;
        key.Pattern = pattern;
        key.WallDirection = wall ? wall->Direction : 0;
        key.WallEdge = wall ? wall->EdgeBit() : std::nullopt;
        key.WallSide = wall ? wall->Side : std::nullopt;
        key.Fill = ShiftHeld();
        ShowBuildCursor(key);
        return;
    }

    renderer_.UpdateFoundationSideBrush(std::nullopt, false);
    renderer_.BuildCursorTip.reset();
    // Terrain's cursor is a ring on a corner; the wall style tool shows a pen at the corner.
    if (!BuildToolsReady() || OverPanelControls(point) ||
        !(terrain || (build.Kind() == BuildCatalogPage::CatalogKind::WallStyle && !IsFoundationTool() &&
                      (build.SelectedItem() || deleting)))) {
        return ClearBuildCursor();
    }
    std::optional<LotVertex> vertex;
    if (terrain) {
        if (FloorHit(point)) vertex = renderer_.LotVertexAt(point, canvas_);
    } else {
        vertex = renderer_.WallVertexAt(point, canvas_);
    }
    if (!vertex) return ClearBuildCursor();
    BuildCursorKey key;
    key.Guid = terrain ? 0x2F39B7A6u : 0x439u;
    if (terrain)
        key.Graphic = *terrain == TerrainBrushMode::Raise ? 0 : *terrain == TerrainBrushMode::Lower ? 1
                      : *terrain == TerrainBrushMode::Grass ? 2 : 3;
    else
        key.Graphic = deleting ? 1 : ShiftHeld() ? 3 : 0;
    key.X = vertex->X;
    key.Y = vertex->Y;
    key.Level = ViewLevel();
    ShowBuildCursor(key);
}

// --- walls and fences ---

bool LiveController::StartWallStroke(Base::Vector2 point, bool rectangle, bool deleting) {
    const auto& build = ui_.Build();
    const auto* chosen = build.SelectedItem();
    if (!BuildToolsReady() || build.Kind() != BuildCatalogPage::CatalogKind::WallStyle || OverPanelControls(point)) return false;
    const std::optional<std::uint16_t> style = deleting ? std::optional<std::uint16_t>(chosen ? chosen->Id : 1)
                                                        : chosen ? std::optional(chosen->Id) : std::nullopt;
    const std::optional<std::uint16_t> pattern = deleting ? std::optional<std::uint16_t>(chosen && chosen->Pattern ? *chosen->Pattern : 0)
                                                          : chosen ? chosen->Pattern : std::nullopt;
    if (!style || !pattern) return false;
    const auto vertex = renderer_.WallVertexAt(point, canvas_);
    if (!vertex) return false;
    if (buildable_ && !buildable_->Contains(*vertex)) {
        RefuseBuild();
        return true;
    }
    WallStroke stroke;
    stroke.Start = *vertex;
    stroke.Style = *style;
    stroke.Pattern = *pattern;
    stroke.Mode = {rectangle, deleting};
    wallStroke_ = std::move(stroke);
    return true;
}

std::optional<WallBrushSelection> LiveController::WallLine(Base::Vector2 point) {
    const auto& build = ui_.Build();
    if (!BuildToolsReady() || build.Kind() != BuildCatalogPage::CatalogKind::WallStyle || !wallStroke_ ||
        (!wallStroke_->Mode.Deleting && !(build.SelectedItem() && build.SelectedItem()->Id == wallStroke_->Style)) ||
        OverPanelControls(point))
        return std::nullopt;
    auto& stroke = *wallStroke_;
    const auto vertex = renderer_.WallVertexAt(point, canvas_);
    if (!vertex) return std::nullopt;
    if (buildable_ && !buildable_->Contains(*vertex)) {
        RefuseBuild();
        return wallBrush_;
    }
    const WallStrokeMode mode{ShiftHeld(), DeleteHeld()};
    if (!(mode == stroke.Mode)) {
        if (auto previous = WallBrushSelection::Create(stroke.Start, *vertex, stroke.Mode.Rectangle, stroke.Mode.Deleting))
            stroke.Completed.push_back({*previous, stroke.Style, stroke.Pattern});
        stroke.Start = *vertex;
        stroke.Mode = mode;
    }
    return WallBrushSelection::Create(stroke.Start, *vertex, stroke.Mode.Rectangle, stroke.Mode.Deleting);
}

void LiveController::UpdateWallPreview(Base::Vector2 point) {
    const auto line = WallLine(point);
    if (!line) {
        if (wallBrush_) {
            wallBrush_.reset();
            renderer_.UpdateWallBrush(std::nullopt);
        }
        if (!wallStroke_) UpdateBuildCursor(point);
        return;
    }
    if (line == wallBrush_) return;
    try {
        renderer_.UpdateWallBrush(line->Deleting() ? line : std::nullopt);
        wallBrush_ = line;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Wall brush: %s\n", error.what());
    }
    UpdateWallScaffold(line);
}

void LiveController::FinishWallStroke(Base::Vector2 point) {
    if (!wallStroke_) return;
    const auto line = WallLine(point);
    if (!wallStroke_) return;
    auto stroke = std::move(*wallStroke_);
    wallStroke_.reset();
    wallBrush_.reset();
    renderer_.UpdateWallBrush(std::nullopt);

    auto segments = std::move(stroke.Completed);
    if (line) segments.push_back({*line, stroke.Style, stroke.Pattern});
    FinishWallScaffold(!segments.empty());
    if (segments.empty()) return;

    std::vector<Base::Json> requests;
    for (const auto& segment : segments) {
        const auto [x, y, x2, y2] = segment.Selection.Arguments();
        requests.push_back(Base::Json::Object({{"command", segment.Selection.Command()},
                                               {"x", x},
                                               {"y", y},
                                               {"x2", x2},
                                               {"y2", y2},
                                               {"pattern", static_cast<int>(segment.Pattern)},
                                               {"style", static_cast<int>(segment.Style)}}));
    }
    SendArchitecture(Base::Json::Object({{"command", "WALL_STROKE"},
                                         {"level", ViewLevel()},
                                         {"segments", Base::Json::Array(std::move(requests))}}));
}

// --- wallpaper ---

namespace {

std::tuple<int, int, int, int, int, int, int> KeyOfWall(const LotScene::WallSide& wall) {
    return {wall.Cut.value_or(-1), wall.X, wall.Y, wall.Level, wall.Direction, wall.Edge.value_or(-1),
            wall.Side.value_or(-1)};
}

}  // namespace

std::pair<std::optional<LotScene::WallSide>, std::optional<FoundationSide>> LiveController::WallpaperTargetAt(
    Base::Vector2 point) {
    if (const auto side = renderer_.FoundationSideAt(point, canvas_)) return {std::nullopt, side};
    const auto found = renderer_.WallAt(point, canvas_);
    return {found && found->EdgeBit() ? found : std::nullopt, std::nullopt};
}

bool LiveController::StartWallpaperStroke(Base::Vector2 point, bool deleting) {
    const auto& build = ui_.Build();
    if (!BuildToolsReady() || build.TerrainMode() || build.Kind() != BuildCatalogPage::CatalogKind::Wall ||
        OverPanelControls(point))
        return false;
    const auto* chosen = build.SelectedItem();
    if (!deleting && !chosen) return false;
    const std::uint16_t pattern = deleting ? 0 : chosen->Id;
    const auto [wall, side] = WallpaperTargetAt(point);
    if (!wall && !side && !FloorHit(point)) return false;

    wallpaperStroke_ = WallpaperStroke{deleting, pattern, {}};
    paintedFoundationSides_.clear();
    UpdateBuildCursor(point);
    if (side)
        PaintFoundationSide(*side, deleting, pattern, false);
    else if (wall)
        ApplyWallpaperAtWall(*wall, deleting, pattern);
    return true;
}

void LiveController::UpdateWallpaperStroke(Base::Vector2 point) {
    if (!wallpaperStroke_ || OverPanelControls(point)) return;
    UpdateBuildCursor(point);
    const auto [wall, side] = WallpaperTargetAt(point);
    if (side)
        PaintFoundationSide(*side, wallpaperStroke_->Deleting, wallpaperStroke_->Pattern, false);
    else if (wall)
        ApplyWallpaperAtWall(*wall, wallpaperStroke_->Deleting, wallpaperStroke_->Pattern);
}

void LiveController::PaintFoundationSide(const FoundationSide& side, bool deleting, std::uint16_t pattern, bool whole) {
    if (!whole && !paintedFoundationSides_.insert({side.X, side.Y, side.Side}).second) return;
    SendArchitecture(Base::Json::Object(
        {{"command", deleting ? "FOUNDATION_PAINT_ERASE" : "FOUNDATION_PAINT"},
         {"x", side.X},
         {"y", side.Y},
         {"level", 1},
         {"x2", 0},
         {"y2", 0},
         {"side", side.Side},
         {"whole", whole},
         {"pattern", deleting ? static_cast<int>(SimsEngine::World::LotFoundation::DefaultPattern) : static_cast<int>(pattern)}}));
}

void LiveController::ApplyWallpaperAtWall(const LotScene::WallSide& wall, bool deleting, std::uint16_t pattern) {
    const auto edge = wall.EdgeBit();
    if (!edge) return;
    if (wallpaperStroke_ && !wallpaperStroke_->Visited.insert(KeyOfWall(wall)).second) return;
    if (deleting) {
        SendArchitecture(Base::Json::Object({{"command", "PATTERN_ERASE"},
                                             {"x", wall.X},
                                             {"y", wall.Y},
                                             {"level", wall.Level},
                                             {"edge", *edge},
                                             {"side", wall.Side.value_or(0)},
                                             {"pattern", 0}}));
    } else {
        SendArchitecture(Base::Json::Object({{"command", "PATTERN_DOT"},
                                             {"x", wall.X},
                                             {"y", wall.Y},
                                             {"level", wall.Level},
                                             {"edge", *edge},
                                             {"side", wall.Side.value_or(0)},
                                             {"x2", wall.Direction},
                                             {"y2", wall.Direction},
                                             {"pattern", static_cast<int>(pattern)},
                                             {"style", 0}}));
    }
}

// --- floors ---

bool LiveController::FloorToolReady() const {
    const auto& build = ui_.Build();
    return BuildToolsReady() && !build.SelectedObjectGUID() && !build.TerrainMode() &&
           (build.Kind() == BuildCatalogPage::CatalogKind::Floor || build.Kind() == BuildCatalogPage::CatalogKind::Water ||
            IsFoundationTool());
}

bool LiveController::StartFloorStroke(Base::Vector2 point, bool deleting) {
    const auto& build = ui_.Build();
    if (IsFoundationTool() && ViewLevel() != 1 && FloorToolReady() && !OverPanelControls(point)) {
        RefuseBuild();
        ShowBuildRefusal(std::string("Foundations go on the ground floor."));
        return true;
    }
    if (RaisingHouse()) return false;
    const auto* chosen = build.SelectedItem();
    if (!FloorToolReady() || (!deleting && !chosen)) return false;
    const auto hit = FloorHit(point);
    if (!hit) return false;
    if (buildable_ && !buildable_->Contains(hit->Tile)) {
        RefuseBuild();
        if (IsFoundationTool()) ShowBuildRefusal(std::string(OutsideLotRefusal));
        return true;
    }
    floorStroke_ = FloorStroke{hit->Tile, deleting ? std::uint16_t{0} : chosen->Id,
                               chosen ? std::optional(chosen->Id) : std::nullopt, deleting};
    floorBrush_.reset();
    UpdateFloorPreview(point);
    return true;
}

std::optional<std::pair<FloorBrushRectangle, FloorBrushSelection>> LiveController::FloorSelection(Base::Vector2 point) {
    const auto& build = ui_.Build();
    const bool shiftRoomFill = !floorStroke_ && build.Kind() == BuildCatalogPage::CatalogKind::Floor && ShiftHeld();
    const bool modDeleting = floorStroke_ ? floorStroke_->Deleting : DeleteHeld();
    if (!FloorToolReady() || (!build.SelectedItem() && !modDeleting)) return std::nullopt;
    const auto hit = FloorHit(point);
    if (!hit) return std::nullopt;
    const auto rectangle = FloorBrushRectangle::Create(floorStroke_ ? floorStroke_->Start : hit->Tile, hit->Tile);
    if (!rectangle) return std::nullopt;
    const bool water = build.Kind() == BuildCatalogPage::CatalogKind::Water && !modDeleting;
    const auto selection = FloorBrushSelection::Create(*rectangle, hit->Half, water, shiftRoomFill);
    if (!selection) return std::nullopt;
    return std::pair{*rectangle, *selection};
}

void LiveController::UpdateFloorPreview(Base::Vector2 point) {
    const auto selected = (IsFoundationTool() && ViewLevel() != 1) ? std::nullopt : FloorSelection(point);
    if (!selected) return ClearFloorBrush();
    const auto& selection = selected->second;
    const bool deleting = floorStroke_ ? floorStroke_->Deleting : DeleteHeld();
    if (IsFoundationTool()) return UpdateFoundationPreview(selected->first, selection, deleting);
    const auto* chosen = ui_.Build().SelectedItem();
    std::optional<std::string> textureFile;
    if (!deleting && ui_.Build().Kind() == BuildCatalogPage::CatalogKind::Floor && chosen) {
        if (chosen->Preview) textureFile = chosen->Preview->File;
        else if (chosen->Icon) textureFile = chosen->Icon->File;
    }
    if (floorBrush_ == selection && deleting == floorBrushDeleting_ && textureFile == floorBrushTexture_) return;
    try {
        renderer_.UpdateFloorBrush(selection, deleting, textureFile);
        floorBrush_ = selection;
        floorBrushDeleting_ = deleting;
        floorBrushTexture_ = textureFile;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Floor brush: %s\n", error.what());
    }
}

void LiveController::FinishFloorStroke(Base::Vector2 point) {
    if (!floorStroke_) return;
    const auto stroke = *floorStroke_;
    const auto selected = FloorSelection(point);
    floorStroke_.reset();
    floorBrush_.reset();
    if (IsFoundationTool()) {
        ShowBuildRefusal(std::nullopt);
        ForgetFoundationQuote();
    }
    renderer_.UpdateFloorBrush(std::nullopt);
    const auto& build = ui_.Build();
    const auto* chosen = build.SelectedItem();
    if ((!stroke.Deleting && !(chosen && chosen->Id == stroke.Selection)) || !selected) return;
    const auto& [rectangle, selection] = *selected;
    const char* command;
    if (IsFoundationTool()) {
        command = build.FoundationBasement()
                      ? (stroke.Deleting ? "BASEMENT_ERASE" : "BASEMENT_RECT")
                  : build.FoundationSteps() ? (stroke.Deleting ? "FOUNDATION_STEPS_ERASE" : "FOUNDATION_STEPS")
                                            : (stroke.Deleting ? "FOUNDATION_ERASE" : "FOUNDATION_RECT");
    } else if (build.Kind() == BuildCatalogPage::CatalogKind::Water && stroke.Selection == 65535) {
        command = stroke.Deleting ? "POOL_ERASE" : "POOL_RECT";
    } else if (build.Kind() == BuildCatalogPage::CatalogKind::Water && stroke.Selection == 65534) {
        command = stroke.Deleting ? "WATER_ERASE" : "WATER_RECT";
    } else {
        command = "FLOOR_RECT";
    }
    SendArchitecture(Base::Json::Object(
        {{"command", command},
         {"x", rectangle.X()},
         {"y", rectangle.Y()},
         {"level", ViewLevel()},
         {"x2", rectangle.Width()},
         {"y2", rectangle.Height()},
         {"pattern", IsFoundationTool() ? (chosen ? static_cast<int>(chosen->Id)
                                                  : static_cast<int>(SimsEngine::World::LotFoundation::DefaultPattern))
                                        : static_cast<int>(stroke.Pattern)},
         {"height", build.FoundationHeight()},
         {"style", static_cast<int>(selection.Style())},
         {"half", selection.Half()}}));
    UpdateFloorPreview(point);
}

// --- terrain ---

std::optional<LiveController::TerrainPoint> LiveController::TerrainStrokePoint(Base::Vector2 point, TerrainBrushMode mode) {
    if (!BuildToolsReady() || OverPanelControls(point)) return std::nullopt;
    switch (mode) {
        case TerrainBrushMode::Raise:
        case TerrainBrushMode::Lower: {
            const auto* scene = renderer_.Scene();
            const int w = scene ? scene->LotWidth.value_or(0) : 0, h = scene ? scene->LotHeight.value_or(0) : 0;
            if (!FloorHit(point)) return std::nullopt;
            const auto vertex = renderer_.LotVertexAt(point, canvas_);
            if (!vertex || vertex->X < 0 || vertex->X >= w || vertex->Y < 0 || vertex->Y >= h) return std::nullopt;
            return TerrainPoint{GroundTile(*vertex), !buildable_ || buildable_->Contains(*vertex)};
        }
        case TerrainBrushMode::Level:
        case TerrainBrushMode::Grass: {
            const auto tile = renderer_.GroundTileAt(point, canvas_);
            if (!tile) return std::nullopt;
            return TerrainPoint{*tile, !buildable_ || buildable_->Contains(*tile)};
        }
    }
    return std::nullopt;
}

namespace {

std::string NewStrokeId() {
    static std::mt19937_64 random{std::random_device{}()};
    char text[40];
    const auto a = random(), b = random();
    std::snprintf(text, sizeof text, "%08X-%04X-%04X-%04X-%012llX", static_cast<unsigned>(a >> 32),
                  static_cast<unsigned>((a >> 16) & 0xFFFF), static_cast<unsigned>(0x4000 | (a & 0x0FFF)),
                  static_cast<unsigned>(0x8000 | ((b >> 48) & 0x3FFF)), static_cast<unsigned long long>(b & 0xFFFFFFFFFFFFULL));
    return text;
}

}  // namespace

bool LiveController::StartTerrainStroke(Base::Vector2 point) {
    const auto& build = ui_.Build();
    if (!build.TerrainMode()) return false;
    const auto mode = *build.TerrainMode();
    const auto sampled = TerrainStrokePoint(point, mode);
    if (!sampled) return false;
    if (!sampled->Buildable) {
        RefuseBuild();
        return true;
    }
    const auto strokeId = NewStrokeId();
    terrainStrokeMode_ = mode;
    terrainStrokeStartPoint_ = point;
    terrainStrokeId_ = strokeId;
    lastStreamedTerrainDelta_.reset();
    terrainStrokeBaseHeight_.reset();
    const auto* scene = renderer_.Scene();
    if ((mode == TerrainBrushMode::Raise || mode == TerrainBrushMode::Lower) && scene && scene->LotWidth &&
        scene->LotHeight && scene->TerrainHeights) {
        const int width = *scene->LotWidth, height = *scene->LotHeight;
        const auto& heights = *scene->TerrainHeights;
        if (sampled->Point.X >= 0 && sampled->Point.X < width && sampled->Point.Y >= 0 && sampled->Point.Y < height &&
            static_cast<int>(heights.size()) == width * height)
            terrainStrokeBaseHeight_ = static_cast<std::uint8_t>(
                std::clamp<int>(heights[static_cast<std::size_t>(sampled->Point.Y * width + sampled->Point.X)], 0, 255));
    }
    terrainGesture_ = TerrainBrushGesture();
    terrainGesture_.Begin(sampled->Point);
    if (mode == TerrainBrushMode::Grass)
        FlushPendingGrassStroke(strokeId);
    else if (mode == TerrainBrushMode::Level)
        UpdateTerrainLevelPreview();
    return true;
}

void LiveController::UpdateTerrainStroke(Base::Vector2 point) {
    if (!terrainStrokeMode_ || !terrainStrokeId_) return;
    const auto mode = *terrainStrokeMode_;
    const auto strokeId = *terrainStrokeId_;
    if (mode == TerrainBrushMode::Raise || mode == TerrainBrushMode::Lower) {
        const auto* scene = renderer_.Scene();
        const auto viewportScale = renderer_.ViewportScale(canvas_);
        if (!terrainGesture_.Start() || !terrainStrokeBaseHeight_ || !terrainStrokeStartPoint_ || !scene ||
            !scene->LotWidth || !scene->LotHeight || !viewportScale)
            return;
        try {
            const std::int16_t rawDelta =
                TerrainHeightDrag::Delta(terrainStrokeStartPoint_->Y, point.Y, *viewportScale, mode);
            if (rawDelta == 0 || rawDelta == lastStreamedTerrainDelta_) return;
            const bool ctrlHeld = (SDL_GetModState() & SDL_KMOD_CTRL) != 0 || ScriptDeleteModifier;
            const auto request = TerrainBrushRequest::MakeLiveRaise(
                mode, *terrainGesture_.Start(), *terrainStrokeBaseHeight_, ViewLevel(), *scene->LotWidth,
                *scene->LotHeight, scene->Stories.value_or(LotScene::MaxSupportedStories), rawDelta, ctrlHeld);
            lastStreamedTerrainDelta_ = rawDelta;
            SendTerrainBatch({request}, strokeId);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "Terrain editing: %s\n", error.what());
        }
        return;
    }
    const auto sampled = TerrainStrokePoint(point, mode);
    if (!sampled) return;
    if (!sampled->Buildable) return RefuseBuild();
    terrainGesture_.Move(sampled->Point);
    if (mode == TerrainBrushMode::Grass)
        FlushPendingGrassStroke(strokeId);
    else if (mode == TerrainBrushMode::Level)
        UpdateTerrainLevelPreview();
}

void LiveController::FlushPendingGrassStroke(const std::string& strokeId) {
    const auto* scene = renderer_.Scene();
    if (!scene) return;
    const auto pending = terrainGesture_.DrainPendingGrassSamples();
    if (pending.empty()) return;
    const bool shiftHeld = ShiftHeld(), ctrlHeld = (SDL_GetModState() & SDL_KMOD_CTRL) != 0 || ScriptDeleteModifier;
    const std::int16_t grassStep = (shiftHeld || ctrlHeld) ? 32 : -32;
    try {
        const auto requests = TerrainBrushRequest::MakeStroke(TerrainBrushMode::Grass, pending.front(), std::nullopt,
                                                              pending, ViewLevel(), *scene, std::nullopt, grassStep);
        if (!requests.empty()) SendTerrainBatch(requests, strokeId);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Terrain editing: %s\n", error.what());
    }
}

void LiveController::SendTerrainBatch(const std::vector<ArchitectureCommandRequest>& requests, const std::string& strokeId) {
    std::vector<Base::Json> commands;
    for (const auto& request : requests) commands.push_back(request.Payload());
    bridge_.Send("architectureBatch",
                 Base::Json::Object({{"commands", Base::Json::Array(std::move(commands))}, {"strokeId", strokeId}}));
}

void LiveController::UpdateTerrainLevelPreview() {
    const auto start = terrainGesture_.Start();
    const auto rectangle = start ? FloorBrushRectangle::Create(*start, terrainGesture_.End().value_or(*start)) : std::nullopt;
    const auto selection = rectangle ? FloorBrushSelection::Create(*rectangle, 0) : std::nullopt;
    if (!selection) return ClearTerrainLevelPreview();
    if (selection == floorBrush_ && !floorBrushDeleting_ && !floorBrushTexture_) return;
    try {
        renderer_.UpdateFloorBrush(selection, false, std::nullopt);
        floorBrush_ = selection;
        floorBrushDeleting_ = false;
        floorBrushTexture_.reset();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Terrain level brush: %s\n", error.what());
    }
}

void LiveController::ClearTerrainLevelPreview() { ClearFloorBrush(); }

void LiveController::CancelTerrainStroke() {
    terrainStrokeMode_.reset();
    terrainStrokeStartPoint_.reset();
    terrainStrokeId_.reset();
    terrainStrokeBaseHeight_.reset();
    lastStreamedTerrainDelta_.reset();
    terrainGesture_ = TerrainBrushGesture();
}

void LiveController::FinishTerrainStroke(Base::Vector2 point) {
    if (!terrainStrokeMode_) return;
    const auto mode = *terrainStrokeMode_;
    const std::string strokeId = terrainStrokeId_.value_or(NewStrokeId());
    const auto baseHeight = terrainStrokeBaseHeight_;
    const auto previousDelta = lastStreamedTerrainDelta_;
    const auto startPoint = terrainStrokeStartPoint_;
    terrainStrokeMode_.reset();
    terrainStrokeStartPoint_.reset();
    terrainStrokeId_.reset();
    terrainStrokeBaseHeight_.reset();
    lastStreamedTerrainDelta_.reset();
    const auto finish = [&] {
        const auto* scene = renderer_.Scene();
        const auto viewportScale = renderer_.ViewportScale(canvas_);
        if (!scene || !viewportScale || !terrainGesture_.Start()) {
            terrainGesture_ = TerrainBrushGesture();
            return;
        }
        const GroundTile startTile = *terrainGesture_.Start();
        const bool height = mode == TerrainBrushMode::Raise || mode == TerrainBrushMode::Lower;
        if (!height)
            if (const auto sampled = TerrainStrokePoint(point, mode); sampled && sampled->Buildable)
                terrainGesture_.Move(sampled->Point);
        try {
            const bool shiftHeld = ShiftHeld(), ctrlHeld = (SDL_GetModState() & SDL_KMOD_CTRL) != 0 || ScriptDeleteModifier;
            const std::int16_t grassStep = (shiftHeld || ctrlHeld) ? 32 : -32;
            const bool smooth = height && ctrlHeld;
            std::vector<ArchitectureCommandRequest> requests;
            if (height && previousDelta && baseHeight && scene->LotWidth && scene->LotHeight) {
                terrainGesture_.Cancel();
                const std::int16_t rawDelta =
                    TerrainHeightDrag::Delta(startPoint ? startPoint->Y : point.Y, point.Y, *viewportScale, mode);
                if (rawDelta == *previousDelta) return;
                requests.push_back(TerrainBrushRequest::MakeLiveRaise(
                    mode, startTile, *baseHeight, ViewLevel(), *scene->LotWidth, *scene->LotHeight,
                    scene->Stories.value_or(LotScene::MaxSupportedStories), rawDelta, smooth));
            } else {
                std::optional<std::int16_t> heightDelta;
                if (height) {
                    const std::int16_t rawDelta =
                        TerrainHeightDrag::Delta(startPoint ? startPoint->Y : point.Y, point.Y, *viewportScale, mode);
                    const int invert = shiftHeld ? -1 : 1;
                    const auto clickDelta = static_cast<std::int16_t>((mode == TerrainBrushMode::Raise ? 1 : -1) * invert);
                    heightDelta = rawDelta == 0 ? clickDelta : rawDelta;
                }
                requests = terrainGesture_.FinishStroke(mode, ViewLevel(), *scene, heightDelta, grassStep, smooth);
            }
            if (!requests.empty()) SendTerrainBatch(requests, strokeId);
        } catch (const std::exception& error) {
            terrainGesture_ = TerrainBrushGesture();
            std::fprintf(stderr, "Terrain editing: %s\n", error.what());
        }
    };
    finish();
    if (mode == TerrainBrushMode::Level) ClearTerrainLevelPreview();
}

// --- for scripts -------------------------------------------------------------------------------------------------

bool LiveController::ScriptPlacementChecked() const {
    return desiredPlacement_ && !pendingPlacement_ && checkedPlacement_ == desiredPlacement_;
}

bool LiveController::ScriptBuildCursorShown() const {
    return renderer_.ShowsBuildCursor && renderer_.HasBuildCursor() && desiredBuildCursor_ && !pendingBuildCursor_ &&
           checkedBuildCursor_ == desiredBuildCursor_;
}

bool LiveController::ScriptCatalogReady() {
    if (ui_.BuildMode) {
        const auto& build = ui_.Build();
        return pendingBuildCatalog_.empty() && pendingViewId_.empty() &&
               ((build.Page() && !build.Page()->Items.empty()) || (build.ObjectPage() && !build.ObjectPage()->Items.empty()));
    }
    const auto& page = ui_.Buy().Page();
    return ui_.BuyMode && pendingCatalog_.empty() && pendingViewId_.empty() && page && !page->Items.empty();
}

std::optional<Base::Vector2> LiveController::PointOnCatalogItem(const std::string& name) {
    const auto needle = Lower(name);
    if (ui_.BuildMode) {
        const CGSize canvas = MenuFrame().Logical();
        const int capacity = OriginalBuildLayout::Capacity(canvas);
        const auto look = [&](const auto& items) -> std::optional<Base::Vector2> {
            const int count = std::min(static_cast<int>(items.size()), capacity);
            for (int index = 0; index < count; index++) {
                if (Lower(items[static_cast<std::size_t>(index)].Name).find(needle) == std::string::npos) continue;
                const CGRect rect = OriginalBuildLayout::Thumbnail(index, canvas);
                return Base::Vector2{static_cast<float>(rect.MidX()) * Scale(), static_cast<float>(rect.MidY()) * Scale()};
            }
            return std::nullopt;
        };
        if (needle.empty()) return std::nullopt;
        if (const auto& page = ui_.Build().ObjectPage()) return look(page->Items);
        if (const auto& page = ui_.Build().Page()) return look(page->Items);
        return std::nullopt;
    }
    const auto& page = ui_.Buy().Page();
    if (!page || needle.empty()) return std::nullopt;
    const CGSize canvas = MenuFrame().Logical();
    const int count = std::min(static_cast<int>(page->Items.size()), OriginalBuyLayout::Capacity(canvas));
    for (int index = 0; index < count; index++) {
        if (Lower(page->Items[static_cast<std::size_t>(index)].Name).find(needle) == std::string::npos) continue;
        const CGRect rect = OriginalBuyLayout::Thumbnail(index, canvas);
        return Base::Vector2{static_cast<float>(rect.MidX()) * Scale(), static_cast<float>(rect.MidY()) * Scale()};
    }
    return std::nullopt;
}

// An object by number, or those whose name has the text in it.
std::optional<Base::Vector2> LiveController::PointOnObject(const std::string& name) {
    std::vector<int> ids;
    if (!name.empty() && name.find_first_not_of("0123456789") == std::string::npos && name.size() < 9) {
        ids.push_back(std::stoi(name));
    } else {
        const auto needle = Lower(name);
        // Inline, the names are only kept up in buy and build mode.
        if (auto* server = bridge_.Server(); server && !direct_.Editing) {
            objectNames_.clear();
            for (auto& object : DirectState(*server).Objects())
                objectNames_.emplace_back(object.Id, std::move(object.Name));
        }
        for (const auto& [id, objectName] : objectNames_)
            if (!needle.empty() && Lower(objectName).find(needle) != std::string::npos) ids.push_back(id);
        std::sort(ids.begin(), ids.end());
    }
    for (const int id : ids)
        for (float y = 2; y < canvas_.Y; y += 4)
            for (float x = 2; x < canvas_.X; x += 4)
                if (renderer_.ObjectAt({x, y}, canvas_) == id) return Base::Vector2{x, y};
    return std::nullopt;
}

}  // namespace SimsSDL
