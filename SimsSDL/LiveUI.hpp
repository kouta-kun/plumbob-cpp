#pragma once

// LiveUI.cs: the interface drawn over the lot. So far the pause banner and the speed control; the rest arrives as
// overlays (UI/UIOverlay.hpp). Pointer positions are in canvas pixels.
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/UI/OriginalBuildOverlay.hpp"
#include "SimsSDL/UI/OriginalBuyOverlay.hpp"
#include "SimsSDL/UI/OriginalCatalogPopup.hpp"
#include "SimsSDL/UI/OriginalGameplayOverlay.hpp"
#include "SimsSDL/UI/OriginalOptionsPanelOverlay.hpp"
#include "SimsSDL/UI/OriginalUIStrings.hpp"
#include "SimsSDL/UI/SpeedControlOverlay.hpp"
#include "SimsSDL/UI/UIOverlay.hpp"

namespace SimsSDL {

class LiveUI;

// The panel's tooltips, which are drawn over the other overlays.
class PanelTooltipOverlay : public UIOverlay {
public:
    explicit PanelTooltipOverlay(LiveUI& ui) : ui_(ui) {}
    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;

private:
    LiveUI& ui_;
};

// The catalog's card and the placement error.
class CatalogPopupOverlay : public UIOverlay {
public:
    explicit CatalogPopupOverlay(LiveUI& ui) : ui_(ui) {}
    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;

private:
    LiveUI& ui_;
};

class LiveUI {
public:
    // The placed object in hand, shown over the right of the panel.
    struct DisposePanelState {
        int ObjectID = 0;
        std::string CatalogName;
        int ResaleValue = 0;
        bool Sellable = false;
        int BuildModeType = 0;
        UIImage Preview;
    };

    // Keeps a reference to the content.
    explicit LiveUI(const GameContent& content);
    LiveUI(const LiveUI&) = delete;
    LiveUI& operator=(const LiveUI&) = delete;

    const GameContent& Content;
    const OriginalUIStrings Strings;
    const SimsBitmapFont Font;  // variablesans 10, 12 and 18, and 48 where the language has it
    const SimsBitmapFont MediumFont;
    const SimsBitmapFont SplashFont;
    const SimsBitmapFont PauseFont;
    UILayers Layers;

    // Seconds; a steady clock when not set.
    std::function<double()> Clock;

    // What is being done, which decides how the controls look.
    bool BuyMode = false;
    bool BuildMode = false;
    bool OptionsMode = false;
    bool CameraVisible = false;
    bool LiveModeLocked = false;
    bool PanelMinimized = false;
    bool IsModalDialogBlocking = false;
    bool InterfaceEffects = true;  // the game option; the pause button blinks
    bool QuickTips = true;         // the game option; tooltips come at once
    std::optional<int> HoveredSpeedControl;
    std::optional<OriginalUniversalControl::Action> HoveredUniversalControl;
    bool TooltipsHidden = false;  // while a dialog or the pie menu is open
    // Called for a click on the speed control.
    std::function<void(int speed)> SpeedChosen;
    std::function<void(int sim)> SimChosen;  // a portrait was clicked
    std::function<void(int neighbor)> RelationshipPopupOpened;
    std::function<void(const std::string& token)> CancelChosen;  // a queued action was clicked
    std::function<void(OriginalUniversalControl::Action action)> ControlChosen;  // a universal control button
    // What the lot is shown as, for the buttons.
    std::string WallMode = "down";
    bool RoofsVisible = false;
    std::uint16_t RoofStyle = 16;  // the roof pattern the roof tool paints with
    int ViewLevel = 1;
    OriginalGameplayOverlay& Gameplay() { return gameplay_; }
    OriginalBuyOverlay& Buy() { return buy_; }
    const OriginalBuyOverlay& Buy() const { return buy_; }
    OriginalBuildOverlay& Build() { return build_; }
    const OriginalBuildOverlay& Build() const { return build_; }
    OriginalCatalogPopup& CatalogPopup() { return catalogPopup_; }
    OriginalOptionsPanelOverlay& OptionsPanel() { return options_; }
    const OriginalOptionsPanelOverlay& OptionsPanel() const { return options_; }
    // The catalog item in hand.
    std::optional<std::uint32_t> CatalogSelected;
    std::optional<DisposePanelState> DisposePanel;
    bool ShowsDisposePanel() const {
        return (BuyMode || BuildMode) && !OptionsMode && !CameraVisible && DisposePanel.has_value();
    }
    static CGRect DisposePanelRect(CGSize canvas) {
        return {220, canvas.Height - 100, std::max(0.0, canvas.Width - 220), 100};
    }
    // A press on the panel in buy or build mode, on the logical canvas.
    std::function<void(CGPoint point, CGSize canvas)> ModePanelPressed;
    // What the panel shows in place of the live one in buy or build mode.
    void DrawEditing(const UIFrame& frame, std::vector<UIDraw>& draws);
    // Shows a screen of its own in place of the lot's interface.
    void ShowScreen(UIOverlay* screen);

    // A BMP of the game as a texture; `transparent` keys out magenta. Throws ContentError.
    std::shared_ptr<UITexture> LoadTexture(const std::string& path, bool transparent = false) const;
    // Null when it cannot be read.
    std::shared_ptr<UITexture> TryLoadTexture(const std::string& path, bool transparent = false) const;

    static float AutomaticUIScale(int width, int height, float pixelDensity);
    static double FullscreenOverlayScale(CGSize canvas, float uiScale = 1.0f);

    // The draw list for a frame, which input is then tested against.
    std::vector<UIDraw> Draws(Base::Vector2 canvas, float scale, int speed);

    double CurrentUptime() const;
    std::optional<CGRect> PausedBannerRect(CGSize logicalCanvas) const;

private:
    enum class LotPauseMode { Live, Buy, Build, Options, Camera };

    void UpdatePausedBannerState(int speed);

    UIOverlay* screen_ = nullptr;
    std::vector<std::string> disposeStrings_;  // UIText.iff 136
    std::string disposePrompt_;
    std::vector<UIImage> disposeLines_;
    UIImage pausedBanner_;
    int pausedBannerTextWidth_ = 0;
    double pausedBannerTimeoutSeconds_ = 3;
    std::optional<LotPauseMode> lastPauseMode_;
    bool pausedBannerVisible_ = false;
    std::optional<double> pausedBannerExpiresAt_;

    OriginalBuyOverlay buy_;
    OriginalBuildOverlay build_;
    OriginalCatalogPopup catalogPopup_;
    // Attached to Layers, so they come last.
    OriginalGameplayOverlay gameplay_;
    OriginalOptionsPanelOverlay options_;
    SpeedControlOverlay speedControl_;
    PanelTooltipOverlay panelTooltips_{*this};
    CatalogPopupOverlay catalogPopupOverlay_{*this};
};

}  // namespace SimsSDL
