#include "SimsSDL/UI/OriginalSavesOverlay.hpp"

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>

#include "SimsSDL/Core/PlacementTooltip.hpp"
#include "SimsSimulation/Neighborhoods.hpp"

namespace SimsSDL {

namespace {

constexpr int PanelW = 768, PanelH = 468;
constexpr int WellX = 16, WellY = 46, WellW = 736, WellH = 342;
constexpr int CardW = 214, CardH = 316;
constexpr double CardGap = 13, CardY = 59;
constexpr int MaxVisibleCards = 3;
constexpr int MapFrameW = 190, MapFrameH = 134, MapBorderPx = 2;
constexpr int PortraitFrameSize = 29;
constexpr double PortraitGap = 3;
constexpr int MaxCardPortraits = 6;
constexpr double FontPadding = 3;
constexpr int NewW = MapFrameW - MapBorderPx * 2, NewH = MapFrameH - MapBorderPx * 2;

struct Rgba {
    std::uint8_t R, G, B, A;
};

double Seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

SimsBitmapFont Font(const GameContent& content, const char* path, const char* fallback) {
    try {
        return SimsBitmapFont(content.Read(path));
    } catch (const std::exception&) {
        return SimsBitmapFont(content.Read(fallback));
    }
}

UIImage Bitmap(const GameContent& content, const std::string& path) {
    const SimsBitmap bitmap(content.Read(path));
    return CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), true);
}

// A rectangle with rounded corners and a border, smoothed at the corners.
UIImage RoundedBox(int w, int h, float radius, float border, Rgba fill, Rgba rim) {
    Base::Bytes rgba(static_cast<std::size_t>(w) * h * 4);
    const float hw = w * 0.5f, hh = h * 0.5f;
    for (int y = 0; y < h; y++) {
        const float qy = std::abs(y + 0.5f - hh) - (hh - radius);
        for (int x = 0; x < w; x++) {
            const float qx = std::abs(x + 0.5f - hw) - (hw - radius);
            const float d = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) +
                            std::min(std::max(qx, qy), 0.0f) - radius;
            const float coverage = std::clamp(0.5f - d, 0.0f, 1.0f);
            if (coverage <= 0) continue;
            const Rgba& c = d > -border ? rim : fill;
            auto* out = &rgba[(static_cast<std::size_t>(y) * w + x) * 4];
            out[0] = c.R;
            out[1] = c.G;
            out[2] = c.B;
            out[3] = static_cast<std::uint8_t>(std::lround(c.A * coverage));
        }
    }
    return CreateImage(w, h, rgba);
}

// A dimmed piece of the game's neighborhood map with a plus sign.
UIImage NewTownPreview(const GameContent& content, const std::string& gameRoot) {
    constexpr int outW = NewW, outH = NewH;
    Base::Bytes rgba(static_cast<std::size_t>(outW) * outH * 4);
    for (std::size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
    try {
        std::error_code ignored;
        const bool unleashed = std::filesystem::is_directory(gameRoot + "/ExpansionPack5", ignored);
        const SimsBitmap map(content.Read(unleashed ? "UIGraphics/Community/NScreen_unleashed.bmp"
                                                    : "UIGraphics/Nbhd/NScreen.BMP"));
        if (map.Width() >= 64 && map.Height() >= 64) {
            const int cropW = unleashed ? 420 : map.Width() - 48;
            const int cropH = static_cast<int>(std::lround(cropW * (NewH / static_cast<double>(NewW))));
            const int cropX = unleashed ? std::clamp(592 - cropW / 2, 0, std::max(0, map.Width() - cropW)) : 24;
            const int cropY = unleashed ? std::clamp(192 - cropH / 2, 36, std::max(36, map.Height() - cropH)) : 44;
            for (int y = 0; y < outH; y++) {
                const int sy = std::clamp(cropY + y * cropH / outH, 0, map.Height() - 1);
                for (int x = 0; x < outW; x++) {
                    const int sx = std::clamp(cropX + x * cropW / outW, 0, map.Width() - 1);
                    const auto* from = &map.Rgba()[(static_cast<std::size_t>(sy) * map.Width() + sx) * 4];
                    auto* to = &rgba[(static_cast<std::size_t>(y) * outW + x) * 4];
                    to[0] = static_cast<std::uint8_t>(from[0] * 48 / 100);
                    to[1] = static_cast<std::uint8_t>(from[1] * 52 / 100);
                    to[2] = static_cast<std::uint8_t>(std::min(255, from[2] * 60 / 100 + 28));
                }
            }
        }
    } catch (const std::exception&) {
    }
    for (int y = 0; y < outH; y++) {
        for (int x = 0; x < outW; x++) {
            const int dx = std::abs(x - outW / 2), dy = std::abs(y - outH / 2);
            if (!((dx <= 14 && dy <= 3) || (dx <= 3 && dy <= 14))) continue;
            auto* to = &rgba[(static_cast<std::size_t>(y) * outW + x) * 4];
            to[0] = 245;
            to[1] = 250;
            to[2] = 255;
        }
    }
    return CreateImage(outW, outH, rgba);
}

std::string LastPlayed(const std::optional<std::chrono::system_clock::time_point>& time, bool hasSavedLots) {
    const char* never = hasSavedLots ? "" : "Not played yet";
    if (!time) return never;
    const std::time_t then = std::chrono::system_clock::to_time_t(*time);
    const std::time_t now = std::time(nullptr);
    std::tm local{}, today{};
    localtime_r(&then, &local);
    localtime_r(&now, &today);
    if (local.tm_year + 1900 < 1999) return never;

    static constexpr const char* Months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                             "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const std::string verb = hasSavedLots ? "Saved" : "Updated";
    const int hour = local.tm_hour % 12 == 0 ? 12 : local.tm_hour % 12;
    const std::string clock = std::to_string(hour) + ":" + (local.tm_min < 10 ? "0" : "") +
                              std::to_string(local.tm_min) + (local.tm_hour < 12 ? " AM" : " PM");
    const auto day = [](std::tm date) {
        date.tm_hour = 12;
        date.tm_min = date.tm_sec = 0;
        return std::mktime(&date);
    };
    const long days = std::lround(std::difftime(day(today), day(local)) / 86400.0);
    if (days == 0) return verb + " Today, " + clock;
    if (days == 1) return verb + " Yesterday, " + clock;
    const std::string date = std::string(Months[local.tm_mon]) + " " + std::to_string(local.tm_mday);
    if (local.tm_year == today.tm_year) return verb + " " + date + ", " + clock;
    return verb + " " + date + ", " + std::to_string(local.tm_year + 1900);
}

std::string Ellipsize(const std::string& value, const SimsBitmapFont& font, int maxPixels) {
    if (value.empty() || font.TextWidth(value) <= maxPixels) return value;
    const int budget = std::max(8, maxPixels - font.TextWidth("..."));
    std::size_t length = value.size();
    while (length > 1 && font.TextWidth(std::string_view(value).substr(0, length)) > budget) {
        // Back over a whole UTF-8 character.
        do length--;
        while (length > 1 && (static_cast<unsigned char>(value[length]) & 0xC0) == 0x80);
    }
    while (length > 0 && value[length - 1] == ' ') length--;
    return value.substr(0, length) + "...";
}

std::vector<std::string> FamilyNameLines(const std::vector<std::string>& names, const SimsBitmapFont& font,
                                         int maxWidth) {
    std::vector<std::string> lines;
    std::string current;
    std::size_t consumed = 0;
    for (std::size_t i = 0; i < names.size(); i++) {
        const std::string candidate = current.empty() ? names[i] : current + ", " + names[i];
        if (font.TextWidth(candidate) <= maxWidth) {
            current = candidate;
            consumed = i + 1;
            continue;
        }
        if (!lines.empty()) break;
        if (current.empty()) {
            lines.push_back(Ellipsize(names[i], font, maxWidth));
        } else {
            lines.push_back(current + ",");
            current = names[i];
        }
        consumed = i + 1;
    }
    if (current.empty() || lines.size() >= 2) return lines;
    if (consumed >= names.size()) {
        lines.push_back(Ellipsize(current, font, maxWidth));
        return lines;
    }
    const std::string more = " +" + std::to_string(names.size() - consumed);
    if (font.TextWidth(current + more) <= maxWidth)
        lines.push_back(current + more);
    else
        lines.push_back(Ellipsize(current, font, std::max(24, maxWidth - font.TextWidth(more) - 4)) + more);
    return lines;
}

CGRect CardRect(int slot, int visibleCount) {
    const double total = visibleCount * CardW + std::max(0, visibleCount - 1) * CardGap;
    return {std::round((PanelW - total) * 0.5) + slot * (CardW + CardGap), CardY, CardW, CardH};
}

CGRect TitleHitRect(const CGRect& card) { return {card.X + 12, card.Y + 148, card.Width - 24, 24}; }
CGRect LeftArrowRect() { return {19, WellY + std::round((WellH - 47.0) * 0.5), 29, 47}; }
CGRect RightArrowRect() { return {PanelW - 19.0 - 28.0, WellY + std::round((WellH - 46.0) * 0.5), 28, 46}; }

int ButtonFrame(bool enabled, bool hovered, bool pressed) {
    if (!enabled) return 3;
    if (pressed) return 1;
    return hovered ? 2 : 0;
}

}  // namespace

namespace {
constexpr const char* FontFallback = "UIGraphics/Fonts/variablesans_10.ffn";
}

OriginalSavesOverlay::OriginalSavesOverlay(const GameContent& content, std::string gameRoot, std::string dataRoot,
                                           std::string profileId, int currentNeighborhood, bool quickTips)
    : content_(content),
      gameRoot_(std::move(gameRoot)),
      dataRoot_(std::move(dataRoot)),
      profileId_(std::move(profileId)),
      quickTips_(quickTips),
      font16_(Font(content, "UIGraphics/Fonts/variablesans_16.ffn", FontFallback)),
      font12_(Font(content, "UIGraphics/Fonts/variablesans_12.ffn", FontFallback)),
      font10_(content.Read(FontFallback)),
      font09_(Font(content, "UIGraphics/Fonts/variablesans_09.ffn", FontFallback)),
      tooltipFont_(Font(content, "UIGraphics/Fonts/variablesans_08.ffn", FontFallback)) {
    dim_ = CreateImage(1, 1, Base::Bytes{0, 4, 24, 138});
    panel_ = RoundedBox(PanelW, PanelH, 12, 3, {24, 36, 100, 252}, {132, 138, 170, 255});
    well_ = RoundedBox(WellW, WellH, 7.5f, 1.5f, {6, 14, 58, 255}, {70, 82, 140, 255});
    cards_[0] = RoundedBox(CardW, CardH, 6, 1, {16, 28, 86, 255}, {72, 86, 146, 255});
    cards_[1] = RoundedBox(CardW, CardH, 6, 1, {28, 44, 112, 255}, {170, 178, 210, 255});
    cards_[2] = RoundedBox(CardW, CardH, 6, 2, {34, 56, 132, 255}, {0, 225, 235, 255});
    mapFrames_[0] = RoundedBox(MapFrameW, MapFrameH, 4.5f, MapBorderPx, {0, 0, 36, 255}, {132, 138, 170, 255});
    mapFrames_[1] = RoundedBox(MapFrameW, MapFrameH, 4.5f, MapBorderPx, {0, 0, 36, 255}, {242, 242, 245, 255});
    mapFrames_[2] = RoundedBox(MapFrameW, MapFrameH, 4.5f, MapBorderPx, {0, 0, 36, 255}, {0, 242, 245, 255});
    badge_ = RoundedBox(64, 16, 7.5f, 1.25f, {2, 12, 78, 224}, {0, 225, 235, 255});
    newTownPreview_ = NewTownPreview(content, gameRoot_);
    scrapLeft_ = Bitmap(content, "UIGraphics/CPanel/Buttons/ScrapLeft.bmp");
    scrapRight_ = Bitmap(content, "UIGraphics/CPanel/Buttons/ScrapRight.bmp");
    try {
        peopleTemplate_ = Bitmap(content, "UIGraphics/cpanel/People/PeopleTemplate.bmp");
    } catch (const std::exception&) {
        peopleTemplate_ = dim_;
    }

    selectedNeighborhood_ = std::max(1, currentNeighborhood);
    Refresh(currentNeighborhood, selectedNeighborhood_);
}

void OriginalSavesOverlay::Refresh(int activeNeighborhood, std::optional<int> focusNeighborhood) {
    activeNeighborhood_ = std::max(1, activeNeighborhood);
    mapPreviews_.clear();
    portraits_.clear();
    Leave();

    neighborhoods_ = SaveManager::DiscoverNeighborhoods(gameRoot_, dataRoot_, profileId_, activeNeighborhood_,
                                                        static_cast<std::uint8_t>(content_.Language().Code));

    const auto has = [this](int number) {
        return std::ranges::any_of(neighborhoods_, [number](const auto& n) { return n.Number == number; });
    };
    const int wanted = focusNeighborhood.value_or(selectedNeighborhood_);
    if (has(wanted))
        selectedNeighborhood_ = wanted;
    else if (has(activeNeighborhood_))
        selectedNeighborhood_ = activeNeighborhood_;
    else if (!neighborhoods_.empty())
        selectedNeighborhood_ = neighborhoods_.front().Number;
    EnsureSelectedVisible();
}

// --- layout ------------------------------------------------------------------------------------------------------

OriginalSavesOverlay::Transformed OriginalSavesOverlay::Transform(CGSize canvas) const {
    const double fit = std::min((canvas.Width - 32.0) / PanelW, (canvas.Height - 32.0) / PanelH);
    const double factor = std::max(0.5, std::min(UIScale > 0 ? static_cast<double>(UIScale) : 1.0, fit));
    return {std::round((canvas.Width - PanelW * factor) * 0.5), std::round((canvas.Height - PanelH * factor) * 0.5),
            factor};
}

CGPoint OriginalSavesOverlay::Logical(CGPoint point, CGSize canvas) const {
    const auto [left, top, factor] = Transform(canvas);
    return {(point.X - left) / factor, (point.Y - top) / factor};
}

int OriginalSavesOverlay::VisibleCardCount() const { return std::min(MaxVisibleCards, TotalItems()); }
bool OriginalSavesOverlay::CanScrollRight() const { return carouselOffset_ + MaxVisibleCards < TotalItems(); }

void OriginalSavesOverlay::Scroll(int delta) {
    carouselOffset_ = std::clamp(carouselOffset_ + delta, 0, std::max(0, TotalItems() - MaxVisibleCards));
}

const SaveManager::NeighborhoodSummary* OriginalSavesOverlay::SelectedItem() const {
    for (const auto& neighborhood : neighborhoods_)
        if (neighborhood.Number == selectedNeighborhood_) return &neighborhood;
    return nullptr;
}

void OriginalSavesOverlay::EnsureSelectedVisible() {
    for (int i = 0; i < static_cast<int>(neighborhoods_.size()); i++) {
        if (neighborhoods_[static_cast<std::size_t>(i)].Number != selectedNeighborhood_) continue;
        if (i < carouselOffset_)
            carouselOffset_ = i;
        else if (i >= carouselOffset_ + MaxVisibleCards)
            carouselOffset_ = i - MaxVisibleCards + 1;
    }
    Scroll(0);
}

std::vector<OriginalSavesOverlay::ButtonSpec> OriginalSavesOverlay::ActiveDeckButtons() const {
    constexpr double y = 401, h = 48;
    std::vector<ButtonSpec> specs{{DeckButton::Cancel, "Cancel", "Back to Neighborhood", {20, y, 104, h}, false, true}};
    if (!SelectedItem()) return specs;

    const bool canCopy = static_cast<int>(neighborhoods_.size()) < SimsSimulation::Neighborhoods::Maximum;
    const bool several = neighborhoods_.size() > 1;
    specs.push_back({DeckButton::Copy, "Copy", "Duplicate Selected Neighborhood", {several ? 332.0 : 436.0, y, 96, h},
                     false, canCopy});
    specs.push_back({DeckButton::Reset, "Reset", "Reset Selected Neighborhood", {several ? 436.0 : 540.0, y, 96, h},
                     false, true});
    if (several)
        specs.push_back({DeckButton::Delete, "Delete", "Delete Selected Neighborhood", {540, y, 96, h}, false, true});
    specs.push_back({DeckButton::Play, "Play", "Load Selected Neighborhood", {644, y, 104, h}, true, true});
    return specs;
}

std::vector<std::pair<std::string, CGRect>> OriginalSavesOverlay::Controls(CGSize canvas) const {
    const auto [left, top, factor] = Transform(canvas);
    const auto screen = [&](const CGRect& r) {
        return CGRect{left + r.X * factor, top + r.Y * factor, r.Width * factor, r.Height * factor};
    };
    std::vector<std::pair<std::string, CGRect>> list;
    for (int slot = 0; slot < VisibleCardCount(); slot++) {
        const int index = carouselOffset_ + slot;
        if (index >= TotalItems()) continue;
        const auto card = CardRect(slot, VisibleCardCount());
        if (index < static_cast<int>(neighborhoods_.size())) {
            const auto& name = neighborhoods_[static_cast<std::size_t>(index)].Name;
            list.emplace_back("Rename " + name, screen(TitleHitRect(card)));
            list.emplace_back("Select " + name, screen({card.X, card.Y, card.Width, 148}));
        } else {
            list.emplace_back("New Neighborhood", screen(card));
        }
    }
    if (CanScrollLeft()) list.emplace_back("Previous Neighborhoods", screen(LeftArrowRect()));
    if (CanScrollRight()) list.emplace_back("Next Neighborhoods", screen(RightArrowRect()));
    for (const auto& spec : ActiveDeckButtons()) list.emplace_back(spec.Label, screen(spec.Rect));
    return list;
}

// --- input -------------------------------------------------------------------------------------------------------

void OriginalSavesOverlay::Hover(const UIFrame& frame, CGPoint point) {
    const auto local = Logical(point, {frame.Canvas.X, frame.Canvas.Y});
    hoveredSlot_.reset();
    hoveredTitle_ = false;
    hoveredButton_.reset();
    hoveredArrow_.reset();

    std::string tip;
    CGPoint anchor{};
    for (int slot = 0; slot < VisibleCardCount(); slot++) {
        const int index = carouselOffset_ + slot;
        const auto card = CardRect(slot, VisibleCardCount());
        if (index >= TotalItems() || !card.Contains(local)) continue;
        hoveredSlot_ = index;
        if (index < static_cast<int>(neighborhoods_.size()) && TitleHitRect(card).Contains(local)) {
            hoveredTitle_ = true;
            tip = "Click to Rename";
            anchor = {card.MidX(), card.Y + 150};
        } else if (index == static_cast<int>(neighborhoods_.size())) {
            tip = "Create New Neighborhood";
            anchor = {card.MidX(), card.Y};
        }
        break;
    }

    if (CanScrollLeft() && LeftArrowRect().Contains(local)) {
        hoveredArrow_ = -1;
        tip = "Previous Neighborhoods";
        anchor = {LeftArrowRect().MidX(), LeftArrowRect().Y};
    } else if (CanScrollRight() && RightArrowRect().Contains(local)) {
        hoveredArrow_ = 1;
        tip = "Next Neighborhoods";
        anchor = {RightArrowRect().MidX(), RightArrowRect().Y};
    }

    for (const auto& spec : ActiveDeckButtons()) {
        if (!spec.Rect.Contains(local)) continue;
        if (spec.Enabled) hoveredButton_ = spec.Id;
        tip = spec.Tooltip;
        anchor = {spec.Rect.MidX(), spec.Rect.Y};
        break;
    }

    if (tip.empty()) {
        tooltip_.reset();
        tooltipStartedAt_.reset();
    } else if (!tooltip_ || tooltip_->first != tip) {
        tooltip_ = {tip, anchor};
        tooltipStartedAt_.reset();
    }
}

void OriginalSavesOverlay::Leave() {
    hoveredSlot_.reset();
    hoveredTitle_ = false;
    hoveredButton_.reset();
    pressedButton_.reset();
    hoveredArrow_.reset();
    pressedArrow_.reset();
    tooltip_.reset();
    tooltipStartedAt_.reset();
}

bool OriginalSavesOverlay::Press(const UIFrame& frame, CGPoint point) {
    const auto local = Logical(point, {frame.Canvas.X, frame.Canvas.Y});
    pressedButton_.reset();
    pressedArrow_.reset();
    if (CanScrollLeft() && LeftArrowRect().Contains(local)) pressedArrow_ = -1;
    if (CanScrollRight() && RightArrowRect().Contains(local)) pressedArrow_ = 1;
    for (const auto& spec : ActiveDeckButtons())
        if (spec.Enabled && spec.Rect.Contains(local)) pressedButton_ = spec.Id;
    return true;
}

void OriginalSavesOverlay::Release(const UIFrame& frame, CGPoint point) {
    pressedButton_.reset();
    pressedArrow_.reset();
    Click(Logical(point, {frame.Canvas.X, frame.Canvas.Y}));
    Hover(frame, point);
}

void OriginalSavesOverlay::Click(CGPoint local) {
    if (local.X < 0 || local.X > PanelW || local.Y < 0 || local.Y > PanelH) {
        action_ = Action{};
        return;
    }
    if (CanScrollLeft() && LeftArrowRect().Contains(local)) return Scroll(-1);
    if (CanScrollRight() && RightArrowRect().Contains(local)) return Scroll(1);

    for (int slot = 0; slot < VisibleCardCount(); slot++) {
        const int index = carouselOffset_ + slot;
        const auto card = CardRect(slot, VisibleCardCount());
        if (index >= TotalItems() || !card.Contains(local)) continue;
        if (index == static_cast<int>(neighborhoods_.size())) {
            action_ = Action{ActionKind::RequestCreateNeighborhood};
            return;
        }
        const auto& clicked = neighborhoods_[static_cast<std::size_t>(index)];
        selectedNeighborhood_ = clicked.Number;
        if (TitleHitRect(card).Contains(local)) {
            action_ = Action{ActionKind::RequestRenameNeighborhood, clicked.Number, clicked.Name};
            return;
        }
        const double now = Seconds();
        const bool doubleClick = lastClicked_ == clicked.Number && now - lastClickSeconds_ <= 0.45;
        lastClicked_ = clicked.Number;
        lastClickSeconds_ = now;
        if (doubleClick)
            action_ = clicked.IsActive ? Action{} : Action{ActionKind::PlayNeighborhood, clicked.Number};
        return;
    }

    for (const auto& spec : ActiveDeckButtons()) {
        if (!spec.Enabled || !spec.Rect.Contains(local)) continue;
        const auto* selected = SelectedItem();
        if (spec.Id == DeckButton::Cancel) {
            action_ = Action{};
        } else if (selected) {
            ActionKind kind = ActionKind::PlayNeighborhood;
            if (spec.Id == DeckButton::Copy) kind = ActionKind::DuplicateNeighborhood;
            if (spec.Id == DeckButton::Reset) kind = ActionKind::RequestResetNeighborhood;
            if (spec.Id == DeckButton::Delete) kind = ActionKind::RequestDeleteNeighborhood;
            action_ = spec.Id == DeckButton::Play && selected->IsActive
                          ? Action{}
                          : Action{kind, selected->Number, selected->Name};
        }
        return;
    }
}

bool OriginalSavesOverlay::Wheel(const UIFrame&, CGPoint, int steps) {
    if (steps != 0 && TotalItems() > MaxVisibleCards) Scroll(steps > 0 ? -1 : 1);
    return true;
}

bool OriginalSavesOverlay::KeyDown(std::uint32_t key, bool) {
    const auto* selected = SelectedItem();
    const bool up = key == SDLK_UP || key == SDLK_LEFT, down = key == SDLK_DOWN || key == SDLK_RIGHT;
    if (key == SDLK_ESCAPE) {
        action_ = Action{};
    } else if ((key == SDLK_BACKSPACE || key == SDLK_DELETE) && selected && neighborhoods_.size() > 1) {
        action_ = Action{ActionKind::RequestDeleteNeighborhood, selected->Number, selected->Name};
    } else if ((up || down) && !neighborhoods_.empty()) {
        const int current = selected ? static_cast<int>(selected - neighborhoods_.data()) : -1;
        const int next = current < 0 ? 0
                                     : std::clamp(current + (up ? -1 : 1), 0,
                                                  static_cast<int>(neighborhoods_.size()) - 1);
        selectedNeighborhood_ = neighborhoods_[static_cast<std::size_t>(next)].Number;
        EnsureSelectedVisible();
    } else if ((key == SDLK_RETURN || key == SDLK_KP_ENTER) && selected) {
        action_ = selected->IsActive ? Action{} : Action{ActionKind::PlayNeighborhood, selected->Number};
    }
    return true;
}

// --- drawing -----------------------------------------------------------------------------------------------------

namespace {
// The colors of the interface's text.
constexpr std::uint8_t Normal[] = {195, 205, 205}, Hot[] = {255, 255, 255}, Selected[] = {0, 255, 255},
                       Muted[] = {142, 154, 192}, Soft[] = {172, 184, 214}, Disabled[] = {108, 120, 152};
}  // namespace

const UIImage& OriginalSavesOverlay::Text(const std::string& value, const SimsBitmapFont& font, Rgb color) {
    const auto which = &font == &font16_ ? 0u : &font == &font12_ ? 1u : &font == &font10_ ? 2u
                       : &font == &font09_ ? 3u : 4u;
    const std::uint32_t tag = which << 24 | static_cast<std::uint32_t>(color.R) << 16 |
                              static_cast<std::uint32_t>(color.G) << 8 | color.B;
    const auto [found, added] = textCache_.try_emplace({value, tag});
    if (added) found->second = CreateImage(font.RasterizeHiDpi(value, {color.R, color.G, color.B}));
    return found->second;
}

void OriginalSavesOverlay::AppendText(std::vector<UIPart>& items, const std::string& value, const SimsBitmapFont& font,
                                      Rgb color, double centerX, double top) {
    if (value.empty()) return;
    const auto& image = Text(value, font, color);
    items.push_back({image, {std::round(centerX - image.Size.Width * 0.5), top - FontPadding, image.Size.Width,
                             image.Size.Height}});
}

const std::optional<UIImage>& OriginalSavesOverlay::MapPreview(const SaveManager::NeighborhoodSummary& neighborhood) {
    const auto [found, added] = mapPreviews_.try_emplace(neighborhood.UserDataDirectory);
    if (added) {
        if (const auto preview = SaveManager::RenderNeighborhoodPreview(content_, gameRoot_,
                                                                        neighborhood.UserDataDirectory, NewW * 2,
                                                                        NewH * 2))
            found->second = CreateImage(preview->Width, preview->Height, preview->Rgba);
    }
    return found->second;
}

const std::vector<UIImage>& OriginalSavesOverlay::Portraits(const SaveManager::NeighborhoodSummary& neighborhood) {
    const auto [found, added] = portraits_.try_emplace(neighborhood.UserDataDirectory);
    if (added) {
        for (const auto& raw :
             SaveManager::ReadNeighborhoodPortraits(neighborhood.UserDataDirectory, MaxCardPortraits)) {
            try {
                const SimsBitmap bitmap(raw);
                found->second.push_back(CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), true));
            } catch (const std::exception&) {
            }
        }
    }
    return found->second;
}

void OriginalSavesOverlay::AppendCard(std::vector<UIPart>& items, int index, const CGRect& card) {
    const auto rgb = [](const std::uint8_t(&c)[3]) { return Rgb{c[0], c[1], c[2]}; };
    const auto& neighborhood = neighborhoods_[static_cast<std::size_t>(index)];
    const bool selected = neighborhood.Number == selectedNeighborhood_;
    const bool hovered = hoveredSlot_ == index;
    const int state = selected ? 2 : hovered ? 1 : 0;
    items.push_back({cards_[state], card});

    const double mapX = card.X + (CardW - MapFrameW) * 0.5, mapY = card.Y + 11;
    items.push_back({mapFrames_[state], {mapX, mapY, MapFrameW, MapFrameH}});
    if (const auto& preview = MapPreview(neighborhood))
        items.push_back({*preview, {mapX + MapBorderPx, mapY + MapBorderPx, NewW, NewH}});

    if (neighborhood.IsActive) {
        const auto& text = Text("CURRENT", tooltipFont_, rgb(Selected));
        const double w = std::max(54.0, std::ceil(text.Size.Width) + 12), h = 16;
        const double x = mapX + MapFrameW - MapBorderPx - w - 5, y = mapY + MapBorderPx + 5;
        items.push_back({badge_, {x, y, w, h}});
        items.push_back({text, {std::round(x + (w - text.Size.Width) * 0.5),
                                std::round(y + (h - text.Size.Height) * 0.5 - 1), text.Size.Width, text.Size.Height}});
    }

    const double middle = card.MidX();
    const auto titleColor = hovered && hoveredTitle_ ? rgb(Hot) : selected ? rgb(Selected)
                            : hovered ? rgb(Hot) : rgb(Normal);
    AppendText(items, Ellipsize(neighborhood.Name, font12_, CardW - 24), font12_, titleColor, middle, card.Y + 153);

    std::string population = "Empty Town";
    if (neighborhood.FamilyCount > 0) {
        population = neighborhood.FamilyCount == 1 ? "1 Family"
                                                   : std::to_string(neighborhood.FamilyCount) + " Families";
        if (neighborhood.SimCount > 0)
            population += " \xC2\xB7 " + (neighborhood.SimCount == 1
                                              ? std::string("1 Sim")
                                              : std::to_string(neighborhood.SimCount) + " Sims");
    }
    AppendText(items, population, font10_,
               selected ? rgb(Hot) : neighborhood.FamilyCount == 0 ? rgb(Muted) : rgb(Normal), middle, card.Y + 175);
    AppendText(items, LastPlayed(neighborhood.LastModifiedUtc, neighborhood.HasSavedLots), font09_,
               selected ? rgb(Soft) : rgb(Muted), middle, card.Y + 193);

    const auto& faces = Portraits(neighborhood);
    if (faces.empty()) {
        AppendText(items, "Ready for new Sims", font09_, selected ? rgb(Soft) : rgb(Muted), middle, card.Y + 224);
    } else {
        const int count = static_cast<int>(faces.size());
        const bool overflow = neighborhood.SimCount > MaxCardPortraits && count >= MaxCardPortraits;
        const int slots = std::min(MaxCardPortraits, count);
        const int faceCount = overflow ? MaxCardPortraits - 1 : slots;
        const double width = slots * PortraitFrameSize + (slots - 1) * PortraitGap;
        const double start = std::round(middle - width * 0.5), frameY = card.Y + 215;
        const float frame = selected ? 1.0f : hovered ? 2.0f : 0.0f;
        for (int p = 0; p < slots; p++) {
            const CGRect box{start + p * (PortraitFrameSize + PortraitGap), frameY, PortraitFrameSize,
                             PortraitFrameSize};
            items.push_back({peopleTemplate_, box, {frame * 0.25f, 0, 0.25f, 1}});
            if (p < faceCount) {
                const auto& face = faces[static_cast<std::size_t>(p)];
                const double inner = PortraitFrameSize - 4.0;
                const double fit = std::min({1.0, inner / std::max(1.0, face.Size.Width),
                                             inner / std::max(1.0, face.Size.Height)});
                const double w = std::round(face.Size.Width * fit), h = std::round(face.Size.Height * fit);
                items.push_back({face, {box.X + std::floor((box.Width - w) * 0.5),
                                        box.Y + std::floor((box.Height - h) * 0.5), w, h}});
            } else {
                const auto& plus = Text("+" + std::to_string(std::max(1, neighborhood.SimCount - faceCount)), font09_,
                                        selected ? rgb(Selected) : rgb(Hot));
                items.push_back({plus, {std::round(box.MidX() - plus.Size.Width * 0.5),
                                        std::round(box.Y + (box.Height - plus.Size.Height) * 0.5), plus.Size.Width,
                                        plus.Size.Height}});
            }
        }
    }

    const auto lines = FamilyNameLines(neighborhood.FamilyNames, font09_, MapFrameW - 4);
    for (std::size_t i = 0; i < lines.size(); i++)
        AppendText(items, lines[i], font09_, selected ? rgb(Hot) : rgb(Normal), middle,
                   card.Y + 256 + static_cast<double>(i) * 16);
}

void OriginalSavesOverlay::AppendNewCard(std::vector<UIPart>& items, int index, const CGRect& card) {
    const auto rgb = [](const std::uint8_t(&c)[3]) { return Rgb{c[0], c[1], c[2]}; };
    const bool hovered = hoveredSlot_ == index;
    items.push_back({cards_[hovered ? 1 : 0], card});
    const double mapX = card.X + (CardW - MapFrameW) * 0.5, mapY = card.Y + 11;
    items.push_back({mapFrames_[hovered ? 1 : 0], {mapX, mapY, MapFrameW, MapFrameH}});
    items.push_back({newTownPreview_, {mapX + MapBorderPx, mapY + MapBorderPx, NewW, NewH}});

    const double middle = card.MidX();
    AppendText(items, "New Neighborhood", font12_, hovered ? rgb(Hot) : rgb(Normal), middle, card.Y + 158);
    AppendText(items, "Create a fresh town", font10_, hovered ? rgb(Selected) : rgb(Soft), middle, card.Y + 182);
    const auto detail = hovered ? rgb(Normal) : rgb(Muted);
    AppendText(items, "Start with classic families", font09_, detail, middle, card.Y + 224);
    AppendText(items, "or build from an empty map", font09_, detail, middle, card.Y + 241);
}

void OriginalSavesOverlay::Draw(const UIFrame& frame, std::vector<UIDraw>& draws) {
    const auto rgb = [](const std::uint8_t(&c)[3]) { return Rgb{c[0], c[1], c[2]}; };
    const CGSize canvas{frame.Canvas.X, frame.Canvas.Y};
    const auto [left, top, factor] = Transform(canvas);
    if (SuppressTooltips) Leave();

    std::vector<UIPart> items;
    items.push_back({panel_, {0, 0, PanelW, PanelH}});
    items.push_back({well_, {WellX, WellY, WellW, WellH}});
    AppendText(items, "SELECT A NEIGHBORHOOD", font16_, rgb(Normal), PanelW * 0.5, 11);

    if (TotalItems() > MaxVisibleCards) {
        const auto arrow = [&](const UIImage& sheet, const CGRect& rect, bool enabled, int side) {
            const int state = ButtonFrame(enabled, hoveredArrow_ == side, pressedArrow_ == side);
            items.push_back({sheet, rect, {static_cast<float>(state) * 0.25f, 0, 0.25f, 1}});
        };
        arrow(scrapLeft_, LeftArrowRect(), CanScrollLeft(), -1);
        arrow(scrapRight_, RightArrowRect(), CanScrollRight(), 1);
    }

    for (int slot = 0; slot < VisibleCardCount(); slot++) {
        const int index = carouselOffset_ + slot;
        if (index >= TotalItems()) continue;
        const auto card = CardRect(slot, VisibleCardCount());
        if (index < static_cast<int>(neighborhoods_.size()))
            AppendCard(items, index, card);
        else
            AppendNewCard(items, index, card);
    }

    for (const auto& spec : ActiveDeckButtons()) {
        const bool hovered = hoveredButton_ == spec.Id, pressed = pressedButton_ == spec.Id;
        const int state = ButtonFrame(spec.Enabled, hovered, pressed);
        const auto [found, added] = buttons_.try_emplace({spec.Id, state});
        if (added) {
            const Rgba fill = state == 1 ? Rgba{10, 20, 70, 255}
                              : state == 2 ? Rgba{54, 78, 158, 255}
                              : state == 3 ? Rgba{30, 38, 80, 255}
                                           : Rgba{36, 54, 126, 255};
            const Rgba rim = spec.Highlighted && state != 3 ? Rgba{0, 225, 235, 255} : Rgba{132, 138, 170, 255};
            found->second = RoundedBox(static_cast<int>(spec.Rect.Width), static_cast<int>(spec.Rect.Height), 10, 2,
                                       fill, rim);
        }
        // Copy and Reset move when Delete comes or goes; the images do not change with that.
        items.push_back({found->second, spec.Rect});
        const auto color = !spec.Enabled ? rgb(Disabled) : hovered || pressed ? rgb(Hot)
                           : spec.Highlighted ? rgb(Selected) : rgb(Normal);
        const auto& label = Text(spec.Label, font12_, color);
        const double shift = pressed ? 1 : 0;
        items.push_back({label, {std::round(spec.Rect.MidX() - label.Size.Width * 0.5) + shift,
                                 std::round(spec.Rect.Y + (spec.Rect.Height - label.Size.Height) * 0.5) + shift,
                                 label.Size.Width, label.Size.Height}});
    }

    for (auto& item : items)
        item.Rect = {left + item.Rect.X * factor, top + item.Rect.Y * factor, item.Rect.Width * factor,
                     item.Rect.Height * factor};
    items.insert(items.begin(), {dim_, {0, 0, canvas.Width, canvas.Height}});

    if (!SuppressTooltips && tooltip_) {
        if (const auto progress = PlacementTooltip::Progress(tooltipStartedAt_, quickTips_, Seconds())) {
            const auto [found, added] = tooltips_.try_emplace(tooltip_->first);
            if (added) found->second = CreateImage(PlacementTooltip::RasterizeHiDpi(tooltip_->first, tooltipFont_));
            const double scale = UIScale > 0 ? std::min(factor, std::max(0.25, static_cast<double>(UIScale))) : factor;
            const double w = found->second.Size.Width * scale * *progress;
            const double h = found->second.Size.Height * scale * *progress;
            const double x = std::clamp(left + tooltip_->second.X * factor - w * 0.5, left + 4,
                                        std::max(left + 4, left + PanelW * factor - w - 4));
            const double y = std::max(top + 4, top + tooltip_->second.Y * factor - h - 6 * factor);
            items.push_back({found->second, {x, y, w, h}});
        }
    }
    Append(draws, items, 1.0f);
}

}  // namespace SimsSDL
