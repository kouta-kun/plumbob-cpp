// LiveController.BuyBuild.cs and the parts of the other LiveController files that place objects: buy and build mode,
// the held object's preview, and the build cursor. The catalog overlays, buying, moving, selling and the brushes are
// not ported.
#include <algorithm>
#include <cctype>
#include <cstdio>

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

}  // namespace

// --- the modes ---------------------------------------------------------------------------------------------------

void LiveController::EnterEditingMode(bool buy) {
    if (blockingDialog_) return;
    DismissMenu();
    if (!ui_.BuyMode && !ui_.BuildMode) resumeSpeed_ = speed_;
    ui_.BuildMode = !buy;
    ui_.BuyMode = buy;
    ui_.PanelMinimized = false;
    bridge_.Send("view", Base::Json::Object({{"editing", true}}));
    // The game stands still while the lot is edited.
    bridge_.Send("speed", Base::Json::Object({{"value", 0}}));
    speed_ = 0;
}

void LiveController::ActivateBuyMode() {
    EnterEditingMode(true);
    if (!ui_.BuyMode) return;
    buyPage_.reset();
    pendingCatalog_ = bridge_.Send("catalogPage", Base::Json::Object({{"category", 0}, {"offset", 0}, {"count", 64}}));
}

void LiveController::ActivateBuildMode() {
    CancelHeldEditSelection();
    EnterEditingMode(false);
}

void LiveController::LeaveEditingMode() {
    DismissMenu();
    CancelHeldEditSelection();
    ClearBuildCursor();
    ui_.BuyMode = false;
    ui_.BuildMode = false;
    ui_.PanelMinimized = false;
    pendingCatalog_.clear();
    buyPage_.reset();
    bridge_.Send("view", Base::Json::Object({{"editing", false}}));
    if (resumeSpeed_ > 0) SendSpeed(resumeSpeed_);
}

void LiveController::BrowseBuyCatalog() {
    if (blockingDialog_) return;
    if (!ui_.BuyMode)
        ActivateBuyMode();
    else
        LeaveEditingMode();
}

void LiveController::BrowseBuildCatalog() {
    if (blockingDialog_) return;
    if (!ui_.BuildMode)
        ActivateBuildMode();
    else
        LeaveEditingMode();
}

bool LiveController::ObjectEditing() const {
    return ui_.BuyMode || (ui_.BuildMode && selection_.Target());
}

// Called every frame, after the messages.
void LiveController::UpdateEditing() {
    renderer_.ShowsPlacement = ui_.BuyMode || ui_.BuildMode;
    renderer_.ShowsGhost = ObjectEditing();
    renderer_.ShowsBuildCursor = ui_.BuildMode && !ObjectEditing() && desiredBuildCursor_.has_value();
    // Follows what moves under a still pointer: the camera, the scene and the held object's direction.
    if (placementAnchor_)
        UpdatePlacement(placementAnchor_->first);
    else if (pointer_)
        UpdatePlacement(*pointer_);
}

// What a state says about what can be edited.
void LiveController::ApplyEditingState(const Base::Json& state) {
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
    }
    selection_.Reconcile(editableObjects_);
}

// Answers to what is asked for here.
void LiveController::EditingResponse(const Base::Json& message) {
    const auto id = Text(message, "id");
    if (id.empty() || Text(message, "type") != "response") return;
    const auto* result = Flag(message, "ok") ? message.Find("result") : nullptr;
    if (result && !result->IsObject()) result = nullptr;

    try {
        if (id == pendingCatalog_) {
            pendingCatalog_.clear();
            if (result && ui_.BuyMode) {
                auto page = BuyCatalogPage::FromJson(*result);
                page.Validate();
                buyPage_ = std::move(page);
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
    return ((ui_.BuyMode || ui_.BuildMode) && point.Y >= canvas_.Y - 150.0f * Scale()) ||
           ui_.Layers.Covers({point.X, point.Y});
}

// The tile under the pointer; a door or window also takes the wall it is over.
std::optional<std::pair<GroundTile, std::optional<int>>> LiveController::ResolvePlacementTarget(
    Base::Vector2 point, const BuySelection::SelectionTarget& target) {
    const auto category = target.PlacedObject ? target.PlacedObject->CatalogCategory : std::nullopt;
    bool portal = category == 8 || category == 9 || category == 12;
    if (!target.IsPlaced && buyPage_)
        for (const auto& item : buyPage_->Items)
            if (item.Guid == target.CatalogGuid) portal = item.Category == 8 || item.Category == 9 || item.Category == 12;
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
    const auto& target = selection_.Target();
    const auto resolved = target ? ResolvePlacementTarget(point, *target) : std::nullopt;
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
    if (!selection_.Target()) return false;
    placementAnchor_.reset();
    selection_.Cancel();
    renderer_.UpdatePlacement(nullptr);
    desiredPlacement_.reset();
    checkedPlacement_.reset();
    snappedPlacementDirection_.reset();
    return true;
}

// A press in buy or build mode: a held object can be turned by dragging; with none, one on the lot is picked up.
void LiveController::EditingPress(Base::Vector2 point) {
    if (!ObjectEditing() || speed_ != 0 || blockingDialog_ || OverPanelControls(point)) return;
    if (selection_.Target()) {
        if (const auto tile = renderer_.GroundTileAt(point, canvas_)) placementAnchor_ = std::pair{point, *tile};
        return;
    }
    EditObject(point);
}

void LiveController::EditingDrag(Base::Vector2 point) {
    if (!placementAnchor_) return;
    const auto& [anchor, from] = *placementAnchor_;
    if (const auto tile = renderer_.GroundTileAt(point, canvas_)) selection_.Face(tile->X - from.X, tile->Y - from.Y);
    UpdatePlacement(anchor);
}

void LiveController::EditingRelease(Base::Vector2 point) {
    if (!placementAnchor_) return;
    const auto anchor = placementAnchor_->first;
    placementAnchor_.reset();
    EditObject(anchor);
    UpdatePlacement(point);
}

// So far only picks up. With something held, block 12 buys or moves it at HeldPlacementAt(point).
void LiveController::EditObject(Base::Vector2 point) {
    if (selection_.Target()) return;
    const auto id = renderer_.ObjectAt(point, canvas_);
    if (!id) return;
    for (const auto& object : editableObjects_) {
        const bool here = object.Level == ViewLevel() ||
                          (object.MultiTileMasterID.value_or(0) != 0 &&
                           (object.CatalogCategory == 10 || object.CatalogCategory == 12));
        if (object.Id != *id || !here) continue;
        selection_.ChooseObject(object);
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
    renderer_.BuildCursorTip.reset();
    renderer_.UpdateBuildCursor(std::nullopt);
    renderer_.UpdateWallPaintPreview(std::nullopt);
}

// --- for scripts -------------------------------------------------------------------------------------------------

bool LiveController::ScriptPlacementChecked() const {
    return desiredPlacement_ && !pendingPlacement_ && checkedPlacement_ == desiredPlacement_;
}

bool LiveController::ScriptBuildCursorShown() const {
    return renderer_.ShowsBuildCursor && renderer_.HasBuildCursor() && desiredBuildCursor_ && !pendingBuildCursor_ &&
           checkedBuildCursor_ == desiredBuildCursor_;
}

bool LiveController::ScriptHoldCatalogItem(const std::string& name) {
    const auto needle = Lower(name);
    if (!buyPage_ || needle.empty()) return false;
    for (const auto& item : buyPage_->Items) {
        if (Lower(item.Name).find(needle) == std::string::npos) continue;
        HoldCatalogObject(item.Guid);
        return true;
    }
    return false;
}

// An object by number, or those whose name has the text in it.
std::optional<Base::Vector2> LiveController::PointOnObject(const std::string& name) {
    std::vector<int> ids;
    if (!name.empty() && name.find_first_not_of("0123456789") == std::string::npos && name.size() < 9) {
        ids.push_back(std::stoi(name));
    } else {
        const auto needle = Lower(name);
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
