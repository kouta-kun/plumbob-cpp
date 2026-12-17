#include "SimsSDL/UI/OriginalOutfitPickerOverlay.hpp"

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <cmath>

#include "Base/Exceptions.hpp"

namespace SimsSDL {

namespace {

constexpr Base::Vector4 Whole{0, 0, 1, 1};
constexpr std::uint8_t NormalText[] = {195, 205, 205};
constexpr std::uint8_t PressedText[] = {0, 255, 255};
constexpr std::uint8_t HoverText[] = {255, 255, 255};

UIImage Upload(const GameContent& content, const char* path) {
    const SimsBitmap bitmap(content.Read(path));
    return CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), true);
}

UIImage Text(const std::string& value, const SimsBitmapFont& font, const std::uint8_t (&color)[3]) {
    return CreateImage(font.RasterizeHiDpi(value, {color[0], color[1], color[2]}));
}

}  // namespace

OriginalOutfitPickerOverlay::OriginalOutfitPickerOverlay(std::string token, bool pet, std::vector<std::string> names,
                                                         const GameContent& content, const SimsBitmapFont& font,
                                                         const OriginalUIStrings& strings)
    : token_(std::move(token)), pet_(pet), names_(std::move(names)) {
    if (names_.empty()) throw Base::ArgumentException("Outfit picker requires at least one name.");

    const auto titleFont = [&] {
        try {
            return SimsBitmapFont(content.Read("UIGraphics/Fonts/variablesans_12.ffn"));
        } catch (const std::exception&) {
            return font;
        }
    }();

    frame_ = Upload(content, "UIGraphics/Shared/Dlg/GenDlg.bmp");
    frameEdge_ = {std::floor(frame_.Size.Width / 3.0), std::floor(frame_.Size.Height / 3.0)};
    button_ = Upload(content, "UIGraphics/Shared/Sys/WinBtn.bmp");
    const double rawButtonFrameWidth = std::max(4.0, std::floor(button_.Size.Width / 4.0));
    const double capWidth = std::max(1.0, std::floor((rawButtonFrameWidth - 1.0) / 2.0));
    buttonCapWidth_ = capWidth;

    previousArrow_ = Upload(content, "UIGraphics/Nbhd/DesignCharSkinsLeftBtn.bmp");
    nextArrow_ = Upload(content, "UIGraphics/Nbhd/DesignCharSkinsRightBtn.bmp");
    arrowSize_ = {std::floor(previousArrow_.Size.Width / 4.0), previousArrow_.Size.Height};

    title_ = Text(strings.OutfitText(pet, 4, pet ? "Please Select Your Pet" : "Please Select Outfit"), titleFont,
                  NormalText);

    labelStrings_[Control::Next] = strings.OutfitText(pet, 0, pet ? "Next Pet" : "Next Outfit");
    labelStrings_[Control::Previous] = strings.OutfitText(pet, 1, pet ? "Previous Pet" : "Previous Outfit");
    labelStrings_[Control::Buy] = strings.OutfitText(pet, 2, pet ? "Buy Pet" : "Buy Outfit");
    labelStrings_[Control::Cancel] = strings.OutfitText(pet, 3, "Cancel");

    for (const auto control : {Control::Buy, Control::Cancel}) {
        const auto& value = labelStrings_[control];
        normalLabels_[control] = Text(value, font, NormalText);
        hoverLabels_[control] = Text(value, font, HoverText);
        pressedLabels_[control] = Text(value, font, PressedText);
    }

    const double minPadding = std::max(16.0, (capWidth - 10.0) * 2.0);
    buyButtonSize_ = {std::max(100.0, std::ceil(normalLabels_[Control::Buy].Size.Width + minPadding)),
                      button_.Size.Height};
    cancelButtonSize_ = {std::max(100.0, std::ceil(normalLabels_[Control::Cancel].Size.Width + minPadding)),
                         button_.Size.Height};
}

void OriginalOutfitPickerOverlay::Move(int delta) {
    const int count = static_cast<int>(names_.size());
    index_ = ((index_ + delta) % count + count) % count;
}

CGRect OriginalOutfitPickerOverlay::Panel(CGSize canvas) const {
    const double minButtonsWidth = buyButtonSize_.Width + cancelButtonSize_.Width + 15.0;
    const double minTitleWidth = title_.Size.Width + 5.0;
    const double requiredInner = std::max(minTitleWidth, minButtonsWidth);
    const double width = requiredInner > 300.0 ? requiredInner + 10.0 : 300.0;
    const double height = pet_ ? 300.0 : 400.0;
    return {std::floor((canvas.Width - width) / 2.0), std::floor((canvas.Height - height) / 2.0), width, height};
}

CGRect OriginalOutfitPickerOverlay::PreviewRect(CGSize canvas) const {
    const auto area = Panel(canvas);
    const double innerTop = area.MinY() + title_.Size.Height + 18.0;
    const double innerBottom = area.MaxY() - buyButtonSize_.Height - (pet_ ? 36.0 : 18.0);
    if (pet_) {
        const double left = ControlRect(Control::Previous, canvas).MaxX() + 9.0;
        const double right = ControlRect(Control::Next, canvas).MinX() - 9.0;
        return {left, innerTop, std::max(60.0, right - left), std::max(60.0, innerBottom - innerTop)};
    }
    return {std::floor(area.MidX() - 100.0), std::floor((innerTop + innerBottom - 300.0) / 2.0), 200.0, 300.0};
}

CGRect OriginalOutfitPickerOverlay::ControlRect(Control control, CGSize canvas) const {
    const auto area = Panel(canvas);
    const double buttonY = area.MaxY() - buyButtonSize_.Height - 9.0;
    const double gap = std::floor((area.Width - buyButtonSize_.Width - cancelButtonSize_.Width) / 3.0);
    const double innerTop = area.MinY() + title_.Size.Height + 18.0;
    const double innerBottom = area.MaxY() - buyButtonSize_.Height - (pet_ ? 36.0 : 18.0);
    const double arrowY = std::floor((innerTop + innerBottom - arrowSize_.Height) / 2.0);
    switch (control) {
        case Control::Previous:
            return {pet_ ? area.MinX() + 9.0 : std::floor(area.MidX() - 100.0 - 9.0 - arrowSize_.Width), arrowY,
                    arrowSize_.Width, arrowSize_.Height};
        case Control::Next:
            return {pet_ ? area.MaxX() - 9.0 - arrowSize_.Width : std::floor(area.MidX() + 100.0 + 9.0), arrowY,
                    arrowSize_.Width, arrowSize_.Height};
        case Control::Buy: return {area.MinX() + gap, buttonY, buyButtonSize_.Width, buyButtonSize_.Height};
        case Control::Cancel:
            return {area.MinX() + gap * 2.0 + buyButtonSize_.Width, buttonY, cancelButtonSize_.Width,
                    cancelButtonSize_.Height};
    }
    return {};
}

std::optional<OriginalOutfitPickerOverlay::Control> OriginalOutfitPickerOverlay::HitControl(CGPoint point,
                                                                                            CGSize canvas) const {
    for (const auto control : {Control::Previous, Control::Next, Control::Buy, Control::Cancel}) {
        const auto rect = ControlRect(control, canvas);
        if (rect.Width > 0 && rect.Height > 0 && rect.Contains(point)) return control;
    }
    return std::nullopt;
}

bool OriginalOutfitPickerOverlay::Press(const UIFrame& frame, CGPoint point) {
    pressed_ = HitControl(frame.Local(point), frame.Logical());
    return true;
}

void OriginalOutfitPickerOverlay::Release(const UIFrame& frame, CGPoint point) {
    pressed_.reset();
    const auto hit = HitControl(frame.Local(point), frame.Logical());
    if (hit && OnAction) {
        switch (*hit) {
            case Control::Previous: OnAction({ActionKind::Previous, 0}); break;
            case Control::Next: OnAction({ActionKind::Next, 0}); break;
            case Control::Buy: OnAction({ActionKind::Buy, index_}); break;
            case Control::Cancel: OnAction({ActionKind::Cancel, 0}); break;
        }
    }
}

void OriginalOutfitPickerOverlay::Hover(const UIFrame& frame, CGPoint point) {
    hovered_ = HitControl(frame.Local(point), frame.Logical());
}

void OriginalOutfitPickerOverlay::Leave() {
    hovered_.reset();
    pressed_.reset();
}

bool OriginalOutfitPickerOverlay::KeyDown(std::uint32_t key, bool) {
    std::optional<Action> action;
    if (key == SDLK_LEFT) action = Action{ActionKind::Previous, 0};
    else if (key == SDLK_RIGHT) action = Action{ActionKind::Next, 0};
    else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) action = Action{ActionKind::Buy, index_};
    else if (key == SDLK_ESCAPE) action = Action{ActionKind::Cancel, 0};
    if (action && OnAction) OnAction(*action);
    return true;
}

std::optional<OriginalOutfitPickerOverlay::Action> OriginalOutfitPickerOverlay::Key(const std::string& key) const {
    if (key == "\xEF\x9C\x82") return Action{ActionKind::Previous, 0};  // U+F702
    if (key == "\xEF\x9C\x83") return Action{ActionKind::Next, 0};      // U+F703
    if (key == "\r" || key == "\n") return Action{ActionKind::Buy, index_};
    if (key == "\x1b") return Action{ActionKind::Cancel, 0};
    return std::nullopt;
}

std::optional<std::pair<std::string, CGRect>> OriginalOutfitPickerOverlay::Tooltip(CGSize canvas) const {
    if (!hovered_ || (*hovered_ != Control::Previous && *hovered_ != Control::Next)) return std::nullopt;
    const auto& text = labelStrings_.at(*hovered_);
    if (text.empty()) return std::nullopt;
    return std::make_pair(text, ControlRect(*hovered_, canvas));
}

std::vector<std::pair<std::string, CGRect>> OriginalOutfitPickerOverlay::Controls(CGSize canvas) const {
    std::vector<std::pair<std::string, CGRect>> result;
    for (const auto control : {Control::Previous, Control::Next, Control::Buy, Control::Cancel}) {
        auto label = labelStrings_.at(control);
        if (control == Control::Buy) label += ": " + names_[static_cast<std::size_t>(index_)];
        result.emplace_back(std::move(label), ControlRect(control, canvas));
    }
    return result;
}

void OriginalOutfitPickerOverlay::Draw(const UIFrame& uiFrame, std::vector<UIDraw>& draws) {
    const CGSize canvas = uiFrame.Logical();
    const float scale = uiFrame.Scale;
    const auto area = Panel(canvas);
    const double ew = std::min(frameEdge_.Width, std::floor(area.Width / 3.0));
    const double eh = std::min(frameEdge_.Height, std::floor(area.Height / 3.0));
    const double xs[] = {area.MinX(), area.MinX() + ew, area.MaxX() - ew, area.MaxX()};
    const double ys[] = {area.MinY(), area.MinY() + eh, area.MaxY() - eh, area.MaxY()};

    std::vector<UIPart> items;
    for (int row = 0; row < 3; row++) {
        for (int column = 0; column < 3; column++) {
            const double w = xs[column + 1] - xs[column];
            const double h = ys[row + 1] - ys[row];
            if (w <= 0.0 || h <= 0.0) continue;
            items.push_back({frame_, {xs[column], ys[row], w, h},
                             {column / 3.0f, row / 3.0f, 1.0f / 3.0f, 1.0f / 3.0f}});
        }
    }
    items.push_back({title_,
                     {std::floor(area.MidX() - title_.Size.Width / 2.0), area.MinY() + 9.0, title_.Size.Width,
                      title_.Size.Height}});

    for (const auto control : {Control::Previous, Control::Next}) {
        const auto& sheet = control == Control::Previous ? previousArrow_ : nextArrow_;
        const float uvX = pressed_ == control ? 0.25f : (hovered_ == control ? 0.50f : 0.0f);
        items.push_back({sheet, ControlRect(control, canvas), {uvX, 0, 0.25f, 1}});
    }

    constexpr float uFrame = 0.25f;
    const float uCap = static_cast<float>(buttonCapWidth_ / button_.Size.Width);
    const float uMid = std::max(0.0f, uFrame - uCap * 2.0f);
    for (const auto control : {Control::Buy, Control::Cancel}) {
        const auto box = ControlRect(control, canvas);
        const bool isPressed = pressed_ == control, isHovered = hovered_ == control;
        const float uvBase = isPressed ? 0.25f : (isHovered ? 0.50f : 0.0f);
        const double cap = std::min(buttonCapWidth_, std::floor(box.Width / 2.0));
        const double midW = std::max(0.0, box.Width - cap * 2.0);
        items.push_back({button_, {box.MinX(), box.MinY(), cap, box.Height}, {uvBase, 0, uCap, 1}});
        if (midW > 0.0)
            items.push_back({button_, {box.MinX() + cap, box.MinY(), midW, box.Height}, {uvBase + uCap, 0, uMid, 1}});
        items.push_back({button_, {box.MaxX() - cap, box.MinY(), cap, box.Height},
                         {uvBase + uFrame - uCap, 0, uCap, 1}});
        const auto& label = isPressed ? pressedLabels_.at(control) : isHovered ? hoverLabels_.at(control) : normalLabels_.at(control);
        const double shift = isPressed ? 2.0 : 0.0;
        items.push_back({label,
                         {std::floor(box.MidX() - label.Size.Width / 2.0) + shift,
                          std::floor(box.MidY() - label.Size.Height / 2.0) + shift, label.Size.Width,
                          label.Size.Height}});
    }

    Append(draws, items, scale);
    if (OnDrawn) OnDrawn(static_cast<int>(draws.size()) - 1, ScaledRect(PreviewRect(canvas), scale));
}

}  // namespace SimsSDL
