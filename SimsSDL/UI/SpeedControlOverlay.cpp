#include "SimsSDL/UI/SpeedControlOverlay.hpp"

#include <algorithm>

#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/LiveUI.hpp"

namespace SimsSDL {

UniversalBackdropOverlay::UniversalBackdropOverlay(const LiveUI& ui) : ui_(ui) {
    const SimsTarga targa(ui.Content.Read("UIGraphics/cpanel/Backgrounds/UniversalBack.tga"));
    image_ = CreateImage(targa.Width(), targa.Height(), targa.Rgba());
}

void UniversalBackdropOverlay::Draw(const UIFrame& frame, std::vector<UIDraw>& draws) {
    const double top = frame.Logical().Height - 150.0;
    Append(draws, {image_, {0, top - 33, 220, 183}}, frame.Scale);
}

bool UniversalBackdropOverlay::Covers(const UIFrame& frame, CGPoint point) const {
    return CGRect{0, frame.Logical().Height - 183, 220, 183}.Contains(frame.Local(point));
}

SpeedControlOverlay::SpeedControlOverlay(LiveUI& ui) : ui_(ui) {
    for (std::size_t i = 0; i < textures_.size(); i++)
        textures_[i] = ui.LoadTexture(std::string(OriginalSpeedControl::All[i].Asset), true);
}

bool SpeedControlOverlay::NonLiveMode() const {
    return ui_.LiveModeLocked || ui_.BuyMode || ui_.BuildMode || ui_.OptionsMode || ui_.CameraVisible;
}

void SpeedControlOverlay::Draw(const UIFrame& frame, std::vector<UIDraw>& draws) {
    const bool nonLiveMode = NonLiveMode();
    const bool modalPaused = ui_.IsModalDialogBlocking;
    const int effectiveSpeed = modalPaused ? 0 : frame.Speed;
    if (!nonLiveMode && !modalPaused && frame.Speed == 0) {
        if (!livePauseStartedAt_) livePauseStartedAt_ = ui_.CurrentUptime();
    } else {
        livePauseStartedAt_.reset();
    }

    const float scale = frame.Scale;
    for (std::size_t i = 0; i < textures_.size(); i++) {
        const auto& control = OriginalSpeedControl::All[i];
        const float state = nonLiveMode                                             ? 3.0f
                            : control.Speed == effectiveSpeed                       ? 1.0f
                            : !modalPaused && ui_.HoveredSpeedControl == control.Speed ? 2.0f
                                                                                    : 0.0f;
        float row = 0;
        if (!nonLiveMode && control.Speed == 0 && control.Rows > 1) {
            if (modalPaused && frame.Speed > 0) {
                row = 1;
            } else if (frame.Speed == 0 && ui_.InterfaceEffects && livePauseStartedAt_) {
                const int halfSeconds =
                    static_cast<int>(std::max(0.0, ui_.CurrentUptime() - *livePauseStartedAt_) * 2.0);
                row = static_cast<float>(halfSeconds % control.Rows);
            }
        }
        const Base::Vector4 bounds{
            static_cast<float>(control.Position.X) * scale,
            frame.Canvas.Y - static_cast<float>(OriginalSpeedControl::PanelHeight) * scale +
                static_cast<float>(control.Position.Y) * scale,
            static_cast<float>(control.Size.Width) * scale, static_cast<float>(control.Size.Height) * scale};
        const auto columns = static_cast<float>(control.Columns), rows = static_cast<float>(control.Rows);
        draws.push_back({textures_[i], bounds, {state / columns, row / rows, 1.0f / columns, 1.0f / rows}, 1});
    }
}

bool SpeedControlOverlay::Covers(const UIFrame& frame, CGPoint point) const {
    return OriginalSpeedControl::Hit(point, {frame.Canvas.X, frame.Canvas.Y}, frame.Scale).has_value();
}

bool SpeedControlOverlay::Press(const UIFrame& frame, CGPoint point) {
    const auto speed = OriginalSpeedControl::Hit(point, {frame.Canvas.X, frame.Canvas.Y}, frame.Scale);
    if (speed && !NonLiveMode() && ui_.SpeedChosen) ui_.SpeedChosen(*speed);
    return false;
}

void SpeedControlOverlay::Hover(const UIFrame& frame, CGPoint point) {
    ui_.HoveredSpeedControl.reset();
    if (!NonLiveMode())
        ui_.HoveredSpeedControl =
            OriginalSpeedControl::Hit(point, {frame.Canvas.X, frame.Canvas.Y}, frame.Scale);
}

void SpeedControlOverlay::Leave() { ui_.HoveredSpeedControl.reset(); }

}  // namespace SimsSDL
