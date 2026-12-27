#include "SimsSDL/UI/OriginalFamilyPickerOverlay.hpp"

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <chrono>
#include <cmath>

#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/Core/PlacementTooltip.hpp"

namespace SimsSDL {

namespace L = OriginalFamilyPickerLayout;

namespace {

constexpr double FontPaddingPx = 3;
constexpr Base::Vector4 Whole{0, 0, 1, 1};
constexpr OriginalFamilyPickerOverlay::Control AllControls[] = {
    OriginalFamilyPickerOverlay::Control::Add, OriginalFamilyPickerOverlay::Control::Delete,
    OriginalFamilyPickerOverlay::Control::MoveIn, OriginalFamilyPickerOverlay::Control::Cancel};

double Seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

SimsBitmapFont LoadFont(const GameContent& content, const char* path, const SimsBitmapFont* fallback) {
    try {
        return SimsBitmapFont(content.Read(path));
    } catch (const std::exception&) {
        if (!fallback) throw;
        return *fallback;
    }
}

UIImage Upload(const GameContent& content, const std::string& path) {
    return DecodeImage(content.Read(path));
}

UIImage Render(const std::string& value, const SimsBitmapFont& font, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    return CreateImage(font.RasterizeHiDpi(value, {r, g, b}));
}

CGRect RowRect(int visibleIndex) {
    return {L::RowOrigin.X, L::RowOrigin.Y + visibleIndex * L::RowPitch, L::RowSize.Width, L::RowSize.Height};
}

CGRect UpArrowRect() { return {L::ScrollbarRect.MinX(), L::ScrollbarRect.MinY(), L::ScrollbarRect.Width, L::ScrollArrowHeight}; }
CGRect DownArrowRect() {
    return {L::ScrollbarRect.MinX(), L::ScrollbarRect.MaxY() - L::ScrollArrowHeight, L::ScrollbarRect.Width,
            L::ScrollArrowHeight};
}

CGRect MemberFrame(const CGRect& rowRect, int member) { return L::MemberFrameRect({rowRect.MinX(), rowRect.MinY()}, member); }

}  // namespace

OriginalFamilyPickerOverlay::OriginalFamilyPickerOverlay(int house, std::vector<Family> families,
                                                         const GameContent& content, const OriginalUIStrings& strings,
                                                         bool isMagicTown, bool quickTips)
    : house_(house),
      families_(std::move(families)),
      isMagicTown_(isMagicTown),
      quickTips_(quickTips),
      font16_(LoadFont(content, "UIGraphics/Fonts/variablesans_16.ffn", nullptr)),
      font12_(LoadFont(content, "UIGraphics/Fonts/variablesans_12.ffn", &font16_)),
      font10_(LoadFont(content, "UIGraphics/Fonts/variablesans_10.ffn", &font12_)),
      tooltipFont_(LoadFont(content, "UIGraphics/Fonts/variablesans_08.ffn", &font10_)) {
    outerFill_ = CreateImage(1, 1, Base::Bytes{0, 50, 0, 255});
    const auto background = [&content](const char* path) {
        return LoadBackgroundStrips(content, path, "The family picker's background is not 800\xC3\x97" "600");
    };
    try {
        background_ = background(isMagicTown ? "UIGraphics/Nbhd/PickBkgMagic.bmp" : "UIGraphics/Nbhd/PickBkg.bmp");
    } catch (const std::exception&) {
        if (!isMagicTown) throw;
        background_ = background("UIGraphics/Nbhd/PickBkg.bmp");
    }
    row_ = Upload(content, "UIGraphics/Nbhd/FamilyPickItemBkg.bmp");
    peopleTemplate_ = Upload(content, "UIGraphics/cpanel/People/PeopleTemplate.bmp");
    try {
        scrollBar_ = Upload(content, "UIGraphics/Nbhd/ScrollBar.bmp");
    } catch (const std::exception&) {
    }
    buttons_[Control::Add] = {Upload(content, "UIGraphics/Nbhd/PAFAddFamily.bmp"), 4};
    buttons_[Control::Delete] = {Upload(content, "UIGraphics/Nbhd/PAFDeleteFamily.bmp"), 4};
    buttons_[Control::MoveIn] = {Upload(content, "UIGraphics/Nbhd/PAFMoveIn.bmp"), 4};
    tileButton_ = Upload(content, "UIGraphics/Nbhd/NbhdTileBtn.bmp");

    title_ = Render(strings.PickFamily(8, "SELECT A FAMILY"), font16_, 195, 205, 205);

    netWorthBoxWidth_ = font10_.TextWidth("$999,999,999") + 4;
    const int minFriendsBoxWidth = font10_.TextWidth("12") + 4;
    const int minMagiBoxWidth = font10_.TextWidth("9999") + 4;
    for (const auto& family : families_) {
        RowAssets assets;
        const auto friends = std::to_string(family.Friends);
        const auto magi = std::to_string(family.MagiCoins.value_or(0));
        assets.FriendsBoxWidth = std::max(minFriendsBoxWidth, font10_.TextWidth(friends) + 4);
        assets.MagiCoinsBoxWidth = std::max(minMagiBoxWidth, font10_.TextWidth(magi) + 4);
        assets.Name = RenderStates(family.Name, font12_);
        assets.NetWorth = RenderStates(OriginalUIStrings::Simoleons(family.NetWorth), font10_);
        assets.Friends = RenderStates(friends, font10_);
        if (isMagicTown) assets.MagiCoins = RenderStates(magi, font10_);
        rowAssets_.push_back(std::move(assets));

        std::vector<std::optional<UIImage>> portraits;
        for (const auto& data : family.MemberThumbnails) {
            std::optional<UIImage> image;
            if (data) {
                try {
                    image = DecodeImage(*data);
                } catch (const std::exception&) {
                }
            }
            portraits.push_back(std::move(image));
        }
        memberPortraits_.push_back(std::move(portraits));
    }

    const auto cancelLabel = strings.PickFamily(5, "Cancel");
    labels_ = {{Control::Add, strings.PickFamily(2, "Create New Family")},
               {Control::Delete, strings.PickFamily(4, "Delete Family")},
               {Control::MoveIn, strings.PickFamily(3, "Move In Family")},
               {Control::Cancel, cancelLabel}};
    controlTips_ = labels_;
    controlTips_[Control::Cancel] = strings.PickFamily(15, "Back to Neighborhood");

    const double cancelWidth = std::max(91.0, font12_.TextWidth(cancelLabel) + 70.0);
    cancelRect_ = {std::floor(200.0 - cancelWidth / 2.0), 529, cancelWidth, 62};
    cancelNormal_ = Render(cancelLabel, font12_, 195, 205, 205);
    cancelHover_ = Render(cancelLabel, font12_, 255, 255, 255);

    headerTips_.push_back({{isMagicTown ? 563.0 : 586.0, 42, 26, 23}, strings.PickFamily(10, "Net Worth")});
    headerTips_.push_back({{isMagicTown ? 637.0 : 662.0, 42, 26, 23}, strings.PickFamily(11, "Family Friends")});
    if (isMagicTown) headerTips_.push_back({{690, 42, 26, 23}, strings.PickFamily(17, "Family MagiCoins")});
    emptyListTip_ = strings.PickFamily(16, "Click to create a new family");
}

OriginalFamilyPickerOverlay::StateImages OriginalFamilyPickerOverlay::RenderStates(const std::string& value,
                                                                                   const SimsBitmapFont& font) const {
    return {{Render(value, font, 195, 205, 205), Render(value, font, 255, 255, 255), Render(value, font, 0, 255, 255)}};
}

const OriginalFamilyPickerOverlay::Family* OriginalFamilyPickerOverlay::SelectedFamily() const {
    return selected_ && *selected_ >= 0 && *selected_ < static_cast<int>(families_.size())
               ? &families_[static_cast<std::size_t>(*selected_)]
               : nullptr;
}

bool OriginalFamilyPickerOverlay::IsEnabled(Control control) const {
    switch (control) {
        case Control::Add:
        case Control::Cancel: return true;
        case Control::MoveIn:
        case Control::Delete: return SelectedFamily() != nullptr;
    }
    return false;
}

CGRect OriginalFamilyPickerOverlay::RectFor(Control control) const {
    switch (control) {
        case Control::Add: return L::AddRect;
        case Control::Delete: return L::DeleteRect;
        case Control::MoveIn: return L::MoveInRect;
        case Control::Cancel: return cancelRect_;
    }
    return {};
}

bool OriginalFamilyPickerOverlay::HasScrollbar() const {
    return scrollBar_ && static_cast<int>(families_.size()) > L::RowsPerPage;
}

CGRect OriginalFamilyPickerOverlay::ThumbRect() const {
    const double minY = L::ScrollbarRect.MinY() + L::ScrollArrowHeight;
    const double maxY = L::ScrollbarRect.MaxY() - L::ScrollArrowHeight - L::ScrollThumbHeight;
    const int maxScroll = std::max(1, static_cast<int>(families_.size()) - L::RowsPerPage);
    const double fraction = scroll_ / static_cast<double>(maxScroll);
    return {L::ScrollbarRect.MinX(), std::round(minY + fraction * (maxY - minY)), L::ScrollbarRect.Width,
            L::ScrollThumbHeight};
}

int OriginalFamilyPickerOverlay::VisibleEnd() const {
    return std::min(static_cast<int>(families_.size()), scroll_ + L::RowsPerPage);
}

int OriginalFamilyPickerOverlay::MemberSlotCount(int index) const {
    return std::min(8, std::max(static_cast<int>(families_[static_cast<std::size_t>(index)].Members.size()),
                                static_cast<int>(memberPortraits_[static_cast<std::size_t>(index)].size())));
}

bool OriginalFamilyPickerOverlay::HasMemberSlot(int row, int member) const {
    const auto& portraits = memberPortraits_[static_cast<std::size_t>(row)];
    const auto& members = families_[static_cast<std::size_t>(row)].Members;
    const auto m = static_cast<std::size_t>(member);
    return (m < portraits.size() && portraits[m]) || (m < members.size() && !members[m].empty());
}

OriginalFamilyPickerOverlay::Transformed OriginalFamilyPickerOverlay::Transform(CGSize canvas) {
    const double factor = std::max(0.001, std::min(canvas.Width / 800.0, canvas.Height / 600.0));
    return {(canvas.Width - 800.0 * factor) / 2.0, (canvas.Height - 600.0 * factor) / 2.0, factor};
}

CGPoint OriginalFamilyPickerOverlay::Logical(CGPoint point, CGSize canvas) {
    const auto [left, top, factor] = Transform(canvas);
    return {(point.X - left) / factor, (point.Y - top) / factor};
}

void OriginalFamilyPickerOverlay::Scroll(int delta) {
    scroll_ = std::min(std::max(0, scroll_ + delta), std::max(0, static_cast<int>(families_.size()) - L::RowsPerPage));
}

void OriginalFamilyPickerOverlay::MoveSelection(int delta) {
    if (families_.empty()) return;
    const int next = selected_ ? std::min(std::max(0, *selected_ + delta), static_cast<int>(families_.size()) - 1) : 0;
    selected_ = next;
    if (next < scroll_)
        scroll_ = next;
    else if (next >= scroll_ + L::RowsPerPage)
        scroll_ = next - L::RowsPerPage + 1;
}

void OriginalFamilyPickerOverlay::SetActiveTooltip(std::optional<std::pair<std::string, CGPoint>> next) {
    if (!next || next->first.empty()) {
        activeTooltip_.reset();
        tooltipStartedAt_.reset();
        return;
    }
    if (!activeTooltip_ || activeTooltip_->first != next->first) tooltipStartedAt_.reset();
    activeTooltip_ = std::move(next);
}

// --- input -------------------------------------------------------------------------------------------------------

void OriginalFamilyPickerOverlay::Hover(const UIFrame& frame, CGPoint point) {
    const auto local = Logical(point, {frame.Canvas.X, frame.Canvas.Y});
    std::optional<Control> hitControl;
    for (const auto control : AllControls)
        if (RectFor(control).Contains(local)) {
            hitControl = control;
            break;
        }
    hoveredControl_ = hitControl && IsEnabled(*hitControl) ? hitControl : std::nullopt;

    hoveredRow_.reset();
    for (int index = scroll_; index < VisibleEnd(); index++)
        if (RowRect(index - scroll_).Contains(local)) {
            hoveredRow_ = index;
            break;
        }

    hoveredScrollArrow_.reset();
    if (HasScrollbar()) {
        if (UpArrowRect().Contains(local))
            hoveredScrollArrow_ = -1;
        else if (DownArrowRect().Contains(local))
            hoveredScrollArrow_ = 1;
    }

    hoveredMember_.reset();
    if (hoveredRow_) {
        const auto rowRect = RowRect(*hoveredRow_ - scroll_);
        for (int member = 0; member < MemberSlotCount(*hoveredRow_); member++)
            if (HasMemberSlot(*hoveredRow_, member) && MemberFrame(rowRect, member).Contains(local)) {
                hoveredMember_ = {*hoveredRow_, member};
                break;
            }
    }

    if (hoveredMember_) {
        const auto& members = families_[static_cast<std::size_t>(hoveredMember_->first)].Members;
        const auto m = static_cast<std::size_t>(hoveredMember_->second);
        if (m < members.size() && !members[m].empty()) {
            const auto frameRect = MemberFrame(RowRect(hoveredMember_->first - scroll_), hoveredMember_->second);
            return SetActiveTooltip(std::pair{members[m], CGPoint{frameRect.MidX(), frameRect.MinY() - 1.0}});
        }
    }
    if (hitControl) {
        const auto r = RectFor(*hitControl);
        return SetActiveTooltip(std::pair{controlTips_[*hitControl], CGPoint{r.MidX(), r.MinY() - 1.0}});
    }
    for (const auto& [rect, text] : headerTips_)
        if (rect.Contains(local)) return SetActiveTooltip(std::pair{text, CGPoint{rect.MidX(), rect.MinY() - 1.0}});

    const int visibleCount = std::max(0, VisibleEnd() - scroll_);
    if (visibleCount < L::RowsPerPage) {
        const CGRect empty{L::RowOrigin.X, L::RowOrigin.Y + visibleCount * L::RowPitch, L::RowSize.Width,
                           (L::RowsPerPage - visibleCount) * L::RowPitch};
        if (empty.Contains(local)) return SetActiveTooltip(std::pair{emptyListTip_, CGPoint{local.X, local.Y - 4.0}});
    }
    SetActiveTooltip(std::nullopt);
}

void OriginalFamilyPickerOverlay::Leave() {
    hoveredRow_.reset();
    hoveredControl_.reset();
    hoveredMember_.reset();
    hoveredScrollArrow_.reset();
    SetActiveTooltip(std::nullopt);
}

void OriginalFamilyPickerOverlay::Release(const UIFrame& frame, CGPoint point) {
    Click(Logical(point, {frame.Canvas.X, frame.Canvas.Y}));
    Hover(frame, point);
}

void OriginalFamilyPickerOverlay::Click(CGPoint local) {
    if (HasScrollbar() && L::ScrollbarRect.Contains(local)) {
        if (UpArrowRect().Contains(local)) {
            Scroll(-1);
        } else if (DownArrowRect().Contains(local)) {
            Scroll(1);
        } else if (const auto thumb = ThumbRect(); local.Y < thumb.MinY()) {
            Scroll(-L::RowsPerPage);
        } else if (local.Y > thumb.MaxY()) {
            Scroll(L::RowsPerPage);
        } else {
            const double minY = L::ScrollbarRect.MinY() + L::ScrollArrowHeight;
            const double maxY = L::ScrollbarRect.MaxY() - L::ScrollArrowHeight - L::ScrollThumbHeight;
            const int maxScroll = std::max(0, static_cast<int>(families_.size()) - L::RowsPerPage);
            if (maxY > minY && maxScroll > 0) {
                const double ratio =
                    std::min(1.0, std::max(0.0, (local.Y - L::ScrollThumbHeight / 2.0 - minY) / (maxY - minY)));
                scroll_ = static_cast<int>(std::round(ratio * maxScroll));
            }
        }
        return;
    }
    for (int index = scroll_; index < VisibleEnd(); index++)
        if (RowRect(index - scroll_).Contains(local)) {
            selected_ = index;
            return;
        }
    for (const auto control : AllControls) {
        if (!RectFor(control).Contains(local)) continue;
        if (!IsEnabled(control)) return;
        switch (control) {
            case Control::Add: action_ = Action{ActionKind::CreateFamily, std::nullopt}; break;
            case Control::MoveIn: action_ = Action{ActionKind::MoveIn, *SelectedFamily()}; break;
            case Control::Delete: action_ = Action{ActionKind::Delete, *SelectedFamily()}; break;
            case Control::Cancel: action_ = Action{ActionKind::Cancel, std::nullopt}; break;
        }
        return;
    }
}

bool OriginalFamilyPickerOverlay::Wheel(const UIFrame&, CGPoint, int steps) {
    Scroll(steps > 0 ? -1 : steps < 0 ? 1 : 0);
    return true;
}

bool OriginalFamilyPickerOverlay::KeyDown(std::uint32_t key, bool) {
    if (key == SDLK_UP) {
        MoveSelection(-1);
    } else if (key == SDLK_DOWN) {
        MoveSelection(1);
    } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        if (const auto* family = SelectedFamily()) action_ = Action{ActionKind::MoveIn, *family};
    } else if (key == SDLK_ESCAPE) {
        action_ = Action{ActionKind::Cancel, std::nullopt};
    }
    return true;
}

std::vector<std::pair<std::string, CGRect>> OriginalFamilyPickerOverlay::Controls(CGSize canvas) const {
    const auto [left, top, factor] = Transform(canvas);
    const auto screen = [&](const CGRect& r) {
        return CGRect{left + r.MinX() * factor, top + r.MinY() * factor, r.Width * factor, r.Height * factor};
    };
    std::vector<std::pair<std::string, CGRect>> result;
    for (int index = scroll_; index < VisibleEnd(); index++) {
        const auto& family = families_[static_cast<std::size_t>(index)];
        std::string members;
        for (const auto& member : family.Members)
            if (!member.empty()) members += (members.empty() ? "" : ", ") + member;
        result.emplace_back(family.Name + ". " + OriginalUIStrings::Simoleons(family.NetWorth) + ". " +
                                std::to_string(family.Friends) + ". " + members,
                            screen(RowRect(index - scroll_)));
    }
    for (const auto control : AllControls)
        if (IsEnabled(control)) result.emplace_back(labels_.at(control), screen(RectFor(control)));
    if (HasScrollbar()) {
        result.emplace_back("Scroll Up", screen(UpArrowRect()));
        result.emplace_back("Scroll Down", screen(DownArrowRect()));
    }
    return result;
}

// --- drawing -----------------------------------------------------------------------------------------------------

void OriginalFamilyPickerOverlay::Draw(const UIFrame& frame, std::vector<UIDraw>& draws) {
    const CGSize canvas{frame.Canvas.X, frame.Canvas.Y};
    const auto [left, top, factor] = Transform(canvas);
    if (SuppressTooltips) SetActiveTooltip(std::nullopt);

    std::vector<UIPart> items;
    for (int strip = 0; strip < BackgroundStripCount; strip++)
        items.push_back({background_[static_cast<std::size_t>(strip)],
                         {0, static_cast<double>(strip * BackgroundStripRows), 800, BackgroundStripRows}});
    items.push_back({title_, {(800.0 - title_.Size.Width) / 2.0, 6.0 - FontPaddingPx, title_.Size.Width, title_.Size.Height}});

    for (int slot = 0; slot < L::RowsPerPage; slot++) {
        const auto rect = RowRect(slot);
        const int index = scroll_ + slot;
        if (index >= static_cast<int>(families_.size())) {
            items.push_back({row_, rect, {0, 0, 1, 1.0f / 3}});
            continue;
        }
        const bool isSelected = selected_ == index, isHovered = hoveredRow_ == index;
        const float rowFrame = isSelected ? 2.0f : isHovered ? 1.0f : 0.0f;
        items.push_back({row_, rect, {0, rowFrame / 3, 1, 1.0f / 3}});

        const auto state = isSelected ? TextState::Selected : isHovered ? TextState::Hover : TextState::Normal;
        const auto& assets = rowAssets_[static_cast<std::size_t>(index)];
        const auto& name = assets.Name.ForState(state);
        items.push_back({name, {rect.MinX() + 22.0 - FontPaddingPx, rect.MinY() - FontPaddingPx, name.Size.Width, name.Size.Height}});

        for (int member = 0; member < MemberSlotCount(index); member++) {
            if (!HasMemberSlot(index, member)) continue;
            const auto frameRect = MemberFrame(rect, member);
            const bool memberHovered = hoveredMember_ && hoveredMember_->first == index && hoveredMember_->second == member;
            const float templateFrame = memberHovered ? 2.0f : isSelected ? 1.0f : 0.0f;
            items.push_back({peopleTemplate_, frameRect, {templateFrame * 0.25f, 0, 0.25f, 1}});
            const auto& portraits = memberPortraits_[static_cast<std::size_t>(index)];
            const auto m = static_cast<std::size_t>(member);
            if (m < portraits.size() && portraits[m]) {
                const auto& portrait = *portraits[m];
                items.push_back({portrait,
                                 {frameRect.MinX() + std::floor((frameRect.Width - portrait.Size.Width) / 2.0),
                                  frameRect.MinY() + std::floor((frameRect.Height - portrait.Size.Height) / 2.0),
                                  portrait.Size.Width, portrait.Size.Height}});
            }
        }

        const auto place = [&](const UIImage& image, double right) {
            items.push_back({image, {right - image.Size.Width + FontPaddingPx, rect.MinY() + 21.0 - FontPaddingPx,
                                     image.Size.Width, image.Size.Height}});
        };
        place(assets.NetWorth.ForState(state), rect.MinX() + (isMagicTown_ ? 494.0 : 526.0) + netWorthBoxWidth_ - 2.0);
        place(assets.Friends.ForState(state),
              rect.MinX() + (isMagicTown_ ? 606.0 : 620.0) + assets.FriendsBoxWidth - 2.0);
        if (isMagicTown_) place(assets.MagiCoins.ForState(state), rect.MinX() + 649.0 + assets.MagiCoinsBoxWidth - 2.0);
    }

    if (HasScrollbar()) {
        const auto& bar = *scrollBar_;
        constexpr float tileU = 25.0f / 300.0f;
        items.push_back({bar, UpArrowRect(), {(hoveredScrollArrow_ == -1 ? 1.0f : 0.0f) * tileU, 0, tileU, 1}});
        double trackY = UpArrowRect().MaxY();
        const double trackEndY = DownArrowRect().MinY();
        while (trackY < trackEndY) {
            const double segment = std::min(L::ScrollArrowHeight, trackEndY - trackY);
            items.push_back({bar, {L::ScrollbarRect.MinX(), trackY, L::ScrollbarRect.Width, segment},
                             {3 * tileU, 0, tileU, static_cast<float>(segment / L::ScrollArrowHeight)}});
            trackY += segment;
        }
        items.push_back({bar, DownArrowRect(), {(hoveredScrollArrow_ == 1 ? 5.0f : 4.0f) * tileU, 0, tileU, 1}});
        items.push_back({bar, ThumbRect(), {2 * tileU, 0, tileU, 1}});
    }

    for (const auto control : AllControls) {
        const auto sheet = buttons_.find(control);
        if (sheet == buttons_.end()) continue;
        const int buttonFrame = !IsEnabled(control) ? 3 : hoveredControl_ == control ? 2 : 0;
        const float frames = static_cast<float>(sheet->second.second);
        items.push_back({sheet->second.first, RectFor(control), {buttonFrame / frames, 0, 1.0f / frames, 1}});
    }

    {
        const bool hovered = hoveredControl_ == Control::Cancel;
        const float tileFrame = hovered ? 2.0f : 0.0f;
        const double cap = std::min(45.0, cancelRect_.Width / 2.0);
        const float u = static_cast<float>(cap / tileButton_.Size.Width);
        const struct {
            double X, Width;
            float U0, Du;
        } slices[] = {{cancelRect_.MinX(), cap, tileFrame * 0.25f, u},
                      {cancelRect_.MinX() + cap, cancelRect_.Width - cap * 2.0, tileFrame * 0.25f + u, 0.25f - u * 2},
                      {cancelRect_.MaxX() - cap, cap, (tileFrame + 1) * 0.25f - u, u}};
        for (const auto& slice : slices)
            if (slice.Width > 0)
                items.push_back({tileButton_, {slice.X, cancelRect_.MinY(), slice.Width, cancelRect_.Height},
                                 {slice.U0, 0, slice.Du, 1}});
        const auto& caption = hovered ? cancelHover_ : cancelNormal_;
        items.push_back({caption, {cancelRect_.MidX() - caption.Size.Width / 2.0,
                                   cancelRect_.MidY() - caption.Size.Height / 2.0, caption.Size.Width,
                                   caption.Size.Height}});
    }

    for (auto& item : items)
        item.Rect = {left + item.Rect.X * factor, top + item.Rect.Y * factor, item.Rect.Width * factor,
                     item.Rect.Height * factor};
    items.insert(items.begin(), {outerFill_, {0, 0, canvas.Width, canvas.Height}});

    if (!SuppressTooltips && activeTooltip_) {
        if (const auto progress = PlacementTooltip::Progress(tooltipStartedAt_, quickTips_, Seconds())) {
            const auto [found, added] = tooltipCache_.try_emplace(activeTooltip_->first);
            if (added)
                found->second = CreateImage(PlacementTooltip::RasterizeHiDpi(activeTooltip_->first, tooltipFont_));
            const CGSize scaled{found->second.Size.Width * factor, found->second.Size.Height * factor};
            const CGPoint anchor{activeTooltip_->second.X * factor, activeTooltip_->second.Y * factor};
            const auto full = PlacementTooltip::Rect(scaled, anchor, {800.0 * factor, 600.0 * factor}).OffsetBy(left, top);
            const double lift = (1.0 - *progress) * 2.0 * factor;
            items.push_back({found->second, {full.X, full.Y + lift, full.Width, full.Height}});
        }
    }
    Append(draws, items, 1.0f);
}

}  // namespace SimsSDL
