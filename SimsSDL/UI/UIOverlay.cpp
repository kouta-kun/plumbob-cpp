#include "SimsSDL/UI/UIOverlay.hpp"

#include <algorithm>

namespace SimsSDL {

void UILayers::Attach(UILayer layer, UIOverlay& overlay) {
    Detach(overlay);
    const auto above = std::find_if(overlays_.begin(), overlays_.end(),
                                    [&](const auto& entry) { return entry.first > layer; });
    overlays_.insert(above, {layer, &overlay});
}

void UILayers::Detach(UIOverlay& overlay) {
    std::erase_if(overlays_, [&](const auto& entry) { return entry.second == &overlay; });
    if (captured_ == &overlay) captured_ = nullptr;
}

std::vector<UIOverlay*> UILayers::Overlays() const {
    std::vector<UIOverlay*> result;
    result.reserve(overlays_.size());
    for (const auto& entry : overlays_) result.push_back(entry.second);
    return result;
}

bool UILayers::Attached(const UIOverlay* overlay) const {
    return std::any_of(overlays_.begin(), overlays_.end(), [&](const auto& entry) { return entry.second == overlay; });
}

UIOverlay* UILayers::TargetAt(CGPoint point) const {
    for (auto entry = overlays_.rbegin(); entry != overlays_.rend(); ++entry)
        if (entry->second->Modal() || entry->second->Covers(Frame, point)) return entry->second;
    return nullptr;
}

void UILayers::Draw(std::vector<UIDraw>& draws) {
    for (auto* overlay : Overlays())
        if (Attached(overlay)) overlay->Draw(Frame, draws);
}

bool UILayers::Press(CGPoint point) {
    captured_ = nullptr;
    auto* target = TargetAt(point);
    if (!target) return false;
    if (target->Press(Frame, point) && Attached(target)) captured_ = target;
    return true;
}

bool UILayers::Drag(CGPoint point) {
    if (!captured_) return false;
    captured_->Drag(Frame, point);
    return true;
}

bool UILayers::Release(CGPoint point) {
    auto* target = captured_;
    captured_ = nullptr;
    if (!target) return false;
    target->Release(Frame, point);
    return true;
}

bool UILayers::RightPress(CGPoint point) {
    auto* target = TargetAt(point);
    if (!target) return false;
    target->RightPress(Frame, point);
    return true;
}

bool UILayers::Hover(CGPoint point) {
    auto* target = TargetAt(point);
    for (auto* overlay : Overlays())
        if (overlay != target && Attached(overlay)) overlay->Leave();
    if (!target || !Attached(target)) return false;
    target->Hover(Frame, point);
    return true;
}

void UILayers::Leave() {
    for (auto* overlay : Overlays())
        if (Attached(overlay)) overlay->Leave();
}

bool UILayers::Wheel(CGPoint point, int steps) {
    auto* target = TargetAt(point);
    return target && (target->Wheel(Frame, point, steps) || target->Modal());
}

bool UILayers::KeyDown(std::uint32_t key, bool shift) {
    auto overlays = Overlays();
    for (auto overlay = overlays.rbegin(); overlay != overlays.rend(); ++overlay)
        if (Attached(*overlay) && (*overlay)->KeyDown(key, shift)) return true;
    return false;
}

double UILayers::BottomInset() const {
    double inset = 0;
    for (const auto& entry : overlays_) inset = std::max(inset, entry.second->BottomInset());
    return inset;
}

}  // namespace SimsSDL
