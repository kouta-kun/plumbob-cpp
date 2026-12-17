// LiveController.Roofs.cs and LiveController.FoundationPreview.cs: the roof tool (drawing, erasing, picking a piece to
// change) and the price of a foundation, asked for while the rectangle is dragged. Sounds are not played.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsSDL/LiveController.hpp"

namespace SimsSDL {

namespace {

using SimsEngine::World::DrawnRoof;
using SimsEngine::World::LotFoundation;
using SimsEngine::World::RoofShape;

std::string Text(const Base::Json& object, std::string_view name) {
    const auto* value = object.Find(name);
    return value && value->IsString() ? value->GetString() : std::string();
}

bool Flag(const Base::Json& object, std::string_view name) {
    const auto* value = object.Find(name);
    return value && value->kind() == Base::Json::Kind::True;
}

std::string Simoleons(int amount) {
    std::string digits = std::to_string(amount);
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) digits.insert(static_cast<std::size_t>(at), 1, ',');
    return "\xc2\xa7" + digits;
}

constexpr float RidgeAllowance = 6.0f;
constexpr float PickStep = 0.25f;

}  // namespace

// --- roofs -------------------------------------------------------------------------------------------------------

bool LiveController::RoofToolReady() const {
    return BuildToolsReady() && ui_.Build().Kind() == BuildCatalogPage::CatalogKind::Roof;
}

bool LiveController::RoofToolShowsRoofs() const {
    const auto& build = ui_.Build();
    return ui_.BuildMode && !build.ObjectTool() && !build.TerrainMode() && build.Kind() == BuildCatalogPage::CatalogKind::Roof;
}

bool LiveController::DormerChosen() const { return ui_.Build().RoofDrawShape == static_cast<int>(RoofShape::Dormer); }

bool LiveController::PickRoof(Base::Vector2 point) {
    if (!RoofSelectReady() || OverPanelControls(point)) return false;
    const float viewFloor = static_cast<float>(renderer_.ViewLevel() - 1) * LotRenderer::StoryUnits;
    std::vector<Base::Json> samples;
    for (float altitude = static_cast<float>(renderer_.StoryCount()) * LotRenderer::StoryUnits + RidgeAllowance;
         altitude >= LotRenderer::StoryUnits - 1e-3f; altitude -= PickStep) {
        if (const auto tile = renderer_.TileAtAltitude(point, canvas_, altitude - viewFloor))
            samples.push_back(Base::Json::Array(
                {tile->X, tile->Y, Base::Json(std::round(altitude * 1000.0f) / 1000.0f)}));
    }
    bridge_.Send("roof", Base::Json::Object({{"pick", Base::Json::Array(std::move(samples))}}));
    return true;
}

void LiveController::EditSelectedRoof(const char* field, Base::Json value) {
    if (!RoofPieceSelected()) return;
    auto edit = Base::Json::Object();
    edit.Set(field, std::move(value));
    bridge_.Send("roof", Base::Json::Object({{"edit", std::move(edit)}}));
}

void LiveController::ClearRoofSelection() {
    if (!RoofPieceSelected()) return;
    ui_.Build().SelectedRoofPiece.reset();
    bridge_.Send("roof", Base::Json::Object({{"pick", Base::Json()}}));
}

void LiveController::SyncRoofSelection(const Base::Json* selected) {
    auto& build = ui_.Build();
    if (!selected || !selected->IsObject()) {
        build.SelectedRoofPiece.reset();
        return;
    }
    const auto* pitch = selected->Find("pitch");
    const auto* edge = selected->Find("edge");
    const float value = pitch && pitch->IsNumber() ? static_cast<float>(pitch->TryDouble().value_or(build.SelectedRoofPitch))
                                                   : build.SelectedRoofPitch;
    build.SelectedRoofPiece = std::pair{value, edge && edge->IsNumber() ? edge->TryInt32() : std::nullopt};
}

std::optional<GroundTile> LiveController::RoofTile(Base::Vector2 point) {
    if (OverPanelControls(point)) return std::nullopt;
    if (!roofStroke_) roofLevel_ = std::max(1, renderer_.ViewLevel() - 1);
    return renderer_.RoofBaseTileAt(point, canvas_, renderer_.ViewLevel() - roofLevel_,
                                    roofStroke_ ? std::optional(renderer_.FoundationLiftAt(roofStroke_->first)) : std::nullopt);
}

void LiveController::ChooseRoofDrawShape(int shape) {
    const bool wasDormer = DormerChosen();
    ui_.Build().RoofDrawShape = shape;
    ClearRoofSelection();
    roofFacing_.reset();
    CancelRoofStroke();
    if (wasDormer != DormerChosen()) RequestBuildCatalog(0);
}

void LiveController::ChooseDormerWindow(std::uint32_t guid) {
    ui_.Build().ChooseDormerWindow(guid);
    roofPreviewKey_.reset();
    if (pointer_) UpdateRoofPreview(*pointer_);
}

void LiveController::ChooseAutoRoof(int style) {
    auto& build = ui_.Build();
    build.SelectedRoofAuto = style;
    build.SelectedRoofPiece.reset();
    if (style == static_cast<int>(SimsEngine::World::AutoRoofStyle::Gable))
        bridge_.Send("roof", Base::Json::Object({{"bake", true}}));
    else
        bridge_.Send("roof", Base::Json::Object({{"auto", style}}));
}

void LiveController::ChooseRoofTrim(int choice) {
    auto& build = ui_.Build();
    if (build.SelectedRoofTrimChoice() == choice) return;
    if (RoofPieceSelected()) return EditSelectedRoof("edge", choice);
    const auto trim = choice == 0 ? SimsEngine::World::RoofTrim::None : SimsEngine::World::LotRoofPlan::DefaultTrim;
    const auto color = choice == 2 ? SimsEngine::World::RoofTrimColor::White : SimsEngine::World::RoofTrimColor::Matching;
    build.SelectedRoofTrim = static_cast<int>(trim);
    build.SelectedRoofTrimColor = static_cast<int>(color);
    bridge_.Send("roof", Base::Json::Object({{"trim", static_cast<int>(trim)}, {"trimColor", static_cast<int>(color)}}));
}

bool LiveController::StartRoofStroke(Base::Vector2 point, bool deleting) {
    if (!RoofToolReady() && !(deleting && RoofToolReady())) return PickRoof(point);
    const auto tile = RoofTile(point);
    if (!tile) return false;
    if (buildable_ && !buildable_->Contains(*tile)) {
        RefuseBuild();
        ShowBuildRefusal(std::string(OutsideLotRefusal));
        return true;
    }
    roofStroke_ = std::pair{*tile, deleting};
    roofStrokeEnd_ = *tile;
    UpdateRoofPreview(point);
    return true;
}

bool LiveController::TryTurnRoof(int steps) {
    if (!roofStroke_ && RoofSelectReady() && RoofPieceSelected()) {
        EditSelectedRoof("turn", steps);
        return true;
    }
    if (!RoofToolReady() || (roofStroke_ && roofStroke_->second) || roofHoverErasing_ || DormerChosen()) return false;
    const auto shape = static_cast<RoofShape>(ui_.Build().RoofDrawShape);
    const int count = DrawnRoof::FacingCount(shape);
    if (count <= 1) return false;
    const auto rect = RoofRectangle();
    const int current = roofFacing_.value_or(rect ? DrawnRoof::DefaultFacing(shape, rect->Width, rect->Depth) : 0);
    roofFacing_ = ((current + steps) % count + count) % count;
    if (pointer_) UpdateRoofPreview(*pointer_);
    return true;
}

std::optional<LiveController::RoofRect> LiveController::RoofRectangle() const {
    if (!roofStrokeEnd_) return std::nullopt;
    const auto end = *roofStrokeEnd_;
    if (!roofStroke_) return RoofRect{end.X, end.Y, 1, 1};
    const auto& [start, deleting] = *roofStroke_;
    if (!deleting && DormerChosen()) return RoofRect{end.X, end.Y, 1, 1};
    const int limit = std::max(2, (renderer_.Scene() ? renderer_.Scene()->LotWidth.value_or(64) : 64) - 1);
    const int x0 = std::clamp(std::min(start.X, end.X), 1, limit - 1);
    const int y0 = std::clamp(std::min(start.Y, end.Y), 1, limit - 1);
    const int x1 = std::clamp(std::max(start.X, end.X), x0, limit - 1);
    const int y1 = std::clamp(std::max(start.Y, end.Y), y0, limit - 1);
    return RoofRect{x0, y0, x1 - x0 + 1, y1 - y0 + 1};
}

std::optional<Base::Json> LiveController::RoofPayload() {
    const auto rect = RoofRectangle();
    if (!rect) return std::nullopt;
    const bool deleting = roofStroke_ ? roofStroke_->second : roofHoverErasing_;
    auto payload = Base::Json::Object({{"x", rect->X}, {"y", rect->Y}, {"width", rect->Width}, {"depth", rect->Depth},
                                       {"level", roofLevel_}});
    const auto& build = ui_.Build();
    if (!deleting) {
        payload.Set("shape", build.RoofDrawShape);
        if (roofFacing_) payload.Set("facing", *roofFacing_);
        if (DormerChosen() && build.DormerWindow()) payload.Set("window", *build.DormerWindow());
    } else {
        payload.Set("erase", true);
    }
    if (!roofStroke_) payload.Set("hover", true);
    return payload;
}

void LiveController::UpdateRoofPreview(Base::Vector2 point) {
    if (!roofStroke_) {
        roofHoverErasing_ = RoofEraseHeld() && RoofToolReady();
        const auto hover = (RoofToolReady() || roofHoverErasing_) ? RoofTile(point) : std::nullopt;
        if (!hover || (buildable_ && !buildable_->Contains(*hover))) return ClearRoofHover();
        roofStrokeEnd_ = *hover;
    } else if (const auto tile = RoofTile(point)) {
        roofStrokeEnd_ = *tile;
    }
    const auto payload = RoofPayload();
    if (!payload) return;
    const std::string key = payload->ToString();
    if (key == roofPreviewKey_) return;
    roofPreviewKey_ = key;
    SendRoofPreview(*payload);
}

void LiveController::SendRoofPreview(std::optional<Base::Json> preview) {
    if (roofPreviewRequest_) {
        queuedRoofPreview_ = std::move(preview);
        return;
    }
    queuedRoofPreview_.reset();
    roofPreviewRequest_ = bridge_.Send("roof", Base::Json::Object({{"preview", preview ? std::move(*preview) : Base::Json()}}));
}

void LiveController::RoofAnswered(const Base::Json& message, bool ok) {
    const auto id = Text(message, "id");
    const auto* result = ok ? message.Find("result") : nullptr;
    if (result && !result->IsObject()) result = nullptr;
    if (result)
        if (const auto* selected = result->Find("roofSelected")) SyncRoofSelection(selected);
    if (id != roofPreviewRequest_ && id != roofDrawRequest_) return;
    std::optional<std::string> refusal;
    if (result)
        if (const auto text = Text(*result, "refusal"); !text.empty()) refusal = text;
    if (id == roofPreviewRequest_ && !roofStroke_) refusal.reset();
    if (id == roofDrawRequest_) {
        roofDrawRequest_.reset();
    } else {
        roofPreviewRequest_.reset();
        if (queuedRoofPreview_) {
            auto queued = std::move(*queuedRoofPreview_);
            queuedRoofPreview_.reset();
            SendRoofPreview(std::move(queued));
        }
    }
    ShowBuildRefusal(refusal);
}

void LiveController::FinishRoofStroke(Base::Vector2 point) {
    if (!roofStroke_) return;
    const auto stroke = *roofStroke_;
    UpdateRoofPreview(point);
    if (!stroke.second && !DormerChosen() && roofStrokeEnd_ == stroke.first) {
        CancelRoofStroke();
        ShowBuildRefusal(std::nullopt);
        PickRoof(point);
        return;
    }
    auto payload = RoofPayload();
    roofStroke_.reset();
    roofStrokeEnd_.reset();
    roofPreviewKey_.reset();
    if (!stroke.second) ClearRoofSelection();
    if (!payload) return SendRoofPreview(std::nullopt);
    // The server reads "erase" from the member that carries the payload.
    auto rebuilt = Base::Json::Object();
    for (const char* name : {"x", "y", "width", "depth", "level", "shape", "facing", "window", "hover"})
        if (const auto* value = payload->Find(name)) rebuilt.Set(name, *value);
    queuedRoofPreview_.reset();
    roofDrawRequest_ = bridge_.Send(
        "roof", Base::Json::Object({{stroke.second ? "erase" : "draw", std::move(rebuilt)}, {"preview", Base::Json()}}));
}

void LiveController::ClearRoofHover() {
    roofStrokeEnd_.reset();
    ShowBuildRefusal(std::nullopt);
    if (!roofPreviewKey_) return;
    roofPreviewKey_.reset();
    SendRoofPreview(std::nullopt);
}

void LiveController::CancelRoofStroke() {
    const bool hadPreview = roofStroke_ || roofPreviewKey_;
    roofStroke_.reset();
    roofStrokeEnd_.reset();
    roofPreviewKey_.reset();
    if (hadPreview) SendRoofPreview(std::nullopt);
}

// --- the foundation's price ----------------------------------------------------------------------------------------

Base::Json LiveController::FoundationPayload(const FloorBrushRectangle& rectangle, const FloorBrushSelection& selection,
                                             bool deleting) {
    const auto& build = ui_.Build();
    const char* command = build.FoundationBasement()
                              ? (deleting ? "BASEMENT_ERASE" : "BASEMENT_RECT")
                          : build.FoundationHouse() ? (deleting ? "FOUNDATION_HOUSE_ERASE" : "FOUNDATION_HOUSE")
                          : build.FoundationSteps() ? (deleting ? "FOUNDATION_STEPS_ERASE" : "FOUNDATION_STEPS")
                                                    : (deleting ? "FOUNDATION_ERASE" : "FOUNDATION_RECT");
    const auto* chosen = build.SelectedItem();
    return Base::Json::Object({{"command", command},
                               {"x", rectangle.X()},
                               {"y", rectangle.Y()},
                               {"level", renderer_.ViewLevel()},
                               {"x2", build.FoundationHouse() ? 0 : rectangle.Width()},
                               {"y2", build.FoundationHouse() ? 0 : rectangle.Height()},
                               {"pattern", chosen ? static_cast<int>(chosen->Id) : static_cast<int>(LotFoundation::DefaultPattern)},
                               {"height", build.FoundationHeight()},
                               {"style", static_cast<int>(selection.Style())},
                               {"half", selection.Half()}});
}

void LiveController::UpdateFoundationPreview(const FloorBrushRectangle& rectangle, const FloorBrushSelection& selection,
                                             bool deleting) {
    const auto& build = ui_.Build();
    auto payload = FoundationPayload(rectangle, selection, deleting);
    const std::string key = payload.ToString();
    if (key != foundationQuoteKey_) {
        foundationQuoteKey_ = key;
        SendFoundationQuote(key, std::move(payload));
    }

    const auto quote = foundationQuote_;
    const std::string reason = quote ? (build.FoundationBasement() ? BasementRefusalText(quote->Refusal)
                                                                   : FoundationRefusalText(quote->Refusal))
                                     : std::string();
    std::optional<std::string> price;
    if (quote && quote->Charge > 0)
        price = Simoleons(quote->Charge);
    else if (quote && quote->Charge < 0)
        price = "+" + Simoleons(-quote->Charge);
    if (price && quote->Lowers) *price += ". Everything standing on it comes down to the ground.";

    if (floorStroke_) {
        ShowBuildRefusal(!reason.empty() ? std::optional(reason) : price);
    } else if (build.FoundationHouse()) {
        const auto shown = reason.empty() && quote && quote->Key == key ? price : std::nullopt;
        if (shown || housePriceShown_) ShowBuildRefusal(shown);
        housePriceShown_ = shown.has_value();
    }

    const std::string brushKey = key + ":" + (reason.empty() ? "False" : "True");
    if (brushKey == foundationBrushKey_ && floorBrush_) return;
    try {
        if (deleting || build.FoundationSteps() || build.FoundationHouse() || build.FoundationBasement())
            renderer_.UpdateFloorBrush(selection, deleting || !reason.empty());
        else
            renderer_.UpdateFoundationBrush(rectangle, static_cast<float>(build.FoundationHeight()) * LotFoundation::UnitHeight,
                                            !reason.empty());
        floorBrush_ = selection;
        floorBrushDeleting_ = deleting;
        floorBrushTexture_.reset();
        foundationBrushKey_ = brushKey;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Foundation brush: %s\n", error.what());
    }
}

void LiveController::SendFoundationQuote(const std::string& key, Base::Json payload) {
    if (foundationQuoteRequest_) {
        queuedFoundationQuote_ = std::pair{key, std::move(payload)};
        return;
    }
    queuedFoundationQuote_.reset();
    foundationQuoteRequestKey_ = key;
    foundationQuoteRequest_ = bridge_.Send("foundationPreview", std::move(payload));
}

void LiveController::FoundationQuoteAnswered(const Base::Json& message, bool ok) {
    if (Text(message, "id") != foundationQuoteRequest_) return;
    foundationQuoteRequest_.reset();
    const auto* result = ok ? message.Find("result") : nullptr;
    if (result && result->IsObject() && foundationQuoteRequestKey_) {
        FoundationQuote quote;
        quote.Key = *foundationQuoteRequestKey_;
        if (const auto* charge = result->Find("charge"); charge && charge->IsNumber()) quote.Charge = charge->TryInt32().value_or(0);
        quote.Refusal = Text(*result, "refused");
        quote.Lowers = Flag(*result, "lowers");
        foundationQuote_ = std::move(quote);
    }
    if (queuedFoundationQuote_) {
        auto queued = std::move(*queuedFoundationQuote_);
        queuedFoundationQuote_.reset();
        SendFoundationQuote(queued.first, std::move(queued.second));
    } else if (IsFoundationTool() && pointer_) {
        UpdateFloorPreview(*pointer_);
    }
}

void LiveController::ForgetFoundationQuote() {
    foundationQuoteKey_.reset();
    foundationQuote_.reset();
    foundationBrushKey_.reset();
}

}  // namespace SimsSDL
