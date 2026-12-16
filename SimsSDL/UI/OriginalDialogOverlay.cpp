#include "SimsSDL/UI/OriginalDialogOverlay.hpp"

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <cmath>

#include "SimsSDL/LiveUI.hpp"

namespace SimsSDL {

namespace {

constexpr std::uint32_t TextColor = 0xC3CDCD, SelectedColor = 0x00FFFF, HoverColor = 0xFFFFFF, DisabledColor = 0x405D5F;
constexpr double ScrollbarWidth = 17, ScrollbarButtonHeight = 20, ScrollbarReservedWidth = 20;
constexpr int PhoneBookVisibleRows = 10;

SimsBitmapFont FontOr(const LiveUI& ui, const std::string& path, const SimsBitmapFont& fallback) {
    try {
        return SimsBitmapFont(ui.Content.Read(path));
    } catch (const std::exception&) {
        return fallback;
    }
}

UIImage Upload(const SimsBitmap& bitmap, bool transparent) {
    return CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), transparent);
}

UIImage Load(const LiveUI& ui, const std::string& path, bool transparent) {
    return Upload(SimsBitmap(ui.Content.Read(path)), transparent);
}

UIImage TryLoad(const LiveUI& ui, const std::string& path, bool transparent) {
    try {
        return Load(ui, path, transparent);
    } catch (const std::exception&) {
        return {};
    }
}

UIImage Solid(std::uint8_t r, std::uint8_t g, std::uint8_t b) { return CreateImage(1, 1, Base::Bytes{r, g, b, 255}); }

void Add(std::vector<UIDraw>& draws, const UIImage& image, const CGRect& rect, float scale,
         Base::Vector4 uv = {0, 0, 1, 1}) {
    if (image.Texture) draws.push_back({image.Texture, ScaledRect(rect, scale), uv, 1});
}

void AddCentred(std::vector<UIDraw>& draws, const UIImage& image, double x, double y, float scale) {
    Add(draws, image, {std::floor(x - image.Size.Width / 2.0), y, image.Size.Width, image.Size.Height}, scale);
}

CGRect ThumbRect(const CGRect& bar, int scroll, int maxScroll) {
    const double minY = bar.MinY() + ScrollbarButtonHeight;
    const double maxY = std::max(minY, bar.MaxY() - ScrollbarButtonHeight * 2);
    const double fraction = maxScroll > 0 ? std::clamp(scroll, 0, maxScroll) / static_cast<double>(maxScroll) : 0;
    return {bar.MinX(), minY + std::round(fraction * (maxY - minY)), bar.Width, ScrollbarButtonHeight};
}

bool ScrollbarClick(CGPoint point, const CGRect& bar, int& scroll, int maxScroll, int pageStep) {
    if (maxScroll <= 0 || bar.Width <= 0 || !bar.Contains(point)) return false;
    if (point.Y < bar.MinY() + ScrollbarButtonHeight) {
        scroll = std::max(0, scroll - 1);
    } else if (point.Y >= bar.MaxY() - ScrollbarButtonHeight) {
        scroll = std::min(maxScroll, scroll + 1);
    } else {
        const auto thumb = ThumbRect(bar, scroll, maxScroll);
        if (point.Y < thumb.MinY())
            scroll = std::max(0, scroll - pageStep);
        else if (point.Y >= thumb.MaxY())
            scroll = std::min(maxScroll, scroll + pageStep);
    }
    return true;
}

}  // namespace

OriginalDialogOverlay::OriginalDialogOverlay(GameDialog dialog, const LiveUI& ui, const std::string& sceneDirectory,
                                             Response respond)
    : dialog_(std::move(dialog)),
      ui_(ui),
      respond_(std::move(respond)),
      titleFont_(FontOr(ui, "UIGraphics/Fonts/variablesans_12.ffn", ui.Font)),
      bodyFont_(FontOr(ui, "UIGraphics/Fonts/variablesans_10.ffn", ui.Font)),
      buttonFont_(FontOr(ui, "UIGraphics/Fonts/variablesans_09.ffn", bodyFont_)) {
    dialog_.Validate();
    inputFocused_ = dialog_.Kind == 3 && dialog_.Blocking;

    popup_ = Load(ui, "UIGraphics/CPanel/Backgrounds/PopupInfoTiles.bmp", false);
    buttonSheet_ = Load(ui, "UIGraphics/Shared/Sys/WinBtn.bmp", true);
    scrollbar_ = Load(ui, "UIGraphics/Shared/Sys/WinScrol.bmp", false);
    inputBackground_ = Solid(0, 0, 82);
    borderFocused_ = Solid(195, 205, 205);
    borderUnfocused_ = Solid(64, 93, 95);
    peopleTemplate_ = {TryLoad(ui, "UIGraphics/cpanel/People/PeopleTemplate.bmp", true), 4, 1};
    unknownFace_ = {TryLoad(ui, "UIGraphics/cpanel/Buttons/UnknownFace.bmp", true), 3, 1};
    stub_ = {TryLoad(ui, "UIGraphics/CPanel/SimStub.BMP", false)};
    if (!stub_) stub_ = {TryLoad(ui, "UIGraphics/cpanel/SimStub.BMP", false)};
    if (!dialog_.Blocking && (dialog_.Tutorial == true || dialog_.Buttons().empty()))
        closeBox_ = {Load(ui, "UIGraphics/Shared/Sys/MinimizeBox.bmp", true), 4, 1};

    try {
        if (const auto bitmap = dialog_.ReadImage(sceneDirectory)) {
            Base::Bytes rgba = bitmap->Rgba();
            const int width = bitmap->Width(), height = bitmap->Height();
            // The dialog navy (0,0,81) comes out of 16-bit art as (0,0,82); even it out so no seam shows.
            const auto navy = [&](int pixel) {
                const auto o = static_cast<std::size_t>(pixel) * 4;
                return rgba[o + 3] == 255 && rgba[o] == 0 && rgba[o + 1] == 0 && rgba[o + 2] >= 78 && rgba[o + 2] <= 85;
            };
            if (width >= 8 && height >= 8 && navy(0) && navy(width - 1) && navy((height - 1) * width) &&
                navy(height * width - 1)) {
                for (int i = 0; i < width * height; i++)
                    if (navy(i)) rgba[static_cast<std::size_t>(i) * 4 + 2] = 81;
            }
            illustration_ = {CreateImage(width, height, rgba, true), dialog_.Image ? dialog_.Image->Columns : 1,
                             dialog_.Image ? dialog_.Image->Rows : 1};
        }
    } catch (const std::exception&) {
        illustration_ = {};
    }
    if (illustration_) {
        // A Sim's head or a ready made 45x45 portrait goes onto the picture stub.
        const auto frame = illustration_.FrameSize();
        const int width = static_cast<int>(std::lround(frame.Width));
        const int height = static_cast<int>(std::lround(frame.Height));
        const bool framed = frame.Width > 0 && frame.Width <= 41 && frame.Height > 0 && frame.Height <= 43 &&
                            (illustration_.Columns == 3 || (width == 35 && height == 41));
        usesStub_ = framed || (illustration_.Columns == 1 && illustration_.Rows == 1 && width == 45 && height == 45);
    }

    if (PhoneBook()) {
        phoneBackground_ = {Load(ui, "UIGraphics/cpanel/Backgrounds/phonebookbkg.bmp", false)};
        phoneIcon_ = {TryLoad(ui, "UIGraphics/cpanel/Backgrounds/phoneicon.bmp", false)};
        for (const auto& family : dialog_.PhoneBook.value_or(std::vector<GameDialog::PhoneBookFamily>{})) {
            auto& row = portraits_.emplace_back();
            for (const auto& contact : family.Contacts) {
                Sheet portrait;
                try {
                    if (const auto bitmap = GameDialog::ReadBitmap(contact.Portrait, sceneDirectory))
                        portrait = {Upload(*bitmap, true), contact.Portrait->Columns, contact.Portrait->Rows};
                } catch (const std::exception&) {
                }
                row.push_back(portrait);
            }
        }
    }
}

const UIImage& OriginalDialogOverlay::Label(const SimsBitmapFont& font, const std::string& text, std::uint32_t color) {
    auto& image = labels_[{&font, {color, text}}];
    if (!image.Texture) {
        try {
            const auto raster = font.RasterizeHiDpi(
                text, static_cast<std::uint8_t>(color >> 16), static_cast<std::uint8_t>(color >> 8),
                static_cast<std::uint8_t>(color), 0);
            if (raster.PixelWidth > 0 && raster.PixelHeight > 0) image = CreateImage(raster);
        } catch (const std::exception&) {
        }
    }
    return image;
}

// --- layout ------------------------------------------------------------------------------------------------------

int OriginalDialogOverlay::VisibleLineCount() const {
    return std::max(1, static_cast<int>(layout_.BodyRect.Height) / std::max(1, bodyFont_.LineHeight()));
}

int OriginalDialogOverlay::MaxMessageScroll() const {
    return std::max(0, static_cast<int>(layout_.Lines.size()) - VisibleLineCount());
}

void OriginalDialogOverlay::Prepare(const UIFrame& frame) {
    const auto viewport = frame.Logical();
    if (PhoneBook()) {
        PreparePhoneBook(viewport);
        return;
    }
    if (viewport.Width != viewport_.Width || viewport.Height != viewport_.Height) {
        viewport_ = viewport;
        std::vector<double> labelWidths;
        for (const auto& button : dialog_.Buttons())
            labelWidths.push_back(Label(buttonFont_, button.Label, TextColor).Size.Width);
        layout_ = OriginalMessageDialogLayout::Solve(
            {viewport, dialog_.Title, Label(titleFont_, dialog_.Title, TextColor).Size, titleFont_.LineHeight(),
             dialog_.Message, &bodyFont_,
             usesStub_ ? (stub_ ? stub_.Image.Size : CGSize{133, 103})
                       : (illustration_ ? illustration_.FrameSize() : CGSize{}),
             labelWidths, dialog_.Kind == 3, HasCloseBox(),
             HasCloseBox() ? closeBox_.FrameSize() : CGSize{12, 11}, false});
        buttonRects_ = layout_.ButtonRects;
    }
    scroll_ = std::clamp(scroll_, 0, MaxMessageScroll());
    messageBar_ = MaxMessageScroll() > 0
                      ? CGRect{layout_.Rect.MaxX() - OriginalMessageDialogLayout::Pad - ScrollbarWidth,
                               layout_.BodyRect.MinY(), ScrollbarWidth, layout_.BodyRect.Height}
                      : CGRect{};
}

const std::vector<GameDialog::PhoneBookContact>* OriginalDialogOverlay::Contacts() const {
    if (!dialog_.PhoneBook || selectedFamily_ < 0 || selectedFamily_ >= static_cast<int>(dialog_.PhoneBook->size()))
        return nullptr;
    return &(*dialog_.PhoneBook)[static_cast<std::size_t>(selectedFamily_)].Contacts;
}

std::optional<int> OriginalDialogOverlay::SelectedContact() const {
    const auto* contacts = Contacts();
    if (!contacts || !selectedContact_ || *selectedContact_ < 0 ||
        *selectedContact_ >= static_cast<int>(contacts->size()))
        return std::nullopt;
    return (*contacts)[static_cast<std::size_t>(*selectedContact_)].NeighborId;
}

void OriginalDialogOverlay::PreparePhoneBook(CGSize viewport) {
    constexpr double width = 652, height = 426;
    const CGRect rect{std::floor((viewport.Width - width) / 2.0), std::floor((viewport.Height - height) / 2.0), width,
                      height};
    layout_.Rect = rect;
    const double rowHeight = ui_.Font.LineHeight() + 3;
    const double listHeight = std::min(275.0, PhoneBookVisibleRows * rowHeight);
    familyRect_ = {rect.MinX() + 34, rect.MinY() + 77, 280, listHeight};
    contactRect_ = {rect.MinX() + 351, rect.MinY() + 77, 280, listHeight};
    layout_.ImageRect = {rect.MinX() + 10, rect.MinY() + 10, 45, 45};

    const int families = dialog_.PhoneBook ? static_cast<int>(dialog_.PhoneBook->size()) : 0;
    selectedFamily_ = std::clamp(selectedFamily_, 0, std::max(0, families - 1));
    const auto* list = Contacts();
    const int contacts = list ? static_cast<int>(list->size()) : 0;
    if (contacts == 0)
        selectedContact_.reset();
    else
        selectedContact_ = std::clamp(selectedContact_.value_or(0), 0, contacts - 1);
    familyScroll_ = std::clamp(familyScroll_, 0, std::max(0, families - PhoneBookVisibleRows));
    contactScroll_ = std::clamp(contactScroll_, 0, std::max(0, contacts - PhoneBookVisibleRows));

    const auto rows = [&](const CGRect& area, int count, int scroll, std::vector<ListRow>& out, CGRect& bar) {
        const bool scrolls = count > PhoneBookVisibleRows;
        const double rowWidth = area.Width - (scrolls ? ScrollbarReservedWidth : 4);
        out.clear();
        for (int i = scroll; i < std::min(count, scroll + PhoneBookVisibleRows); i++)
            out.push_back({i, {area.MinX(), area.MinY() + (i - scroll) * rowHeight, rowWidth, rowHeight}});
        bar = scrolls ? CGRect{area.MaxX() - ScrollbarWidth, area.MinY(), ScrollbarWidth, area.Height} : CGRect{};
    };
    rows(familyRect_, families, familyScroll_, familyRows_, familyBar_);
    rows(contactRect_, contacts, contactScroll_, contactRows_, contactBar_);

    const double buttonY = rect.MaxY() - std::floor(33.0 * 3.0 / 2.0);
    buttonRects_.clear();
    for (const auto& button : dialog_.Buttons()) {
        const double w = std::max(100.0, std::ceil(Label(buttonFont_, button.Label, TextColor).Size.Width) + 20);
        const double x = buttonRects_.empty() ? rect.MinX() + 20 : rect.MaxX() - w - 20;
        buttonRects_.push_back({x, buttonY, w, 33});
    }
}

// --- drawing -----------------------------------------------------------------------------------------------------

void OriginalDialogOverlay::AppendButton(std::vector<UIDraw>& draws, const CGRect& bounds, int state,
                                         float scale) const {
    const double sheet = std::max(1.0, buttonSheet_.Size.Width);
    const double cap = std::max(1, (static_cast<int>(sheet) / 4 - 1) / 2);
    const double frame = sheet / 4, base = state * frame;
    const double capWidth = std::min(cap, std::floor(bounds.Width / 2.0));
    const double middle = std::max(0.0, bounds.Width - capWidth * 2);
    const auto uv = [&](double x, double w) {
        return Base::Vector4{static_cast<float>(x / sheet), 0, static_cast<float>(w / sheet), 1};
    };
    Add(draws, buttonSheet_, {bounds.MinX(), bounds.MinY(), capWidth, bounds.Height}, scale, uv(base, cap));
    if (middle > 0)
        Add(draws, buttonSheet_, {bounds.MinX() + capWidth, bounds.MinY(), middle, bounds.Height}, scale,
            uv(base + cap, std::max(1.0, frame - cap * 2)));
    Add(draws, buttonSheet_, {bounds.MaxX() - capWidth, bounds.MinY(), capWidth, bounds.Height}, scale,
        uv(base + frame - cap, cap));
}

void OriginalDialogOverlay::AppendScrollbar(std::vector<UIDraw>& draws, const CGRect& bar, int scroll, int maxScroll,
                                            float scale) const {
    if (bar.Width <= 0) return;
    const auto cell = [](int index) { return Base::Vector4{index / 12.0f, 0, 1.0f / 12.0f, 1}; };
    const CGRect up{bar.MinX(), bar.MinY(), bar.Width, ScrollbarButtonHeight};
    const CGRect down{bar.MinX(), bar.MaxY() - ScrollbarButtonHeight, bar.Width, ScrollbarButtonHeight};
    const CGRect track{bar.MinX(), bar.MinY() + ScrollbarButtonHeight, bar.Width,
                       std::max(0.0, bar.Height - ScrollbarButtonHeight * 2)};
    Add(draws, scrollbar_, up, scale, cell(scroll > 0 && pointer_ && up.Contains(*pointer_) ? 1 : 0));
    if (track.Height > 0) Add(draws, scrollbar_, track, scale, cell(3));
    Add(draws, scrollbar_, down, scale, cell(scroll < maxScroll && pointer_ && down.Contains(*pointer_) ? 5 : 4));
    if (maxScroll > 0 && track.Height >= ScrollbarButtonHeight)
        Add(draws, scrollbar_, ThumbRect(bar, scroll, maxScroll), scale, cell(2));
}

void OriginalDialogOverlay::Draw(const UIFrame& frame, std::vector<UIDraw>& draws) {
    Prepare(frame);
    const float scale = frame.Scale;
    const CGRect rect = layout_.Rect;

    // The frame, in nine slices.
    const double edge = popup_.Size.Width / 3.0;
    const double xs[] = {rect.MinX(), rect.MinX() + edge, rect.MaxX() - edge, rect.MaxX()};
    const double ys[] = {rect.MinY(), rect.MinY() + edge, rect.MaxY() - edge, rect.MaxY()};
    for (int row = 0; row < 3; row++)
        for (int column = 0; column < 3; column++)
            Add(draws, popup_, {xs[column], ys[row], xs[column + 1] - xs[column], ys[row + 1] - ys[row]}, scale,
                {column / 3.0f, row / 3.0f, 1.0f / 3.0f, 1.0f / 3.0f});

    // A head smaller than the portrait frame goes into the people template.
    const auto portrait = [&](const Sheet& face, const CGRect& target, Base::Vector4 uv) {
        const auto size = face.FrameSize();
        if (size.Width > 0 && size.Height > 0 && size.Width <= 41 && size.Height <= 43 && peopleTemplate_) {
            Add(draws, peopleTemplate_.Image, target, scale, peopleTemplate_.TopLeftUV());
            Add(draws, face.Image,
                {target.MinX() + std::floor((target.Width - size.Width) / 2.0),
                 target.MinY() + std::floor((target.Height - size.Height) / 2.0), size.Width, size.Height},
                scale, uv);
        } else {
            Add(draws, face.Image, target, scale, uv);
        }
    };

    if (PhoneBook()) {
        const auto back = phoneBackground_.Image.Size;
        Add(draws, phoneBackground_.Image, {rect.MinX() + 17, rect.MinY() + 8, back.Width, back.Height}, scale);
        const double buttonY = rect.MaxY() - std::floor(33.0 * 3.0 / 2.0);
        const CGSize icon = phoneIcon_ ? phoneIcon_.Image.Size : CGSize{33, 23};
        Add(draws, phoneIcon_.Image,
            {rect.MinX() + std::floor((rect.Width - 23) / 2.0), buttonY + 5, icon.Width, icon.Height}, scale);

        const auto* contacts = Contacts();
        const Sheet* face = &unknownFace_;
        if (contacts && SelectedContact()) {
            const auto& found = portraits_[static_cast<std::size_t>(selectedFamily_)]
                                          [static_cast<std::size_t>(*selectedContact_)];
            if (found) face = &found;
        }
        if (*face)
            portrait(*face, layout_.ImageRect, face->TopLeftUV());
        else
            Add(draws, peopleTemplate_.Image, layout_.ImageRect, scale, peopleTemplate_.TopLeftUV());

        std::string banner;
        if (contacts && SelectedContact()) {
            banner = ui_.Strings.PhoneBookCallVerb() + " " +
                     (*contacts)[static_cast<std::size_t>(*selectedContact_)].Name + " " +
                     (*dialog_.PhoneBook)[static_cast<std::size_t>(selectedFamily_)].Name + "?";
        } else {
            banner = ui_.Strings.PhoneBookDoesNotKnowAnyone();
            if (!dialog_.Title.empty()) banner = dialog_.Title + " " + banner;
        }
        const auto& label = Label(titleFont_, banner, TextColor);
        AddCentred(draws, label, rect.MinX() + 75 + 270, std::floor(rect.MinY() + 28.5 - label.Size.Height / 2.0),
                   scale);

        const auto list = [&](const std::vector<ListRow>& rows, std::optional<int> selected, const auto& name) {
            for (const auto& row : rows) {
                const auto color = selected == row.Index                        ? SelectedColor
                                   : pointer_ && row.Rect.Contains(*pointer_) ? HoverColor
                                                                              : TextColor;
                const auto& image = Label(ui_.Font, name(static_cast<std::size_t>(row.Index)), color);
                Add(draws, image,
                    {row.Rect.MinX() + 4, std::floor(row.Rect.MidY() - image.Size.Height / 2.0), image.Size.Width,
                     image.Size.Height},
                    scale);
            }
        };
        list(familyRows_, selectedFamily_, [&](std::size_t i) { return (*dialog_.PhoneBook)[i].Name; });
        list(contactRows_, selectedContact_, [&](std::size_t i) { return (*contacts)[i].Name; });
        AppendScrollbar(draws, familyBar_, familyScroll_,
                        std::max(0, static_cast<int>(portraits_.size()) - PhoneBookVisibleRows), scale);
        AppendScrollbar(draws, contactBar_, contactScroll_,
                        std::max(0, static_cast<int>(contacts ? contacts->size() : 0) - PhoneBookVisibleRows), scale);
    } else {
        if (!dialog_.Title.empty()) {
            const auto& title = Label(titleFont_, dialog_.Title, TextColor);
            Add(draws, title, {layout_.TitleOrigin.X, layout_.TitleOrigin.Y, title.Size.Width, title.Size.Height},
                scale);
        }
        if (illustration_) {
            const CGRect image = layout_.ImageRect;
            if (usesStub_) {
                Add(draws, stub_.Image, image, scale, stub_.TopLeftUV());
                portrait(illustration_,
                         {image.MinX() + std::floor((image.Width - 45) / 2.0),
                          image.MinY() + std::floor((image.Height - 45) / 2.0), 45, 45},
                         illustration_.FrameUV());
            } else {
                Add(draws, illustration_.Image, image, scale, illustration_.FrameUV());
            }
        }

        const int lineHeight = std::max(1, bodyFont_.LineHeight());
        const int count = static_cast<int>(layout_.Lines.size());
        const bool centred = !illustration_ && count <= 2 && messageBar_.Width <= 0 && dialog_.Kind != 3;
        for (int i = scroll_; i < std::min(count, scroll_ + VisibleLineCount()); i++) {
            const auto& line = layout_.Lines[static_cast<std::size_t>(i)];
            if (line.Text.empty()) continue;
            const auto& image = Label(bodyFont_, line.Text, TextColor);
            const double x = centred ? layout_.BodyRect.MinX() +
                                           std::floor((layout_.BodyRect.Width - image.Size.Width) / 2.0)
                                     : rect.MinX() + OriginalMessageDialogLayout::Pad +
                                           (line.Side ? layout_.ImageColumn : 0);
            Add(draws, image,
                {x, layout_.BodyRect.MinY() + (i - scroll_) * lineHeight, image.Size.Width, image.Size.Height}, scale);
        }

        if (dialog_.Kind == 3) {
            const CGRect box = layout_.InputRect;
            const auto& border = inputFocused_ ? borderFocused_ : borderUnfocused_;
            Add(draws, inputBackground_, box, scale);
            Add(draws, border, {box.MinX(), box.MinY(), box.Width, 1}, scale);
            Add(draws, border, {box.MinX(), box.MaxY() - 1, box.Width, 1}, scale);
            Add(draws, border, {box.MinX(), box.MinY() + 1, 1, std::max(0.0, box.Height - 2)}, scale);
            Add(draws, border, {box.MaxX() - 1, box.MinY() + 1, 1, std::max(0.0, box.Height - 2)}, scale);
            const std::string shown = AcceptsTextInput() ? text_ + "|" : text_;
            if (!shown.empty()) {
                const auto& input = Label(bodyFont_, shown, TextColor);
                const double width = std::min(input.Size.Width, std::max(0.0, box.Width - 8));
                if (width > 0) {
                    const float part = static_cast<float>(width / input.Size.Width);
                    Add(draws, input,
                        {box.MinX() + 4, std::floor(box.MidY() - input.Size.Height / 2.0), width, input.Size.Height},
                        scale, {1 - part, 0, part, 1});
                }
            }
        }
        AppendScrollbar(draws, messageBar_, scroll_, MaxMessageScroll(), scale);
    }

    if (HasCloseBox() && !PhoneBook()) {
        const CGRect box = layout_.TutorialCloseBoxRect;
        const bool over = pointer_ && box.Contains(*pointer_);
        Add(draws, closeBox_.Image, box, scale, {over ? 0.5f : 0.0f, 0, 0.25f, 1});
    }

    const auto buttons = dialog_.Buttons();
    for (std::size_t i = 0; i < buttons.size() && i < buttonRects_.size(); i++) {
        const CGRect bounds = buttonRects_[i];
        const bool disabled = Submitting || (PhoneBook() && i == 0 && !SelectedContact());
        const int index = static_cast<int>(i);
        const int state = disabled                                 ? 3
                          : pressed_ == index && hovered_ == index ? 1
                          : hovered_ == index                      ? 2
                                                                   : 0;
        AppendButton(draws, bounds, state, scale);
        const std::uint32_t colors[] = {TextColor, SelectedColor, HoverColor, DisabledColor};
        const auto& label = Label(buttonFont_, buttons[i].Label, colors[state]);
        AddCentred(draws, label, bounds.MidX(), std::floor(bounds.MidY() - buttonFont_.CapMidYPx()), scale);
    }
}

// --- input -------------------------------------------------------------------------------------------------------

bool OriginalDialogOverlay::Covers(const UIFrame& frame, CGPoint point) const {
    return layout_.Rect.Contains(frame.Local(point));
}

// A button acts when let go of; everything else when pressed.
bool OriginalDialogOverlay::Press(const UIFrame& frame, CGPoint point) {
    Prepare(frame);
    const CGPoint local = frame.Local(point);
    pointer_ = local;
    pressed_.reset();
    if (Submitting) return true;
    for (std::size_t i = 0; i < buttonRects_.size(); i++) {
        if (!buttonRects_[i].Contains(local)) continue;
        if (PhoneBook() && i == 0 && !SelectedContact()) break;
        pressed_ = hovered_ = static_cast<int>(i);
        return true;
    }
    if (PhoneBook())
        PhoneBookClick(local);
    else
        Click(local);
    return true;
}

void OriginalDialogOverlay::Release(const UIFrame& frame, CGPoint point) {
    const CGPoint local = frame.Local(point);
    if (!pressed_) return;
    pressed_.reset();
    if (PhoneBook())
        PhoneBookClick(local);
    else
        Click(local);
}

void OriginalDialogOverlay::Click(CGPoint local) {
    if (!Submitting && HasCloseBox() && layout_.TutorialCloseBoxRect.Contains(local)) {
        Answer(0);
        return;
    }
    if (dialog_.Kind == 3) inputFocused_ = layout_.InputRect.Contains(local);
    if (ScrollbarClick(local, messageBar_, scroll_, MaxMessageScroll(), VisibleLineCount())) return;
    const auto buttons = dialog_.Buttons();
    for (std::size_t i = 0; i < buttons.size() && i < buttonRects_.size(); i++) {
        if (buttonRects_[i].Contains(local)) {
            Answer(buttons[i].Code);
            return;
        }
    }
}

void OriginalDialogOverlay::PhoneBookClick(CGPoint local) {
    const int families = static_cast<int>(portraits_.size());
    const int contacts = Contacts() ? static_cast<int>(Contacts()->size()) : 0;
    if (ScrollbarClick(local, familyBar_, familyScroll_, std::max(0, families - PhoneBookVisibleRows),
                       PhoneBookVisibleRows) ||
        ScrollbarClick(local, contactBar_, contactScroll_, std::max(0, contacts - PhoneBookVisibleRows),
                       PhoneBookVisibleRows))
        return;
    for (const auto& row : familyRows_) {
        if (!row.Rect.Contains(local)) continue;
        if (row.Index != selectedFamily_) {
            selectedFamily_ = row.Index;
            selectedContact_ = 0;
            contactScroll_ = 0;
        }
        return;
    }
    for (const auto& row : contactRows_) {
        if (!row.Rect.Contains(local)) continue;
        selectedContact_ = row.Index;
        return;
    }
    const auto buttons = dialog_.Buttons();
    for (std::size_t i = 0; i < buttons.size() && i < buttonRects_.size(); i++) {
        if (!buttonRects_[i].Contains(local)) continue;
        if (buttons[i].Code == 0)
            Answer(0, "-1");
        else if (const auto contact = SelectedContact())
            Answer(1, std::to_string(*contact));
        return;
    }
}

void OriginalDialogOverlay::Answer(std::uint8_t code, std::optional<std::string> text) {
    if (Submitting) return;
    respond_(code, text ? *text : text_);
}

void OriginalDialogOverlay::Dismiss() {
    const auto buttons = dialog_.Buttons();
    for (const int code : {2, 1, 0}) {
        for (const auto& button : buttons) {
            if (button.Code != code) continue;
            Answer(button.Code);
            return;
        }
    }
}

void OriginalDialogOverlay::Hover(const UIFrame& frame, CGPoint point) {
    const CGPoint local = frame.Local(point);
    pointer_ = local;
    hovered_.reset();
    for (std::size_t i = 0; i < buttonRects_.size(); i++) {
        if (buttonRects_[i].Contains(local)) {
            hovered_ = static_cast<int>(i);
            break;
        }
    }
}

void OriginalDialogOverlay::Leave() {
    pointer_.reset();
    hovered_.reset();
}

bool OriginalDialogOverlay::Wheel(const UIFrame& frame, CGPoint point, int steps) {
    if (!dialog_.Blocking && !Covers(frame, point)) return false;
    if (PhoneBook()) {
        (familyRect_.Contains(frame.Local(point)) ? familyScroll_ : contactScroll_) -= steps;
    } else {
        scroll_ = std::clamp(scroll_ - steps, 0, MaxMessageScroll());
    }
    Prepare(frame);
    return true;
}

void OriginalDialogOverlay::MovePhoneBookSelection(int delta) {
    const auto* contacts = Contacts();
    if (!contacts || contacts->empty()) return;
    const int next = std::clamp(selectedContact_.value_or(0) + delta, 0, static_cast<int>(contacts->size()) - 1);
    selectedContact_ = next;
    contactScroll_ = std::clamp(contactScroll_, next - PhoneBookVisibleRows + 1, next);
}

void OriginalDialogOverlay::MovePhoneBookFamily(int delta) {
    if (portraits_.empty()) return;
    selectedFamily_ = std::clamp(selectedFamily_ + delta, 0, static_cast<int>(portraits_.size()) - 1);
    selectedContact_ = 0;
    contactScroll_ = 0;
    familyScroll_ = std::clamp(familyScroll_, selectedFamily_ - PhoneBookVisibleRows + 1, selectedFamily_);
}

void OriginalDialogOverlay::TextInput(std::string_view text) {
    if (!AcceptsTextInput()) return;
    // At most 64 characters, counted as UTF-8 lead bytes, and no line ends.
    const std::string value = text_ + std::string(text);
    const auto length = std::count_if(value.begin(), value.end(), [](char c) { return (c & 0xC0) != 0x80; });
    if (length <= 64 && value.find_first_of(std::string_view("\n\r\v\f\0", 5)) == std::string::npos) text_ = value;
}

bool OriginalDialogOverlay::KeyDown(std::uint32_t key, bool) {
    if (Submitting) return false;
    const auto buttons = dialog_.Buttons();
    const bool enter = key == SDLK_RETURN || key == SDLK_KP_ENTER;
    if (HasCloseBox() && buttons.empty()) {
        if (enter || key == SDLK_ESCAPE || key == SDLK_SPACE) {
            Answer(0);
            return true;
        }
        return dialog_.Blocking;
    }
    if (PhoneBook() && dialog_.Blocking) {
        if (enter) {
            if (const auto contact = SelectedContact()) Answer(1, std::to_string(*contact));
        } else if (key == SDLK_ESCAPE) {
            Answer(0, "-1");
        } else if (key == SDLK_UP || key == SDLK_DOWN) {
            MovePhoneBookSelection(key == SDLK_UP ? -1 : 1);
        } else if (key == SDLK_LEFT || key == SDLK_RIGHT) {
            MovePhoneBookFamily(key == SDLK_LEFT ? -1 : 1);
        }
        return true;
    }
    if (enter) {
        if (!buttons.empty()) Answer(buttons.front().Code);
    } else if (key == SDLK_SPACE && buttons.size() == 1 && dialog_.Kind != 3) {
        Answer(buttons.front().Code);
    } else if (key == SDLK_ESCAPE) {
        Dismiss();
    } else if (key == SDLK_BACKSPACE && AcceptsTextInput()) {
        while (!text_.empty() && (text_.back() & 0xC0) == 0x80) text_.pop_back();
        if (!text_.empty()) text_.pop_back();
    } else {
        // While text is typed the letters are not commands.
        return dialog_.Blocking || AcceptsTextInput();
    }
    return true;
}

}  // namespace SimsSDL
