#pragma once

// OriginalPieOverlay.cs, with the part of LiveUI.Draws that draws it. The head in the middle is the one the server
// renders; the sprite of the gameplay panel is not used.
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/UI/UIOverlay.hpp"

namespace SimsSDL {

class OriginalPieOverlay : public UIOverlay {
public:
    static constexpr int PageSize = 12;

    // `anchor` is on the logical canvas. Keeps a reference to the font. Throws ContentError with no labels.
    OriginalPieOverlay(const std::vector<SimInteraction>& entries, int objectId, int selectedSim, CGPoint anchor,
                       const SimsBitmapFont& font);

    const int ObjectID, SelectedSim;
    std::optional<int> Highlighted;

    // Input, which the controller handles. Points are in canvas pixels.
    std::function<void(CGPoint)> Pressed;
    std::function<void()> RightPressed;
    std::function<bool(std::uint32_t key)> KeyPressed;

    CGPoint Anchor() const { return anchor_; }
    // Yaw and pitch of the Sim's head in degrees, which follows the pointer.
    Base::Vector2 HeadOrientation() const { return headOrientation_; }
    // Turns the head back to the middle while the pointer rests there. True if it moved.
    bool TickDeadzoneRotation();
    std::optional<UIImage> Head;
    // Where the labels are centred, once Prepare has been called.
    std::optional<CGPoint> Center() const;
    void Prepare(const UIFrame& frame);
    bool NextPage();
    std::optional<CGPoint> Point(const std::string& label, const UIFrame& frame) const;
    std::vector<std::string> Labels() const;

    struct Choice {
        std::optional<SimInteraction> Action;
        bool KeepOpen = false;
    };
    Choice Choose(CGPoint point, const UIFrame& frame);

    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;
    bool Modal() const override { return true; }
    bool Press(const UIFrame&, CGPoint point) override;
    void RightPress(const UIFrame&, CGPoint) override;
    void Hover(const UIFrame& frame, CGPoint point) override;
    bool KeyDown(std::uint32_t key, bool shift) override;

private:
    struct Label {
        UIImage Background;
        UIImage States[3];
        CGSize Size;
    };

    Label MakeLabel(const std::string& text, int& budget) const;
    void Rebuild();

    const SimsBitmapFont& font_;
    std::vector<OriginalPieNode> roots_, nodes_;
    std::vector<Label> labels_;
    std::optional<Label> centerLabel_;
    std::optional<OriginalPieLayout> layout_;
    CGPoint rootAnchor_, anchor_;
    std::vector<int> path_;
    int pageOffset_ = 0, currentLevelCount_ = 0;
    Base::Vector2 headOrientation_{0, 8};
    double deadzoneAngle_ = 0;
    bool hadHighlightedSpoke_ = false, cursorInDeadzone_ = true;
};

}  // namespace SimsSDL
