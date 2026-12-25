#include "SimsSDL/LiveUI.hpp"
#include "Base/MemMark.hpp"

#include <chrono>
#include <cmath>

#include "SimsSDL/Core/OriginalUiLayouts.hpp"

namespace SimsSDL {

namespace {

constexpr int PauseTextMargin = 4;
constexpr double PauseTextTopY = 20.0;

std::optional<Base::Bytes> TryRead(const GameContent& content, const std::string& path) {
    try {
        return content.Read(path);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

SimsBitmapFont ReadFont(const GameContent& content, const std::string& path, const SimsBitmapFont& fallback) {
    if (const auto data = TryRead(content, path)) {
        try {
            return SimsBitmapFont(*data);
        } catch (const std::exception&) {
        }
    }
    return fallback;
}

SimsBitmapFont ReadPauseFont(const GameContent& content, const std::string& text, const SimsBitmapFont& fallback) {
    const int code = content.Language().Code;
    if (code == 11) return fallback;
    auto data = code == 13   ? TryRead(content, "UIGraphics/Fonts/Russian/variablesans_48.ffn")
                : code == 16 ? TryRead(content, "UIGraphics/Fonts/Polish/variablesans_48.ffn")
                             : std::nullopt;
    if (!data) data = TryRead(content, "UIGraphics/Fonts/variablesans_48.ffn");
    if (data) {
        try {
            SimsBitmapFont font(*data);
            if (font.CanRenderText(text)) return font;
        } catch (const std::exception&) {
        }
    }
    return fallback;
}

}  // namespace

void PanelTooltipOverlay::Draw(const UIFrame& frame, std::vector<UIDraw>& draws) {
    if (ui_.OptionsMode) {
        Append(draws, ui_.OptionsPanel().TooltipParts(frame.Logical(), !ui_.TooltipsHidden, ui_.QuickTips), frame.Scale);
        return;
    }
    if (!ui_.TooltipsHidden) Append(draws, ui_.Gameplay().TooltipParts(frame.Logical()), frame.Scale);
}

void CatalogPopupOverlay::Draw(const UIFrame& frame, std::vector<UIDraw>& draws) {
    if (!ui_.BuyMode && !ui_.BuildMode) return;
    auto& popup = ui_.CatalogPopup();
    popup.QuickTips = ui_.QuickTips;
    popup.InterfaceEffects = ui_.InterfaceEffects;
    // The error stays over whatever else is up; the card does not.
    if (!popup.HasPlacementError() && (ui_.ShowsDisposePanel() || ui_.TooltipsHidden)) return;
    const auto* state = ui_.Gameplay().State();
    Append(draws, popup.Parts(frame.Logical(), ui_.CurrentUptime(), state ? state->Budget : std::nullopt),
           frame.Scale);
}

void LiveUI::DrawEditing(const UIFrame& frame, std::vector<UIDraw>& draws) {
    const CGSize canvas = frame.Logical();
    const bool dispose = ShowsDisposePanel();
    const auto* state = gameplay_.State();
    auto parts = BuyMode ? buy_.Parts(canvas, state ? state->Budget : std::nullopt, CatalogSelected)
                 : BuildMode
                     ? build_.Parts(canvas, state ? state->Budget : std::nullopt, CatalogSelected,
                                    state && state->CanUndo.value_or(false), state && state->CanRedo.value_or(false))
                 : OptionsMode ? options_.Parts(canvas)
                               : std::vector<UIPart>{gameplay_.UniversalBackPart(canvas)};
    if (dispose) std::erase_if(parts, [](const UIPart& part) { return part.Rect.X >= 220; });
    Append(draws, parts, frame.Scale);
    Append(draws, gameplay_.UniversalStatusParts(canvas), frame.Scale);
    if (!dispose) return;

    const auto& held = *DisposePanel;
    const auto& preview = held.Preview;
    if (preview.Texture && preview.Size.Width > 0 && preview.Size.Height > 0) {
        const double fit = std::min(1.0, std::min(160.0 / preview.Size.Width, 92.0 / preview.Size.Height));
        const double w = std::floor(preview.Size.Width * fit), h = std::floor(preview.Size.Height * fit);
        Append(draws,
               UIPart{preview,
                      {220 + std::floor((168 - w) / 2.0), canvas.Height - 100 + std::floor((100 - h) / 2.0), w, h}},
               frame.Scale);
    }

    // Delete, sell or cannot be deleted; the second three are for build mode's things.
    const int base = held.BuildModeType == 0 ? 0 : 3;
    const int entry = !held.Sellable ? base + 2 : held.ResaleValue == 0 ? base : base + 1;
    constexpr const char* Fallbacks[] = {"Press \"Delete\" or click here \nto dispose of %.",
                                         "Press \"Delete\" or click here \nto sell % for $.",
                                         "% cannot be deleted."};
    std::string prompt = entry < static_cast<int>(disposeStrings_.size()) &&
                                 !disposeStrings_[static_cast<std::size_t>(entry)].empty()
                             ? disposeStrings_[static_cast<std::size_t>(entry)]
                             : std::string(Fallbacks[entry % 3]);
    const auto replace = [&](char mark, const std::string& with) {
        if (const auto at = prompt.find(mark); at != std::string::npos) prompt.replace(at, 1, with);
    };
    replace('%', held.CatalogName.empty() ? "<Unknown>" : held.CatalogName);
    replace('$', OriginalUIStrings::Simoleons(held.ResaleValue));
    if (prompt != disposePrompt_) {
        disposePrompt_ = prompt;
        disposeLines_.clear();
        for (const auto& line : MediumFont.WrappedLines(prompt, 390))
            disposeLines_.push_back(line.empty() ? UIImage{}
                                                 : CreateImage(MediumFont.RasterizeHiDpi(line, 195, 205, 205, 3)));
    }
    const double lineHeight = MediumFont.LineHeight();
    const double top = canvas.Height - 100 +
                       std::floor((100.0 - static_cast<double>(disposeLines_.size()) * lineHeight) / 2.0);
    for (std::size_t i = 0; i < disposeLines_.size(); i++) {
        const auto& line = disposeLines_[i];
        if (line.Size.Width <= 0) continue;
        Append(draws,
               UIPart{line,
                      {398 - 3, top + static_cast<double>(i) * lineHeight - 3, line.Size.Width, line.Size.Height}},
               frame.Scale);
    }
}

LiveUI::LiveUI(const GameContent& content)
    : Content(content),
      Strings(content),
      Font(content.Read("UIGraphics/Fonts/variablesans_10.ffn")),
      MediumFont(ReadFont(content, "UIGraphics/Fonts/variablesans_12.ffn", Font)),
      SplashFont(ReadFont(content, "UIGraphics/Fonts/variablesans_18.ffn", Font)),
      PauseFont(ReadPauseFont(content, Strings.PausedText(), MediumFont)),
      pausedBannerTimeoutSeconds_(Strings.PausedTimeoutSeconds()),
      buy_((Base::MemMark("LiveUI: fonts done, buy begin"), content), Font, Strings),
      build_((Base::MemMark("LiveUI: buy done, build begin"), content), Font, Strings),
      catalogPopup_((Base::MemMark("LiveUI: build done, catalog popup begin"), content)),
      gameplay_((Base::MemMark("LiveUI: popup done, gameplay begin"), *this)),
      options_((Base::MemMark("LiveUI: gameplay done, options begin"), content), Strings, Font, gameplay_.UniversalBackPart({0, 150}).Image),
      speedControl_((Base::MemMark("LiveUI: options done, speed control begin"), *this)) {
    Base::MemMark("LiveUI: speed control done");
    try {
        const auto text = Strings.PausedText();
        if (text.find_first_not_of(" \t\r\n") != std::string::npos) {
            const auto raster = PauseFont.RasterizeHiDpi(text, 255, 0, 0, PauseTextMargin);
            pausedBannerTextWidth_ = std::max(1, raster.LogicalWidth - 2 * PauseTextMargin);
            if (raster.LogicalWidth > 0 && raster.LogicalHeight > 0) pausedBanner_ = CreateImage(raster);
        }
    } catch (const std::exception&) {
        pausedBanner_ = {};
    }
    for (const char* path : {"GameData/UIText.iff", "UIText.iff"}) {
        const auto data = TryRead(content, path);
        if (!data) continue;
        if (const auto text = OriginalStringResource::TryParse(*data, content.Language().Code,
                                                               std::set<std::uint16_t>{136}))
            if (const auto found = text->Tables().find(136); found != text->Tables().end())
                disposeStrings_ = found->second;
        break;
    }
    options_.Clock = [this] { return CurrentUptime(); };
    Layers.Attach(UILayer::Popup, catalogPopupOverlay_);
    Layers.Attach(UILayer::Panel, gameplay_);
    Layers.Attach(UILayer::Controls, speedControl_);
    Layers.Attach(UILayer::Tooltip, panelTooltips_);
}

void LiveUI::ShowScreen(UIOverlay* screen) {
    Layers.Detach(screen_ ? *screen_ : static_cast<UIOverlay&>(gameplay_));
    Layers.Detach(speedControl_);
    Layers.Detach(panelTooltips_);
    Layers.Detach(catalogPopupOverlay_);
    screen_ = screen;
    if (screen) {
        Layers.Attach(UILayer::World, *screen);
    } else {
        Layers.Attach(UILayer::Popup, catalogPopupOverlay_);
        Layers.Attach(UILayer::Panel, gameplay_);
        Layers.Attach(UILayer::Controls, speedControl_);
        Layers.Attach(UILayer::Tooltip, panelTooltips_);
    }
}

std::shared_ptr<UITexture> LiveUI::LoadTexture(const std::string& path, bool transparent) const {
    const SimsBitmap bitmap(Content.Read(path));
    return std::make_shared<UITexture>(bitmap.Width(), bitmap.Height(),
                                       SpritePixels::PremultipliedSRGB(bitmap.Rgba(), transparent));
}

std::shared_ptr<UITexture> LiveUI::TryLoadTexture(const std::string& path, bool transparent) const {
    try {
        return LoadTexture(path, transparent);
    } catch (const std::exception&) {
        return nullptr;
    }
}

float LiveUI::AutomaticUIScale(int width, int height, float pixelDensity) {
    return OriginalUIScalingLayout::AutomaticUIScale(width, height, pixelDensity);
}

double LiveUI::FullscreenOverlayScale(CGSize canvas, float uiScale) {
    return OriginalUIScalingLayout::FullscreenOverlayScale(canvas, uiScale);
}

std::vector<UIDraw> LiveUI::Draws(Base::Vector2 canvas, float scale, int speed) {
    // Over a screen of its own the dialogs are sized to the window, as the C#'s OverlayScale does.
    const float dialogScale =
        screen_ ? static_cast<float>(FullscreenOverlayScale({canvas.X, canvas.Y}, scale)) : scale;
    Layers.Frame = {canvas, dialogScale, speed};
    std::vector<UIDraw> draws;
    UpdatePausedBannerState(speed);
    if (!screen_ && pausedBannerVisible_ && pausedBanner_.Texture) {
        if (const auto rect = PausedBannerRect(Layers.Frame.Logical()))
            draws.push_back({pausedBanner_.Texture, ScaledRect(*rect, scale), {0, 0, 1, 1}, 1});
    }
    Layers.Draw(draws);
    return draws;
}

double LiveUI::CurrentUptime() const {
    if (Clock) return Clock();
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::optional<CGRect> LiveUI::PausedBannerRect(CGSize logicalCanvas) const {
    if (!pausedBanner_.Texture) return std::nullopt;
    return CGRect{std::floor((logicalCanvas.Width - pausedBannerTextWidth_) / 2.0) - PauseTextMargin,
                  PauseTextTopY - PauseTextMargin, pausedBanner_.Size.Width, pausedBanner_.Size.Height};
}

void LiveUI::UpdatePausedBannerState(int speed) {
    const auto mode = CameraVisible    ? LotPauseMode::Camera
                      : BuildMode      ? LotPauseMode::Build
                      : BuyMode        ? LotPauseMode::Buy
                      : OptionsMode    ? LotPauseMode::Options
                      : LiveModeLocked ? LotPauseMode::Buy
                                       : LotPauseMode::Live;
    const double now = CurrentUptime();
    if (lastPauseMode_ != mode) {
        lastPauseMode_ = mode;
        switch (mode) {
            case LotPauseMode::Buy:
            case LotPauseMode::Build:
            case LotPauseMode::Camera:
                pausedBannerVisible_ = true;
                pausedBannerExpiresAt_ = now + pausedBannerTimeoutSeconds_;
                break;
            case LotPauseMode::Options:
                pausedBannerVisible_ = true;
                pausedBannerExpiresAt_.reset();
                break;
            case LotPauseMode::Live:
                pausedBannerVisible_ = speed == 0;
                pausedBannerExpiresAt_.reset();
                break;
        }
    } else if (mode == LotPauseMode::Live) {
        pausedBannerVisible_ = speed == 0;
        pausedBannerExpiresAt_.reset();
    } else if (pausedBannerExpiresAt_ && now >= *pausedBannerExpiresAt_) {
        pausedBannerVisible_ = false;
        pausedBannerExpiresAt_.reset();
    }
}

}  // namespace SimsSDL
