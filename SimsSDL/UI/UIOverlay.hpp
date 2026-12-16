#pragma once

// What the C# does in LiveUI.Draws and in the input chains of LiveController, cut into overlays so that each part of
// the interface has a file of its own. An overlay is attached to a layer; layers are drawn from the first to the last
// and get the pointer and the keys from the last to the first.
#include <cstdint>
#include <utility>
#include <vector>

#include "SimsSDL/UI/UIDraw.hpp"

namespace SimsSDL {

// The canvas the interface was last drawn on.
struct UIFrame {
    Base::Vector2 Canvas;  // in pixels
    float Scale = 2;       // canvas pixels to one logical unit
    int Speed = 0;         // of the game

    CGSize Logical() const {
        return {static_cast<double>(Canvas.X / Scale), static_cast<double>(Canvas.Y / Scale)};
    }
    // A pointer position, which is in canvas pixels, on the logical canvas.
    CGPoint Local(CGPoint point) const { return {point.X / Scale, point.Y / Scale}; }
};

// In the C#'s drawing order.
enum class UILayer { World, Panel, Controls, Popup, PieMenu, Tooltip, Window, Dialog, Report, Help };

// Points are in canvas pixels.
class UIOverlay {
public:
    virtual ~UIOverlay() = default;

    virtual void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) = 0;

    // Whether the pointer at this place belongs to the overlay and not to anything below it.
    virtual bool Covers(const UIFrame&, CGPoint) const { return false; }
    // Takes all pointer input wherever it is, as a blocking dialog or an open pie menu does.
    virtual bool Modal() const { return false; }

    // Left button down where the overlay covers. True to get Drag and Release for it too.
    virtual bool Press(const UIFrame&, CGPoint) { return false; }
    virtual void Drag(const UIFrame&, CGPoint) {}
    virtual void Release(const UIFrame&, CGPoint) {}
    virtual void RightPress(const UIFrame&, CGPoint) {}
    // The pointer is where the overlay covers.
    virtual void Hover(const UIFrame&, CGPoint) {}
    // The pointer is somewhere else, or has left the window.
    virtual void Leave() {}
    // True if the wheel was used.
    virtual bool Wheel(const UIFrame&, CGPoint, int) { return false; }
    // An SDL_Keycode. True if the key was used.
    virtual bool KeyDown(std::uint32_t, bool /*shift*/) { return false; }
    // Logical units at the bottom of the canvas that do not count as lot for edge scrolling.
    virtual double BottomInset() const { return 0; }
};

class UILayers {
public:
    UIFrame Frame;

    // The overlay stays owned by the caller and must be detached before it is destroyed. Within a layer, later ones
    // are on top. Both may be called from an overlay's own methods.
    void Attach(UILayer layer, UIOverlay& overlay);
    void Detach(UIOverlay& overlay);

    void Draw(std::vector<UIDraw>& draws);

    bool Covers(CGPoint point) const { return TargetAt(point) != nullptr; }
    // Each is true if the interface took the input, so that the lot must not.
    bool Press(CGPoint point);
    bool Drag(CGPoint point);
    bool Release(CGPoint point);
    bool RightPress(CGPoint point);
    bool Hover(CGPoint point);
    void Leave();
    bool Wheel(CGPoint point, int steps);
    bool KeyDown(std::uint32_t key, bool shift);
    double BottomInset() const;
    // Between a press that an overlay keeps and its release.
    bool Captured() const { return captured_ != nullptr; }

private:
    UIOverlay* TargetAt(CGPoint point) const;
    // A copy, because overlays may attach and detach while they are called.
    std::vector<UIOverlay*> Overlays() const;
    bool Attached(const UIOverlay* overlay) const;

    std::vector<std::pair<UILayer, UIOverlay*>> overlays_;  // bottom first
    UIOverlay* captured_ = nullptr;
};

}  // namespace SimsSDL
