#include "SimsSDL/UI/OriginalPieOverlay.hpp"

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <cmath>

#include "Base/Exceptions.hpp"

namespace SimsSDL {

OriginalPieOverlay::OriginalPieOverlay(const std::vector<SimInteraction>& entries, int objectId, int selectedSim,
                                       CGPoint anchor, const SimsBitmapFont& font)
    : ObjectID(objectId), SelectedSim(selectedSim), font_(font), roots_(OriginalPieNode::Build(entries)),
      rootAnchor_(anchor), anchor_(anchor) {
    if (roots_.empty()) throw ContentError("Interaction menu has no available labels");
    Rebuild();
}

std::optional<CGPoint> OriginalPieOverlay::Center() const {
    return layout_ ? std::optional<CGPoint>(layout_->Center()) : std::nullopt;
}

OriginalPieOverlay::Label OriginalPieOverlay::MakeLabel(const std::string& text, int& budget) const {
    const int width = std::max(1, font_.TextWidth(text) + 6);
    const int height = font_.LineHeight() + 6;
    budget -= width * height * 16;
    if (budget < 0) throw ContentError("Pie menu texture memory limit exceeded");

    Base::Bytes background(static_cast<std::size_t>(width * height * 4));
    constexpr float Radius = 5.0f;
    for (int y = 0; y < height; y++) {
        const float py = y + 0.5f;
        const float dy = py < Radius ? Radius - py : (py > height - Radius ? py - (height - Radius) : 0.0f);
        for (int x = 0; x < width; x++) {
            const float px = x + 0.5f;
            const float dx = px < Radius ? Radius - px : (px > width - Radius ? px - (width - Radius) : 0.0f);
            float alpha = 1.0f;
            if (dx > 0 && dy > 0) alpha = std::clamp(0.5f - (std::sqrt(dx * dx + dy * dy) - Radius), 0.0f, 1.0f);
            const auto a = static_cast<std::uint8_t>(alpha * 255.0f + 0.5f);
            if (a == 0) continue;
            const auto offset = static_cast<std::size_t>((y * width + x) * 4);
            background[offset + 1] = 40;
            background[offset + 2] = 140;
            background[offset + 3] = a;
        }
    }

    Label label;
    label.Size = {static_cast<double>(width), static_cast<double>(height)};
    label.Background = CreateImage(width, height, background);
    constexpr SimsBitmapFont::Color Colors[3] = {{165, 195, 214}, {0, 255, 255}, {255, 255, 255}};
    for (int i = 0; i < 3; i++) label.States[i] = CreateImage(font_.RasterizeHiDpi(text, Colors[i], 3));
    return label;
}

void OriginalPieOverlay::Rebuild() {
    const std::vector<OriginalPieNode>* current = &roots_;
    const std::string* parent = nullptr;
    for (const int index : path_) {
        const auto& node = (*current)[static_cast<std::size_t>(index)];
        parent = &node.Label;
        current = &node.Children;
    }

    currentLevelCount_ = static_cast<int>(current->size());
    if (pageOffset_ >= currentLevelCount_) pageOffset_ = 0;
    const int take = std::min(PageSize, std::max(0, currentLevelCount_ - pageOffset_));
    std::vector<OriginalPieNode> nodes(current->begin() + pageOffset_, current->begin() + pageOffset_ + take);

    int budget = 64 * 1024 * 1024;
    std::vector<Label> labels;
    for (const auto& node : nodes) labels.push_back(MakeLabel(node.Label, budget));
    std::optional<Label> center;
    if (parent) center = MakeLabel(*parent, budget);

    nodes_ = std::move(nodes);
    labels_ = std::move(labels);
    centerLabel_ = std::move(center);
    Highlighted.reset();
    cursorInDeadzone_ = true;
    deadzoneAngle_ = 0;
    layout_.reset();
}

void OriginalPieOverlay::Prepare(const UIFrame& frame) {
    std::vector<CGSize> sizes;
    for (const auto& label : labels_) sizes.push_back(label.Size);
    const auto canvas = frame.Logical();
    layout_.emplace(anchor_, sizes, CGSize{canvas.Width, std::max(1.0, canvas.Height - 150.0)},
                    centerLabel_ ? std::optional<CGSize>(centerLabel_->Size) : std::nullopt, !path_.empty());
    anchor_ = layout_->Center();
}

bool OriginalPieOverlay::NextPage() {
    if (currentLevelCount_ <= PageSize) return false;
    const int next = pageOffset_ + PageSize;
    pageOffset_ = next < currentLevelCount_ ? next : 0;
    Rebuild();
    return true;
}

std::optional<CGPoint> OriginalPieOverlay::Point(const std::string& label, const UIFrame& frame) const {
    for (std::size_t i = 0; layout_ && i < nodes_.size() && i < layout_->Rectangles().size(); i++) {
        if (nodes_[i].Label != label) continue;
        const auto& rect = layout_->Rectangles()[i];
        return CGPoint{rect.MidX() * frame.Scale, rect.MidY() * frame.Scale};
    }
    return std::nullopt;
}

std::vector<std::string> OriginalPieOverlay::Labels() const {
    std::vector<std::string> names;
    for (const auto& node : nodes_) names.push_back(node.Label);
    return names;
}

OriginalPieOverlay::Choice OriginalPieOverlay::Choose(CGPoint point, const UIFrame& frame) {
    const auto local = frame.Local(point);
    const auto hit = layout_ ? layout_->Hit(local) : std::nullopt;
    // The middle of a submenu goes back.
    if (!hit && layout_ && !path_.empty() &&
        std::hypot(local.X - layout_->Center().X, local.Y - layout_->Center().Y) <= 35.0) {
        path_.pop_back();
        if (path_.empty()) anchor_ = rootAnchor_;
        pageOffset_ = 0;
        Rebuild();
        return {std::nullopt, true};
    }
    if (!hit || *hit < 0 || *hit >= static_cast<int>(nodes_.size())) return {};
    if (const auto& action = nodes_[static_cast<std::size_t>(*hit)].Action) return {action, false};

    anchor_ = local;
    path_.push_back(pageOffset_ + *hit);
    pageOffset_ = 0;
    Rebuild();
    return {std::nullopt, true};
}

void OriginalPieOverlay::Draw(const UIFrame& frame, std::vector<UIDraw>& draws) {
    Prepare(frame);
    const auto add = [&](const UIImage& image, const CGRect& rect) {
        draws.push_back({image.Texture, ScaledRect(rect, frame.Scale)});
    };
    if (!centerLabel_ && Head) {
        constexpr double Box = 152.0;
        const double aspect = Head->Size.Height > 0 ? Head->Size.Width / Head->Size.Height : 1.0;
        const auto center = layout_->Center();
        add(*Head, {center.X - Box * aspect / 2.0, center.Y - Box / 2.0, Box * aspect, Box});
    }
    if (centerLabel_) {
        const auto center = layout_->Center();
        const CGRect rect{center.X - centerLabel_->Size.Width / 2.0, center.Y - centerLabel_->Size.Height / 2.0,
                          centerLabel_->Size.Width, centerLabel_->Size.Height};
        add(centerLabel_->Background, rect);
        add(centerLabel_->States[2], rect);
    }
    for (std::size_t i = 0; i < labels_.size() && i < layout_->Rectangles().size(); i++) {
        add(labels_[i].Background, layout_->Rectangles()[i]);
        add(labels_[i].States[Highlighted == static_cast<int>(i) ? 1 : 0], layout_->Rectangles()[i]);
    }
}

bool OriginalPieOverlay::Press(const UIFrame&, CGPoint point) {
    if (Pressed) Pressed(point);
    return false;
}

void OriginalPieOverlay::RightPress(const UIFrame&, CGPoint) {
    if (RightPressed) RightPressed();
}

namespace {

constexpr double Degrees = 180.0 / 3.14159265358979323846;

Base::Vector2 Orientation(double yaw, double pitch) {
    return {static_cast<float>(std::clamp(yaw * Degrees, -60.0, 60.0)),
            static_cast<float>(std::clamp(8.0 + pitch * Degrees, -45.0, 60.0))};
}

}  // namespace

void OriginalPieOverlay::Hover(const UIFrame& frame, CGPoint point) {
    const auto local = frame.Local(point);
    Highlighted = layout_ ? layout_->Hit(local) : std::nullopt;
    if (!layout_) return;

    const double dx = local.X - layout_->Center().X, dy = local.Y - layout_->Center().Y;
    const double radius = std::hypot(dx, dy);
    constexpr double InnerRadius = 35.0;
    cursorInDeadzone_ = !Highlighted && radius <= InnerRadius;
    const double theta = radius > InnerRadius ? std::atan2(dx, -dy) : 0.0;
    const double reach = radius > InnerRadius ? std::sqrt(radius / 2000.0) : 0.0;
    double yaw = std::sin(theta) * reach, pitch = std::cos(theta) * reach;

    if (Highlighted) {
        hadHighlightedSpoke_ = true;
        deadzoneAngle_ = 0;
        const int index = *Highlighted, count = static_cast<int>(labels_.size());
        const int direction = count < 2    ? 0
                              : count == 2 ? (index & 1) << 2
                              : count < 5  ? (index & 3) * 2
                              : index > 7  ? (index & 1) << 2
                                           : index;
        // Eight ways round, clockwise from up.
        constexpr double Yaw[8] = {0, 0.4, 0.6, 0.4, 0, -0.4, -0.6, -0.4};
        constexpr double Pitch[8] = {0.6, 0.4, 0, -0.4, -0.6, -0.4, 0, 0.4};
        yaw += Yaw[direction];
        pitch += Pitch[direction];
    } else if (radius <= InnerRadius) {
        if (hadHighlightedSpoke_) {
            deadzoneAngle_ *= 0.85;
            if (std::abs(deadzoneAngle_) < 1e-4) {
                deadzoneAngle_ = 0;
                hadHighlightedSpoke_ = false;
            }
        } else {
            deadzoneAngle_ = 0;
        }
        yaw = deadzoneAngle_;
        pitch = 0;
    } else {
        deadzoneAngle_ = 0;
    }
    headOrientation_ = Orientation(yaw, pitch);
}

bool OriginalPieOverlay::TickDeadzoneRotation() {
    if (!cursorInDeadzone_ || std::abs(deadzoneAngle_) <= 1e-4) return false;
    deadzoneAngle_ *= 0.85;
    if (std::abs(deadzoneAngle_) <= 1e-4) {
        deadzoneAngle_ = 0;
        hadHighlightedSpoke_ = false;
    }
    headOrientation_ = {Orientation(deadzoneAngle_, 0).X, 8.0f};
    return true;
}

bool OriginalPieOverlay::KeyDown(std::uint32_t key, bool) { return KeyPressed && KeyPressed(key); }

}  // namespace SimsSDL
