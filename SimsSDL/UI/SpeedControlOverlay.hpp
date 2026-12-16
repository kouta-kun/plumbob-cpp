#pragma once

// The speed control of the control panel (LiveUI.Draws and LiveController in the C#), and the art behind it.
#include <array>
#include <memory>
#include <optional>

#include "SimsSDL/UI/UIOverlay.hpp"

namespace SimsSDL {

class LiveUI;

// The round corner of the control panel, which the panel's own overlay is to take over (the C# draws it as part of
// OriginalGameplayOverlay).
class UniversalBackdropOverlay : public UIOverlay {
public:
    explicit UniversalBackdropOverlay(const LiveUI& ui);
    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;
    bool Covers(const UIFrame& frame, CGPoint point) const override;

private:
    const LiveUI& ui_;
    UIImage image_;
};

class SpeedControlOverlay : public UIOverlay {
public:
    explicit SpeedControlOverlay(LiveUI& ui);
    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;
    bool Covers(const UIFrame& frame, CGPoint point) const override;
    bool Press(const UIFrame& frame, CGPoint point) override;
    void Hover(const UIFrame& frame, CGPoint point) override;
    void Leave() override;

private:
    // Buy, build, options and camera mode grey the control out.
    bool NonLiveMode() const;

    LiveUI& ui_;
    std::array<std::shared_ptr<UITexture>, 4> textures_;
    std::optional<double> livePauseStartedAt_;
};

}  // namespace SimsSDL
