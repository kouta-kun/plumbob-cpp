// LiveController.WallScaffold.cs: while walls are dragged, the server is asked what they would look like built, so
// that the real walls are shown in place of a coloured line. Only one request is out at a time; the newest waits.
#include "SimsEngine/World/WallTool.hpp"
#include "SimsSDL/LiveController.hpp"

namespace SimsSDL {

namespace {

Base::Json Segment(const WallBrushSelection& selection, std::uint16_t style, std::uint16_t pattern) {
    const auto [x, y, x2, y2] = selection.Arguments();
    return Base::Json::Object({{"command", selection.Command()},
                               {"x", x},
                               {"y", y},
                               {"x2", x2},
                               {"y2", y2},
                               {"style", static_cast<int>(style)},
                               {"pattern", static_cast<int>(pattern)}});
}

}  // namespace

void LiveController::UpdateWallScaffold(const std::optional<WallBrushSelection>& line) {
    if (!wallStroke_) return;
    const auto& stroke = *wallStroke_;
    std::vector<Base::Json> segments;
    for (const auto& segment : stroke.Completed)
        if (!segment.Selection.Deleting()) segments.push_back(Segment(segment.Selection, segment.Style, segment.Pattern));
    if (line && !line->Deleting()) segments.push_back(Segment(*line, stroke.Style, stroke.Pattern));

    std::optional<Base::Json> preview;
    std::string key;
    if (!segments.empty()) {
        preview = Base::Json::Object({{"level", ViewLevel()}, {"segments", Base::Json::Array(std::move(segments))}});
        key = preview->ToString();
    }
    if (key == wallScaffoldKey_.value_or("")) return;
    wallScaffoldKey_ = preview ? std::optional(key) : std::nullopt;
    SendWallScaffold(std::move(preview));
}

void LiveController::SendWallScaffold(std::optional<Base::Json> preview) {
    if (wallScaffoldRequest_) {
        queuedWallScaffold_ = std::move(preview);
        return;
    }
    queuedWallScaffold_.reset();
    wallScaffoldRequest_ = bridge_.Send("wallPreview", Base::Json::Object({{"preview", preview ? *preview : Base::Json()}}));
}

void LiveController::WallScaffoldAnswered(const Base::Json& message) {
    wallScaffoldRequest_.reset();
    if (wallStroke_) {
        const auto* result = message.Find("result");
        const auto* error = result && result->IsObject() ? result->Find("error") : nullptr;
        const bool crosses = error && error->IsNumber() &&
                             error->TryInt32() == SimsEngine::World::WallTool::CrossesFoundationEdge;
        ShowBuildRefusal(crosses ? std::optional<std::string>("Walls can't cross the edge of a foundation.")
                                 : std::nullopt);
    }
    if (queuedWallScaffold_) {
        auto queued = std::move(*queuedWallScaffold_);
        queuedWallScaffold_.reset();
        SendWallScaffold(std::move(queued));
    }
}

// The stroke ends. Walls that are then built replace the preview themselves; otherwise it is taken away.
void LiveController::FinishWallScaffold(bool committing) {
    const bool hadPreview = wallScaffoldKey_.has_value() || (queuedWallScaffold_ && *queuedWallScaffold_);
    wallScaffoldKey_.reset();
    queuedWallScaffold_.reset();
    if (hadPreview && !committing) SendWallScaffold(std::nullopt);
}

}  // namespace SimsSDL
