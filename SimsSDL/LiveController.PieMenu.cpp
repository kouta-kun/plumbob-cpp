// The pie menu part of LiveController*.cs: a left click on the lot asks the server what can be done there, and the
// choice is sent back.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "Base/Base64.hpp"
#include "SimsSDL/LiveController.hpp"

namespace SimsSDL {

void LiveController::RequestMenu(Base::Vector2 point) {
    if (blockingDialog_ || selectedSim_ == 0 || !renderer_.Scene()) return;
    const CGPoint anchor{point.X / Scale(), point.Y / Scale()};
    if (const auto object = renderer_.ObjectAt(point, canvas_)) {
        const auto id = bridge_.Send("menu", Base::Json::Object({{"objectID", *object}}));
        pendingMenu_ = MenuRequest{id, *object, selectedSim_, anchor, std::nullopt, 0};
        return;
    }
    const auto tile = renderer_.GroundTileAt(point, canvas_);
    if (!tile) return;
    const auto* scene = renderer_.Scene();
    if (scene->LotWidth && scene->LotHeight &&
        (tile->X < 1 || tile->Y < 1 || tile->X > *scene->LotWidth - 2 || tile->Y > *scene->LotHeight - 2))
        return;
    const int level = ViewLevel();
    const auto id = bridge_.Send(
        "groundMenu",
        Base::Json::Object({{"x", tile->X * 16 + 8}, {"y", tile->Y * 16 + 8}, {"level", level}}));
    pendingMenu_ = MenuRequest{id, 0, selectedSim_, anchor, tile, level};
}

void LiveController::MenuResponse(const Base::Json& message) {
    const MenuRequest request = *pendingMenu_;
    pendingMenu_.reset();
    const auto* ok = message.Find("ok");
    const auto* result = message.Find("result");
    if (!ok || ok->kind() != Base::Json::Kind::True || !result || !result->IsArray()) return;
    if (selectedSim_ != request.Caller || blockingDialog_) return;
    try {
        const auto entries = SimInteraction::ListFromJson(*result);
        if (entries.empty()) return;
        DismissMenu();
        pie_ = std::make_unique<OriginalPieOverlay>(entries, request.Object, request.Caller, request.Anchor, ui_.Font);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Interaction menu: %s\n", error.what());
        return;
    }
    headFor_ = {};
    menuTile_ = request.Tile;
    menuLevel_ = request.Level;
    pie_->Pressed = [this](CGPoint point) { ChooseFromMenu(point); };
    pie_->RightPressed = [this] { DismissMenu(); };
    pie_->KeyPressed = [this](std::uint32_t key) { return MenuKey(static_cast<SDL_Keycode>(key)); };
    ui_.Layers.Attach(UILayer::PieMenu, *pie_);
    SettleMenu(request.Anchor);
}

// The layout keeps the labels on the screen; the pointer goes where they ended up.
void LiveController::SettleMenu(CGPoint clicked) {
    pie_->Prepare(MenuFrame());
    const auto center = pie_->Center();
    if (!center) return;
    if (std::hypot(center->X - clicked.X, center->Y - clicked.Y) > 0.5) {
        const Base::Vector2 target{static_cast<float>(center->X) * Scale(), static_cast<float>(center->Y) * Scale()};
        if (WarpPointer) WarpPointer(target);
        Hover(target);
    } else if (pointer_) {
        pie_->Hover(MenuFrame(), {pointer_->X, pointer_->Y});
    }
}

UIFrame LiveController::MenuFrame() const { return {canvas_, Scale(), speed_}; }

// The overlay may be in one of its own methods, so it is only destroyed at the next Tick.
void LiveController::DismissMenu() {
    pendingMenu_.reset();
    if (!pie_) return;
    ui_.Layers.Detach(*pie_);
    closedPies_.push_back(std::move(pie_));
}

void LiveController::ChooseFromMenu(CGPoint point) {
    pie_->Prepare(MenuFrame());
    OriginalPieOverlay::Choice choice;
    try {
        choice = pie_->Choose(point, MenuFrame());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Interaction menu: %s\n", error.what());
    }
    if (choice.Action && pie_->SelectedSim == selectedSim_) {
        auto parameters = choice.Action->InteractParameters(pie_->ObjectID);
        const bool ground = menuTile_ && pie_->ObjectID == 0;
        if (ground) {
            parameters.Set("x", menuTile_->X * 16 + 8);
            parameters.Set("y", menuTile_->Y * 16 + 8);
            parameters.Set("level", menuLevel_);
        }
        bridge_.Send(ground ? "groundInteract" : "interact", std::move(parameters));
    }
    if (choice.KeepOpen) {
        const auto clicked = pie_->Anchor();
        SettleMenu(clicked);
    } else {
        DismissMenu();
    }
}

bool LiveController::MenuKey(SDL_Keycode key) {
    if (key == SDLK_ESCAPE) {
        DismissMenu();
        return true;
    }
    if (key != SDLK_TAB) return false;
    if (pie_->NextPage()) {
        pie_->Prepare(MenuFrame());
        if (pointer_) pie_->Hover(MenuFrame(), {pointer_->X, pointer_->Y});
    }
    return true;
}

// The server renders the head; one request at a time, for where it looks now.
void LiveController::RequestPieHead() {
    if (!pie_ || !pendingHeadId_.empty()) return;
    const auto look = pie_->HeadOrientation();
    const std::pair<const OriginalPieOverlay*, Base::Vector2> wanted{
        pie_.get(), {std::round(look.X * 2) / 2, std::round(look.Y * 2) / 2}};
    if (wanted.first == headFor_.first && wanted.second.X == headFor_.second.X && wanted.second.Y == headFor_.second.Y)
        return;
    headFor_ = wanted;
    pendingHeadId_ = bridge_.Send("pieHeadPreview",
                                  Base::Json::Object({{"yaw", wanted.second.X}, {"pitch", wanted.second.Y}}));
}

void LiveController::PieHeadResponse(const Base::Json& message) {
    pendingHeadId_.clear();
    const auto* result = message.Find("result");
    if (!pie_ || headFor_.first != pie_.get() || !result || !result->IsObject()) return;
    const auto* width = result->Find("width");
    const auto* height = result->Find("height");
    const auto* pixels = result->Find("pixels");
    if (!width || !height || !pixels || !pixels->IsString()) return;
    const int w = width->TryInt32().value_or(0), h = height->TryInt32().value_or(0);
    if (w < 1 || w > 256 || h < 1 || h > 256) return;
    try {
        const auto bytes = Base::FromBase64(pixels->GetString());
        if (bytes.size() == static_cast<std::size_t>(w * h * 4)) pie_->Head = CreateImage(w, h, bytes);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Pie head preview: %s\n", error.what());
    }
}

std::optional<Base::Vector2> LiveController::PointOnMenuEntry(const std::string& label) {
    if (!pie_) return std::nullopt;
    pie_->Prepare(MenuFrame());
    const auto point = pie_->Point(label, MenuFrame());
    if (!point) return std::nullopt;
    return Base::Vector2{static_cast<float>(point->X), static_cast<float>(point->Y)};
}

std::vector<std::string> LiveController::MenuLabels() const {
    return pie_ ? pie_->Labels() : std::vector<std::string>{};
}

}  // namespace SimsSDL
