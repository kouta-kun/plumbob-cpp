#include "SimsSDL/UI/OriginalHouseholdCreationOverlay.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "Base/Text.hpp"
#include "SimsSDL/Core/GameplayPanel.hpp"
#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/Core/PlacementTooltip.hpp"

namespace SimsSDL {

namespace {

struct Color3 {
    std::uint8_t R, G, B;
};
constexpr Color3 DefaultTextColor{195, 205, 205};
constexpr Color3 HoverTextColor{255, 255, 255};
constexpr Color3 SelectedTextColor{0, 255, 255};
constexpr Color3 DisabledTextColor{64, 93, 95};
constexpr Color3 ErrorTextColor{255, 150, 132};

constexpr const char* TraitKeys[5] = {"Neat", "Outgoing", "Active", "Playful", "Nice"};

constexpr const char* SimButtonFallbacks[] = {"Adult", "Child", "Female", "Male", "Dark", "Medium",
                                              "Light", "Previous Clothes", "Next Clothes", "Previous Head",
                                              "Next Head"};

constexpr CGRect NameRect{275, 52, 255, 25};
constexpr CGRect BioRect{22, 425, 761, 96};
constexpr CGRect ZodiacRect{129, 290, 120, 20};
constexpr CGRect FigureRect{618, 145, 100, 220};
constexpr CGRect FamilyNameField{260, 44, 282, 40};
constexpr CGRect AddRect{593, 103, 139, 103};
constexpr CGRect DeleteRect{594, 208, 149, 99};
constexpr CGRect EditRect{594, 311, 137, 99};

double Seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::optional<SimsBitmapFont> TryLoadFont(const GameContent& content, const char* path) {
    try {
        return SimsBitmapFont(content.Read(path));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

bool IsWhiteSpace(char32_t c) {
    return (c >= 9 && c <= 13) || c == 32 || c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) ||
           c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

bool IsNullOrWhiteSpace(const std::string& value) {
    std::size_t at = 0;
    while (at < value.size())
        if (!IsWhiteSpace(Base::NextCodePoint(value, at))) return false;
    return true;
}

// Whether a code point extends the text element before it (a combining mark, a variation selector, a joiner).
bool Extends(char32_t c) {
    return (c >= 0x300 && c <= 0x36F) || (c >= 0x483 && c <= 0x489) || (c >= 0x591 && c <= 0x5BD) ||
           (c >= 0x610 && c <= 0x61A) || (c >= 0x64B && c <= 0x65F) || (c >= 0x1AB0 && c <= 0x1AFF) ||
           (c >= 0x1DC0 && c <= 0x1DFF) || c == 0x200C || c == 0x200D || (c >= 0x20D0 && c <= 0x20FF) ||
           (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xFE20 && c <= 0xFE2F) || (c >= 0x1F3FB && c <= 0x1F3FF) ||
           (c >= 0xE0100 && c <= 0xE01EF);
}

// StringInfo.ParseCombiningCharacters, as the byte offsets of the text elements.
std::vector<std::size_t> ParseCombiningCharacters(const std::string& value) {
    std::vector<std::size_t> starts;
    std::size_t at = 0;
    char32_t previous = 0;
    bool afterJoiner = false;
    while (at < value.size()) {
        const std::size_t start = at;
        const char32_t c = Base::NextCodePoint(value, at);
        const bool joinsPrevious = !starts.empty() && (Extends(c) || afterJoiner || (previous == U'\r' && c == U'\n'));
        if (!joinsPrevious) starts.push_back(start);
        afterJoiner = c == 0x200D;
        previous = c;
    }
    return starts;
}

std::size_t TextElementCount(const std::string& value) { return ParseCombiningCharacters(value).size(); }

std::size_t CharIndexForElement(const std::string& value, int elementOffset,
                                const std::vector<std::size_t>* starts = nullptr) {
    const auto boundaries = starts ? *starts : ParseCombiningCharacters(value);
    if (elementOffset <= 0 || boundaries.empty()) return 0;
    return static_cast<std::size_t>(elementOffset) >= boundaries.size() ? value.size()
                                                                        : boundaries[static_cast<std::size_t>(elementOffset)];
}

// Keeps `maxChars` UTF-16 units.
std::string Truncate(const std::string& value, std::size_t maxChars) {
    std::size_t at = 0, units = 0;
    while (at < value.size()) {
        const std::size_t before = at;
        const char32_t c = Base::NextCodePoint(value, at);
        const std::size_t width = c >= 0x10000 ? 2 : 1;
        if (units + width > maxChars) return value.substr(0, before);
        units += width;
    }
    return value;
}

std::string ReplaceOrdinal(std::string value, const std::string& from, const std::string& to) {
    for (std::size_t at = 0; (at = value.find(from, at)) != std::string::npos; at += to.size())
        value.replace(at, from.size(), to);
    return value;
}

std::optional<std::vector<std::string>> TryWrappedLines(const SimsBitmapFont& font, const std::string& text, int width) {
    try {
        return font.WrappedLines(text, width);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

}  // namespace

const OriginalHouseholdCreationOverlay::SimButtonSpec OriginalHouseholdCreationOverlay::SimButtons[] = {
    {"adult", "adult", 497, 101},        {"child", "child", 406, 111},
    {"female", "female", 499, 274},      {"male", "male", 400, 274},
    {"dark", "dark", 499, 202},          {"medium", "medium", 452, 202},
    {"light", "light", 396, 202},        {"previousBody", "skinsLeft", 580, 291},
    {"nextBody", "skinsRight", 729, 291}, {"previousHead", "skinsLeft", 597, 160},
    {"nextHead", "skinsRight", 714, 160},
};

OriginalHouseholdCreationOverlay::OriginalHouseholdCreationOverlay(const GameContent& content)
    : strings_(content),
      font_(content.Read("UIGraphics/Fonts/variablesans_10.ffn")),
      font8_(TryLoadFont(content, "UIGraphics/Fonts/variablesans_08.ffn").value_or(font_)),
      font9_(TryLoadFont(content, "UIGraphics/Fonts/variablesans_09.ffn").value_or(font8_)),
      font12_(TryLoadFont(content, "UIGraphics/Fonts/variablesans_12.ffn").value_or(font_)),
      font14_(TryLoadFont(content, "UIGraphics/Fonts/variablesans_14.ffn").value_or(font12_)),
      font16_(TryLoadFont(content, "UIGraphics/Fonts/variablesans_16.ffn").value_or(font14_)),
      tooltipFont_(TryLoadFont(content, "UIGraphics/Fonts/variablesans_07.ffn").value_or(font9_)) {
    // French (3) and German (4) trait labels use 12pt instead of 14pt to fit longer localized strings.
    traitSlot_ = (content.Language().Code == 3 || content.Language().Code == 4) ? FontSlot::F12 : FontSlot::F14;
    outerFill_ = CreateImage(1, 1, Base::Bytes{0, 50, 0, 255});

    const auto background = [&content](const char* path) {
        return LoadBackgroundStrips(content, path, "Original family creation backgrounds are not 800\xC3\x97" "600");
    };
    familyBackground_ = background("UIGraphics/Nbhd/DsgnFamBkg.bmp");
    simBackground_ = background("UIGraphics/Nbhd/CreateACharBack.bmp");
    tileButton_ = DecodeImage(content.Read("UIGraphics/Nbhd/NbhdTileBtn.bmp"));

    struct Asset {
        const char* Name;
        const char* File;
        int Columns;
    };
    const Asset assets[] = {
        {"add", "AddPersonBtn.bmp", 4},
        {"delete", "DeletePersonBtn.bmp", 4},
        {"edit", "EditPersonBtn.bmp", 4},
        {"adult", "DesignCharAdultBtn.bmp", 4},
        {"child", "DesignCharChildBtn.bmp", 4},
        {"skinsLeft", "DesignCharSkinsLeftBtn.bmp", 4},
        {"skinsRight", "DesignCharSkinsRightBtn.bmp", 4},
        {"female", "DesignCharFemaleBtn.bmp", 4},
        {"male", "DesignCharMaleBtn.bmp", 4},
        {"dark", "DesignCharDarkBtn.bmp", 4},
        {"medium", "DesignCharMediumBtn.bmp", 4},
        {"light", "DesignCharLightBtn.bmp", 4},
        {"led", "DesignCharPersLED.bmp", 1},
    };
    for (const auto& asset : assets) {
        const UIImage image = DecodeImage(content.Read(std::string("UIGraphics/Nbhd/") + asset.File));
        if (static_cast<int>(image.Size.Width) % asset.Columns != 0)
            throw ContentError(std::string("Original household button sheet has invalid frame dimensions: ") +
                               asset.File);
        buttonSheets_[asset.Name] = ButtonSheet{image, asset.Columns};
    }

    // The PS2's disc has the template with the faces cut out already (ps2/make_iso.py).
    try {
        buttonSheets_["memberFrame"] =
            ButtonSheet{DecodeImage(content.Read("UIGraphics/cpanel/People/PeopleTemplate.bmp~o")), 4};
        return;
    } catch (const ContentError&) {
    }
    // Punch out the 35x41 inner face area (keeping the 4 rounded corners) so 3D previews show through
    // PeopleTemplate.bmp.
    const SimsBitmap peopleBitmap(content.Read("UIGraphics/cpanel/People/PeopleTemplate.bmp"));
    if (peopleBitmap.Width() != 180 || peopleBitmap.Height() != 45)
        throw ContentError("PeopleTemplate.bmp is not 180\xC3\x97" "45");
    Base::Bytes peoplePixels = peopleBitmap.Rgba();
    for (int col = 0; col < 4; col++)
        for (int fy = 0; fy < 41; fy++)
            for (int fx = 0; fx < 35; fx++) {
                if ((fx == 0 || fx == 34) && (fy == 0 || fy == 40)) continue;
                const auto offset = static_cast<std::size_t>(((2 + fy) * 180 + (col * 45 + 5 + fx)) * 4);
                peoplePixels[offset] = 0;
                peoplePixels[offset + 1] = 0;
                peoplePixels[offset + 2] = 0;
                peoplePixels[offset + 3] = 0;
            }
    buttonSheets_["memberFrame"] = ButtonSheet{CreateImage(180, 45, peoplePixels, true), 4};
}

const SimsBitmapFont& OriginalHouseholdCreationOverlay::BitmapFont(FontSlot slot) const {
    switch (slot) {
        case FontSlot::F8: return font8_;
        case FontSlot::F9: return font9_;
        case FontSlot::F10: return font_;
        case FontSlot::F12: return font12_;
        case FontSlot::F14: return font14_;
        case FontSlot::F16: return font16_;
    }
    return font_;
}

OriginalHouseholdCreationOverlay::Transformed OriginalHouseholdCreationOverlay::Transform(CGSize canvas, float) {
    const double factor = std::max(0.001, std::min(canvas.Width / 800.0, canvas.Height / 600.0));
    return {(canvas.Width - 800.0 * factor) / 2.0, (canvas.Height - 600.0 * factor) / 2.0, factor};
}

std::optional<OriginalHouseholdCreationOverlay::DrawItem> OriginalHouseholdCreationOverlay::Button(
    const std::string& name, int frame, double x, double y, double left, double top, double factor) const {
    const auto found = buttonSheets_.find(name);
    if (found == buttonSheets_.end() || frame < 0 || frame >= found->second.Columns) return std::nullopt;
    const auto& sheet = found->second;
    const double frameWidth = sheet.Image.Size.Width / sheet.Columns;
    return DrawItem{sheet.Image,
                    {left + x * factor, top + y * factor, frameWidth * factor, sheet.Image.Size.Height * factor},
                    {static_cast<float>(frame) / sheet.Columns, 0, 1.0f / sheet.Columns, 1}};
}

void OriginalHouseholdCreationOverlay::AppendTileItems(std::vector<DrawItem>& items, const std::string& caption,
                                                       CGRect rect, double left, double top, double factor,
                                                       bool enabled, bool pressed, bool hovered) {
    const double frameWidth = std::max(4.0, std::floor(tileButton_.Size.Width / 4.0));
    const double cap = std::min(std::floor(rect.Width / 2.0), std::max(1.0, std::floor((frameWidth - 1.0) / 2.0)));
    constexpr float quarter = 0.25f;
    const float u = static_cast<float>(cap / tileButton_.Size.Width);
    const float start = !enabled ? quarter * 3.0f : (pressed ? quarter : (hovered ? quarter * 2.0f : 0.0f));
    const struct {
        double X, Width;
        float U0, DU;
    } slices[] = {{rect.MinX(), cap, start, u},
                  {rect.MinX() + cap, std::max(0.0, rect.Width - cap * 2.0), start + u, std::max(0.0f, quarter - u * 2.0f)},
                  {rect.MaxX() - cap, cap, start + quarter - u, u}};
    for (const auto& slice : slices)
        items.push_back({tileButton_,
                         {left + slice.X * factor, top + rect.MinY() * factor, slice.Width * factor, rect.Height * factor},
                         {slice.U0, 0, slice.DU, 1}});

    const int innerSpan = static_cast<int>(std::max(40.0, rect.Width - (cap - 10.0) * 2.0));
    FontSlot chosenSlot = FontSlot::F12;
    for (const FontSlot candidate : {FontSlot::F12, FontSlot::F10, FontSlot::F9, FontSlot::F8}) {
        chosenSlot = candidate;
        if (BitmapFont(candidate).TextWidth(caption) <= innerSpan) break;
    }

    const Color3 captionColor = !enabled ? DisabledTextColor
                                         : (pressed ? SelectedTextColor : (hovered ? HoverTextColor : DefaultTextColor));
    if (const auto* textImage = Label(caption, chosenSlot, Rgb{captionColor.R, captionColor.G, captionColor.B}); textImage) {
        const double shift = (enabled && pressed) ? 2.0 : 0.0;
        items.push_back({*textImage,
                         {left + (rect.MidX() - textImage->Size.Width / 2.0 + shift) * factor,
                          top + (rect.MidY() - textImage->Size.Height / 2.0 + shift) * factor,
                          textImage->Size.Width * factor, textImage->Size.Height * factor}});
    }
}

const UIImage* OriginalHouseholdCreationOverlay::Label(const std::string& value, FontSlot slot, std::optional<Rgb> color) {
    const Rgb resolved = color.value_or(Rgb{DefaultTextColor.R, DefaultTextColor.G, DefaultTextColor.B});
    const auto [r, g, b] = resolved;
    const std::string key = std::to_string(static_cast<int>(slot)) + ":" + std::to_string(r) + "-" + std::to_string(g) +
                            "-" + std::to_string(b) + ":" + value;
    if (const auto found = textImages_.find(key); found != textImages_.end()) return &found->second;
    try {
        const auto image = CreateImage(BitmapFont(slot).RasterizeHiDpi(value, r, g, b));
        return &textImages_.emplace(key, image).first->second;
    } catch (const std::exception&) {
        return nullptr;
    }
}

bool OriginalHouseholdCreationOverlay::HasFamilyName() const { return !IsNullOrWhiteSpace(familyName_); }
bool OriginalHouseholdCreationOverlay::HasSimName() const { return !IsNullOrWhiteSpace(draft_.Name); }
bool OriginalHouseholdCreationOverlay::CanFinishFamily() const {
    return std::any_of(members_.begin(), members_.end(), [](const Draft& m) { return !m.Child; }) && HasFamilyName();
}

std::vector<OriginalHouseholdCreationOverlay::DrawItem> OriginalHouseholdCreationOverlay::DrawItems(CGSize canvas,
                                                                                                   float uiScale) {
    const auto [left, top, factor] = Transform(canvas, uiScale);
    const double panelWidth = 800.0 * factor;
    const double panelHeight = 600.0 * factor;
    const auto& background = page_ == Page::Family ? familyBackground_ : simBackground_;

    // The base panel background comes first, so the 3D previews go directly after its strips.
    std::vector<DrawItem> items;
    for (int strip = 0; strip < BackgroundStripCount; strip++)
        items.push_back({background[static_cast<std::size_t>(strip)],
                         {left, top + strip * BackgroundStripRows * factor, panelWidth, BackgroundStripRows * factor}});

    const double topH = top > 0 ? std::ceil(top) : 0;
    const double bottomY = std::floor(top + panelHeight);
    if (topH > 0) items.push_back({outerFill_, {0, 0, canvas.Width, topH}});
    if (top > 0 && canvas.Height > bottomY)
        items.push_back({outerFill_, {0, bottomY, canvas.Width, std::ceil(canvas.Height - bottomY)}});
    if (left > 0) {
        const double leftW = std::ceil(left);
        const double rightX = std::floor(left + panelWidth);
        const double midY = topH;
        const double midH = std::max(0.0, (top > 0 ? bottomY : canvas.Height) - midY);
        if (midH > 0) {
            items.push_back({outerFill_, {0, midY, leftW, midH}});
            if (canvas.Width > rightX)
                items.push_back({outerFill_, {rightX, midY, std::ceil(canvas.Width - rightX), midH}});
        }
    }

    const auto asRgb = [](Color3 c) { return Rgb{c.R, c.G, c.B}; };
    const auto AddText = [&](const std::string& value, double x, double y, FontSlot slot = FontSlot::F10,
                             std::optional<Rgb> color = std::nullopt) {
        const auto* image = Label(value, slot, color);
        if (!image) return;
        items.push_back({*image, {left + x * factor, top + y * factor, image->Size.Width * factor,
                                  image->Size.Height * factor}});
    };
    const auto Centred = [&](const std::string& value, double midX, double y, FontSlot slot = FontSlot::F10,
                             std::optional<Rgb> color = std::nullopt) {
        const auto* image = Label(value, slot, color);
        if (!image) return;
        AddText(value, midX - image->Size.Width / 2.0, y, slot, color);
    };
    const auto Trailing = [&](const std::string& value, double maxX, double midY, FontSlot slot = FontSlot::F10,
                              std::optional<Rgb> color = std::nullopt) {
        const auto* image = Label(value, slot, color);
        if (!image) return;
        AddText(value, maxX - image->Size.Width, midY - image->Size.Height / 2.0, slot, color);
    };
    const auto Hovered = [&](const char* name) { return hoveredControl_ && *hoveredControl_ == name; };
    const auto Pressed = [&](const char* name) { return pressedControl_ && *pressedControl_ == name; };

    if (page_ == Page::Family) {
        const int addFrame = CanAddMember() ? (Pressed("add") ? 1 : (Hovered("add") ? 2 : 0)) : 3;
        const int deleteFrame = CanModifyMember() ? (Pressed("delete") ? 1 : (Hovered("delete") ? 2 : 0)) : 3;
        const int editFrame = CanModifyMember() ? (Pressed("edit") ? 1 : (Hovered("edit") ? 2 : 0)) : 3;

        if (auto item = Button("add", addFrame, 593, 103, left, top, factor)) items.push_back(*item);
        if (auto item = Button("delete", deleteFrame, 594, 208, left, top, factor)) items.push_back(*item);
        if (auto item = Button("edit", editFrame, 594, 311, left, top, factor)) items.push_back(*item);

        AppendTileItems(items, strings_.Family(3, "Done"), DoneRect(), left, top, factor, CanFinishFamily(),
                        CanFinishFamily() && Pressed("done"), CanFinishFamily() && Hovered("done"));
        AppendTileItems(items, strings_.Family(4, "Cancel"), CancelRect(), left, top, factor, true, Pressed("cancel"),
                        Hovered("cancel"));

        Centred(strings_.Family(9, "CREATE A FAMILY"), 400, 6, FontSlot::F16, asRgb(DefaultTextColor));
        Trailing(strings_.Family(12, "Enter Last Name:"), NameRect.MinX() - 20, NameRect.MidY(), FontSlot::F12,
                 asRgb(DefaultTextColor));
        if (field_ == Field::Family || !familyName_.empty()) {
            const std::string display = field_ == Field::Family ? WithCaret(familyName_) : familyName_;
            if (const auto* image = Label(display, FontSlot::F10, asRgb(HoverTextColor)))
                AddText(display, NameRect.MinX() + 4, NameRect.MidY() - image->Size.Height / 2.0, FontSlot::F10,
                        asRgb(HoverTextColor));
        }

        for (int index = 0; index < static_cast<int>(members_.size()); index++) {
            const CGRect slot = MemberSlot(index);
            const bool memberHovered = Hovered(("member:" + std::to_string(index)).c_str());
            const int memberFrame = index == selectedMember_ ? 1 : (memberHovered ? 2 : 0);
            if (auto frameItem = Button("memberFrame", memberFrame, slot.MinX() + 20, slot.MinY() + 14, left, top, factor))
                items.push_back(*frameItem);

            const Color3 textColor =
                index == selectedMember_ ? SelectedTextColor : (memberHovered ? HoverTextColor : DefaultTextColor);
            const auto& name = members_[static_cast<std::size_t>(index)].Name;
            const auto lines = TryWrappedLines(font_, name, static_cast<int>(slot.Width))
                                   .value_or(std::vector<std::string>{name});
            const double textTop = slot.MaxY() - (font_.LineHeight() * 2 + 2);
            const int maxNameLines = std::min(2, static_cast<int>(lines.size()));
            for (int lineIndex = 0; lineIndex < maxNameLines; lineIndex++) {
                const auto& line = lines[static_cast<std::size_t>(lineIndex)];
                if (!line.empty())
                    Centred(line, slot.MidX(), textTop + lineIndex * font_.LineHeight(), FontSlot::F10, asRgb(textColor));
            }
        }

        if (!error_.empty()) AddText(error_, 92, 462, FontSlot::F10, asRgb(ErrorTextColor));
    } else {
        for (const auto& control : SimButtons)
            if (auto item = Button(control.Sheet, SimButtonFrame(control.Key), control.X, control.Y, left, top, factor))
                items.push_back(*item);

        AppendTileItems(items, strings_.Sim(11, "Done"), DoneRect(), left, top, factor, CanFinishSim(),
                        CanFinishSim() && Pressed("done"), CanFinishSim() && Hovered("done"));
        AppendTileItems(items, strings_.Sim(12, "Cancel"), CancelRect(), left, top, factor, true, Pressed("cancel"),
                        Hovered("cancel"));

        Centred(strings_.Sim(15, "CREATE A SIM"), 400, 6, FontSlot::F16, asRgb(DefaultTextColor));
        const std::string personalityHeader = strings_.Sim(16, "PERSONALITY");
        if (const auto* header = Label(personalityHeader, FontSlot::F12, asRgb(DefaultTextColor)))
            AddText(personalityHeader, 198 - header->Size.Width / 2.0, 114 - header->Size.Height, FontSlot::F12,
                    asRgb(DefaultTextColor));

        Trailing(strings_.Sim(26, "Enter First Name:"), NameRect.MinX() - 20, NameRect.MidY(), FontSlot::F12,
                 asRgb(DefaultTextColor));
        if (field_ == Field::Sim || !draft_.Name.empty()) {
            const std::string display = field_ == Field::Sim ? WithCaret(draft_.Name) : draft_.Name;
            if (const auto* image = Label(display, FontSlot::F10, asRgb(HoverTextColor)))
                AddText(display, NameRect.MinX() + 4, NameRect.MidY() - image->Size.Height / 2.0, FontSlot::F10,
                        asRgb(HoverTextColor));
        }

        const auto ledSheet = buttonSheets_.find("led");
        const ButtonSheet led = ledSheet == buttonSheets_.end() ? ButtonSheet{} : ledSheet->second;
        for (int index = 0; index < 5; index++) {
            const CGRect row = PersonalityRow(index);
            const Color3 traitColor = Hovered(("trait:" + std::to_string(index)).c_str()) ? HoverTextColor : DefaultTextColor;
            Trailing(strings_.Sim(17 + index, TraitKeys[index]), row.MinX() - 12, row.MidY(), traitSlot_, asRgb(traitColor));
            const double lit = (draft_.Personality[static_cast<std::size_t>(index)] / 100) / 10.0;
            if (led.Columns > 0 && lit > 0)
                items.push_back({led.Image,
                                 {left + row.MinX() * factor, top + row.MinY() * factor, row.Width * lit * factor,
                                  row.Height * factor},
                                 {0, 0, static_cast<float>(lit), 1}});
        }

        if (led.Columns > 0) {
            const double step = led.Image.Size.Width / 10.0;
            const int rem = RemainingPoints();
            for (int point = 0; point < rem; point++)
                items.push_back({led.Image,
                                 {left + (117 + point * 6) * factor, top + 342 * factor, step * factor,
                                  led.Image.Size.Height * factor},
                                 {0, 0, static_cast<float>(step / led.Image.Size.Width), 1}});
        }

        if (RemainingPoints() < 25 || draft_.Zodiac) {
            const int zodiac = OriginalGameplayLayout::Zodiac(BuildTraitDictionary(), draft_.Zodiac.value_or(0));
            const std::string signText =
                "(" + strings_.Sign(zodiac - 1, std::string(OriginalGameplayLayout::Signs[static_cast<std::size_t>(zodiac - 1)])) + ")";
            const Color3 signColor = Hovered("zodiac") ? HoverTextColor : DefaultTextColor;
            if (const auto* signImg = Label(signText, FontSlot::F12, asRgb(signColor)))
                AddText(signText, ZodiacRect.MidX() - signImg->Size.Width / 2.0,
                        ZodiacRect.MidY() - signImg->Size.Height / 2.0, FontSlot::F12, asRgb(signColor));
        }

        const std::string fullBioName = IsNullOrWhiteSpace(familyName_) ? draft_.Name : draft_.Name + " " + familyName_;
        const std::string biographyLabel = draft_.Name.empty()
                                               ? strings_.Sim(24, "BIO")
                                               : ReplaceOrdinal(strings_.Sim(25, "Bio for %s"), "%s", fullBioName);
        if (const auto* bioLabelImg = Label(biographyLabel, FontSlot::F10, asRgb(DefaultTextColor)))
            AddText(biographyLabel, BioRect.MinX(), BioRect.MinY() - bioLabelImg->Size.Height - 3, FontSlot::F10,
                    asRgb(DefaultTextColor));

        const std::string biography = field_ == Field::Bio ? WithCaret(draft_.Bio) : draft_.Bio;
        if (const auto bioLines = TryWrappedLines(font_, biography, 736)) {
            const int lineCount = static_cast<int>(bioLines->size());
            const int startIdx = (field_ == Field::Bio && lineCount > 4) ? lineCount - 4 : 0;
            const int count = std::min(4, lineCount - startIdx);
            for (int i = 0; i < count; i++)
                AddText((*bioLines)[static_cast<std::size_t>(startIdx + i)], BioRect.MinX() + 2,
                        BioRect.MinY() + 2 + i * font_.LineHeight(), FontSlot::F10, asRgb(HoverTextColor));
        }

        if (!error_.empty()) AddText(error_, 30, 398, FontSlot::F10, asRgb(ErrorTextColor));
    }

    if (auto tip = RolloverTooltip(left, top, factor)) items.push_back(*tip);
    return items;
}

std::map<std::string, int, std::less<>> OriginalHouseholdCreationOverlay::BuildTraitDictionary() const {
    std::map<std::string, int, std::less<>> dict;
    for (std::size_t i = 0; i < 5; i++) dict[TraitKeys[i]] = draft_.Personality[i];
    return dict;
}

void OriginalHouseholdCreationOverlay::Hover(CGPoint point, CGSize canvas, bool quickTips, float uiScale) {
    const auto [left, top, factor] = Transform(canvas, uiScale);
    const CGPoint logical{(point.X - left) / factor, (point.Y - top) / factor};
    const auto TopCenter = [](const CGRect& rect) { return CGPoint{rect.MidX(), rect.MinY() - 1}; };

    std::optional<std::string> nextTipText;
    CGPoint nextTipAnchor{logical.X, logical.Y - 1};

    if (DoneRect().Contains(logical)) {
        hoveredControl_ = (page_ == Page::Family ? CanFinishFamily() : CanFinishSim()) ? std::optional<std::string>("done")
                                                                                        : std::nullopt;
    } else if (CancelRect().Contains(logical)) {
        hoveredControl_ = "cancel";
    } else if (page_ == Page::Family) {
        if (AddRect.Contains(logical)) {
            hoveredControl_ = CanAddMember() ? std::optional<std::string>("add") : std::nullopt;
            nextTipText = strings_.Family(0, "Create a Sim");
            nextTipAnchor = TopCenter(AddRect);
        } else if (DeleteRect.Contains(logical)) {
            hoveredControl_ = CanModifyMember() ? std::optional<std::string>("delete") : std::nullopt;
            nextTipText = strings_.Family(1, "Delete a Sim");
            nextTipAnchor = TopCenter(DeleteRect);
        } else if (EditRect.Contains(logical)) {
            hoveredControl_ = CanModifyMember() ? std::optional<std::string>("edit") : std::nullopt;
            nextTipText = strings_.Family(2, "Edit a Sim");
            nextTipAnchor = TopCenter(EditRect);
        } else {
            int hitIndex = -1;
            for (int i = 0; i < static_cast<int>(members_.size()); i++)
                if (MemberSlot(i).Contains(logical)) {
                    hitIndex = i;
                    break;
                }
            hoveredControl_ = hitIndex >= 0 ? std::optional<std::string>("member:" + std::to_string(hitIndex)) : std::nullopt;
        }
    } else {
        int matchedButtonIndex = -1;
        CGRect matchedRect{};
        for (int i = 0; i < static_cast<int>(std::size(SimButtons)); i++) {
            const auto rect = SimButtonRect(SimButtons[i]);
            if (rect && rect->Contains(logical)) {
                matchedButtonIndex = i;
                matchedRect = *rect;
                break;
            }
        }

        if (matchedButtonIndex >= 0) {
            hoveredControl_ = SimButtons[matchedButtonIndex].Key;
            nextTipText = strings_.Sim(matchedButtonIndex, SimButtonFallbacks[matchedButtonIndex]);
            nextTipAnchor = TopCenter(matchedRect);
        } else if (ZodiacRect.Contains(logical)) {
            hoveredControl_ = (RemainingPoints() < 25 || draft_.Zodiac) ? std::optional<std::string>("zodiac") : std::nullopt;
            nextTipText = strings_.Sim(27, "");
            nextTipAnchor = TopCenter(ZodiacRect);
        } else {
            int traitIndex = -1;
            for (int i = 0; i < 5; i++)
                if (PersonalityRow(i).InsetBy(0, -3).Contains(logical)) {
                    traitIndex = i;
                    break;
                }
            if (traitIndex >= 0) {
                hoveredControl_ = "trait:" + std::to_string(traitIndex);
                nextTipText = strings_.Sim(27, "");
            } else {
                hoveredControl_.reset();
                const CGRect* personalityFrame = OriginalHouseholdCreationLayout::Frame("personality");
                if (personalityFrame && personalityFrame->Contains(logical)) nextTipText = strings_.Sim(27, "");
            }
        }
    }

    if (nextTipText && IsNullOrWhiteSpace(*nextTipText)) nextTipText.reset();

    if (nextTipText != rolloverTipText_) {
        rolloverTipText_ = nextTipText;
        rolloverTipStartedAt_.reset();
    }
    if (nextTipText) rolloverTipAnchor_ = nextTipAnchor;
    if (quickTips != rolloverTipQuickTips_) {
        rolloverTipStartedAt_.reset();
        rolloverTipQuickTips_ = quickTips;
    }
    quickTips_ = quickTips;
}

void OriginalHouseholdCreationOverlay::ClearHover() {
    hoveredControl_.reset();
    pressedControl_.reset();
    rolloverTipText_.reset();
    rolloverTipStartedAt_.reset();
}

std::optional<OriginalHouseholdCreationOverlay::DrawItem> OriginalHouseholdCreationOverlay::RolloverTooltip(
    double left, double top, double factor) {
    if (!rolloverTipText_ || rolloverTipText_->empty()) return std::nullopt;
    const auto progress = PlacementTooltip::Progress(rolloverTipStartedAt_, quickTips_, Seconds());
    if (!progress) return std::nullopt;

    auto found = rolloverTipCache_.find(*rolloverTipText_);
    if (found == rolloverTipCache_.end()) {
        try {
            found = rolloverTipCache_
                        .emplace(*rolloverTipText_, CreateImage(PlacementTooltip::RasterizeHiDpi(*rolloverTipText_, tooltipFont_)))
                        .first;
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }
    const UIImage& image = found->second;
    const CGSize scaledSize{image.Size.Width * factor, image.Size.Height * factor};
    const CGSize panelSize{800.0 * factor, 600.0 * factor};
    const CGPoint panelAnchor{rolloverTipAnchor_.X * factor, rolloverTipAnchor_.Y * factor};
    const CGRect rect = PlacementTooltip::Rect(scaledSize, panelAnchor, panelSize).OffsetBy(left, top);
    const double lift = (1.0 - *progress) * 2.0 * factor;
    return DrawItem{image, {rect.MinX(), rect.MinY() + lift, rect.Width, rect.Height}};
}

std::vector<std::pair<std::string, CGRect>> OriginalHouseholdCreationOverlay::Controls(CGSize canvas,
                                                                                      float uiScale) const {
    const auto [left, top, factor] = Transform(canvas, uiScale);
    const auto Scaled = [&](const CGRect& v) {
        return CGRect{left + v.MinX() * factor, top + v.MinY() * factor, v.Width * factor, v.Height * factor};
    };

    std::vector<std::pair<std::string, CGRect>> items;
    if (page_ == Page::Family) {
        items.emplace_back(strings_.Control("familyName"), Scaled(FamilyNameField));
        items.emplace_back(strings_.Control("addSim"), Scaled(AddRect));
        items.emplace_back(strings_.Control("deleteSim"), Scaled(DeleteRect));
        items.emplace_back(strings_.Control("editSim"), Scaled(EditRect));
        items.emplace_back(strings_.Control("familyDone"), Scaled(DoneRect()));
        items.emplace_back(strings_.Control("familyCancel"), Scaled(CancelRect()));
        for (int index = 0; index < static_cast<int>(members_.size()); index++) {
            const Draft& member = members_[static_cast<std::size_t>(index)];
            const std::string age = member.Child ? strings_.Sim(1, "Child") : strings_.Sim(0, "Adult");
            const std::string selected = index == selectedMember_ ? "\xE2\x9C\x93 " : "";
            items.emplace_back(selected + member.Name + " \xC2\xB7 " + age, Scaled(MemberSlot(index)));
        }
        return items;
    }

    items.emplace_back(strings_.Control("simName"), Scaled(NameRect));
    for (const auto& control : SimButtons)
        if (const auto buttonRect = SimButtonRect(control)) items.emplace_back(strings_.Control(control.Key), Scaled(*buttonRect));
    items.emplace_back(strings_.Control("personality"), Scaled({80, 124, 220, 160}));
    items.emplace_back(strings_.Control("zodiac"), Scaled(ZodiacRect));
    items.emplace_back(ControlLabel("biography"), Scaled(BioRect));
    items.emplace_back(strings_.Control("simDone"), Scaled(DoneRect()));
    items.emplace_back(strings_.Control("simCancel"), Scaled(CancelRect()));
    return items;
}

std::string OriginalHouseholdCreationOverlay::ControlLabel(const std::string& key) const {
    if (key == "biography")
        return draft_.Name.empty() ? strings_.Sim(24, "BIO")
                                   : ReplaceOrdinal(strings_.Sim(25, "Bio for %s"), "%s", draft_.Name);
    return strings_.Control(key);
}

CGRect OriginalHouseholdCreationOverlay::MemberSlot(int index) {
    return {111.0 + (index % 4) * 120, 121.0 + (index / 4) * 140, 85, 105};
}

CGRect OriginalHouseholdCreationOverlay::PersonalityRow(int index) { return {228, 131.0 + index * 32, 59, 25}; }

int OriginalHouseholdCreationOverlay::RemainingPoints() const {
    int sum = 0;
    for (const int value : draft_.Personality) sum += value;
    return std::max(0, 25 - sum / 100);
}

std::optional<CGRect> OriginalHouseholdCreationOverlay::SimButtonRect(const SimButtonSpec& control) const {
    const auto found = buttonSheets_.find(control.Sheet);
    if (found == buttonSheets_.end()) return std::nullopt;
    return CGRect{control.X, control.Y, found->second.Image.Size.Width / found->second.Columns,
                  found->second.Image.Size.Height};
}

int OriginalHouseholdCreationOverlay::SimButtonFrame(const std::string& key) const {
    int baseFrame;
    if (key == "adult") baseFrame = draft_.Child ? 0 : 1;
    else if (key == "child") baseFrame = draft_.Child ? 1 : 0;
    else if (key == "female") baseFrame = draft_.Female ? 1 : 0;
    else if (key == "male") baseFrame = draft_.Female ? 0 : 1;
    else if (key == "light") baseFrame = draft_.Skin == "lgt" ? 1 : 0;
    else if (key == "medium") baseFrame = draft_.Skin == "med" ? 1 : 0;
    else if (key == "dark") baseFrame = draft_.Skin == "drk" ? 1 : 0;
    else if (key == "previousHead" || key == "nextHead")
        baseFrame = (appearanceCatalog_ ? appearanceCatalog_->Heads.size() : 0) > 1 ? 0 : 3;
    else
        baseFrame = (appearanceCatalog_ ? appearanceCatalog_->Bodies.size() : 0) > 1 ? 0 : 3;

    if (baseFrame == 0) {
        if (pressedControl_ && *pressedControl_ == key) return 1;
        if (hoveredControl_ && *hoveredControl_ == key) return 2;
    }
    return baseFrame;
}

std::map<int, CGRect> OriginalHouseholdCreationOverlay::PreviewRects(CGSize canvas, float uiScale) const {
    const auto [left, top, factor] = Transform(canvas, uiScale);
    std::map<int, CGRect> rects;
    if (page_ == Page::Sim) {
        if (const auto rect = AppearancePreviewRect(canvas, uiScale)) rects[0] = *rect;
        return rects;
    }
    for (int index = 0; index < static_cast<int>(members_.size()); index++) {
        const CGRect slot = MemberSlot(index);
        rects[index + 1] = {left + (slot.MinX() + 25) * factor, top + (slot.MinY() + 16) * factor, 35 * factor,
                            41 * factor};
    }
    return rects;
}

std::map<int, OriginalHouseholdCreationOverlay::AppearanceSelection>
OriginalHouseholdCreationOverlay::MemberPreviewSelections() const {
    std::map<int, AppearanceSelection> result;
    for (int index = 0; index < static_cast<int>(members_.size()); index++) {
        const Draft& member = members_[static_cast<std::size_t>(index)];
        if (!member.HeadChoice || !member.BodyChoice) continue;
        result[index + 1] = {member.Female ? "f" : "m", member.Child ? "child" : "adult", member.Skin,
                             *member.HeadChoice, *member.BodyChoice};
    }
    return result;
}

std::optional<CGRect> OriginalHouseholdCreationOverlay::AppearancePreviewRect(CGSize canvas, float uiScale) const {
    if (page_ != Page::Sim) return std::nullopt;
    const auto [left, top, factor] = Transform(canvas, uiScale);
    return CGRect{left + FigureRect.MinX() * factor, top + FigureRect.MinY() * factor, FigureRect.Width * factor,
                  FigureRect.Height * factor};
}

std::optional<OriginalHouseholdCreationOverlay::AppearanceSelection>
OriginalHouseholdCreationOverlay::AppearancePreviewSelection() const {
    if (!appearanceCatalog_ || !draft_.HeadChoice || !draft_.BodyChoice) return std::nullopt;
    return AppearanceSelection{draft_.Female ? "f" : "m", draft_.Child ? "child" : "adult", draft_.Skin,
                               *draft_.HeadChoice, *draft_.BodyChoice};
}

void OriginalHouseholdCreationOverlay::Click(CGPoint point, CGSize canvas, float uiScale,
                                             const SubmitCallback& submit, const CancelCallback& cancel,
                                             const DeleteCallback& delete_,
                                             const AppearanceCatalogCallback& appearanceCatalog,
                                             const PreviewAppearanceCallback& previewAppearance) {
    if (!submit) throw Base::ArgumentNullException("submit");
    if (Submitting) return;

    const auto [left, top, factor] = Transform(canvas, uiScale);
    const CGPoint logical{(point.X - left) / factor, (point.Y - top) / factor};
    error_.clear();
    const auto Play = [&](const char* sound) {
        if (PlaySound) PlaySound(sound);
    };

    if (page_ == Page::Family) {
        if (FamilyNameField.Contains(logical)) {
            field_ = Field::Family;
            caretOffset_ = static_cast<int>(TextElementCount(familyName_));
            return;
        }

        for (int index = 0; index < static_cast<int>(members_.size()); index++)
            if (MemberSlot(index).Contains(logical)) {
                selectedMember_ = index;
                Play("ui_click");
                return;
            }

        if (AddRect.Contains(logical)) {
            if (!CanAddMember()) return;
            Play("ui_click");
            page_ = Page::Sim;
            draft_ = Draft();
            editingMember_.reset();
            field_ = Field::Sim;
            caretOffset_ = 0;
            ResetAppearance(appearanceCatalog);
            return;
        }

        if (EditRect.Contains(logical)) {
            if (!CanModifyMember()) return;
            Play("ui_click");
            page_ = Page::Sim;
            draft_ = members_[static_cast<std::size_t>(selectedMember_)].Clone();
            editingMember_ = selectedMember_;
            field_ = Field::Sim;
            caretOffset_ = static_cast<int>(TextElementCount(draft_.Name));
            appearanceCatalog_.reset();
            RequestCurrentAppearance(appearanceCatalog);
            return;
        }

        if (DeleteRect.Contains(logical)) {
            if (!CanModifyMember()) return;
            Play("ui_click");
            if (delete_) delete_(selectedMember_);
            return;
        }

        if (CancelRect().Contains(logical)) {
            Play("ui_click");
            if (cancel) cancel();
            return;
        }

        if (DoneRect().Contains(logical)) {
            if (!CanFinishFamily()) return;
            Play("ui_click");
            try {
                HouseholdCreationRequest request;
                request.FamilyName = familyName_;
                for (const auto& member : members_) request.Members.push_back(member.ToMember());
                request.Validate();
                submit(request);
            } catch (const std::exception& ex) {
                error_ = Truncate(ex.what(), 100);
            }
        }
        return;
    }

    if (ZodiacRect.Contains(logical)) {
        const int current = OriginalGameplayLayout::Zodiac(BuildTraitDictionary(), draft_.Zodiac.value_or(0));
        const int selected = current % 12 + 1;
        if (const auto profile = OriginalGameplayLayout::ZodiacPersonality(selected)) {
            std::vector<int> updated(5, 0);
            for (std::size_t i = 0; i < 5; i++) {
                const auto found = profile->find(TraitKeys[i]);
                updated[i] = found != profile->end() ? found->second : 0;
            }
            draft_.Personality = updated;
        }
        draft_.Zodiac = selected;
        Play("ui_cac_personpts");
        return;
    }

    if (NameRect.InsetBy(-8, -6).Contains(logical)) {
        field_ = Field::Sim;
        caretOffset_ = static_cast<int>(TextElementCount(draft_.Name));
        return;
    }

    if (BioRect.Contains(logical)) {
        field_ = Field::Bio;
        caretOffset_ = static_cast<int>(TextElementCount(draft_.Bio));
        return;
    }

    for (const auto& control : SimButtons) {
        const auto rect = SimButtonRect(control);
        if (!rect || !rect->Contains(logical)) continue;
        const std::string key = control.Key;

        if (key == "light" || key == "medium" || key == "dark") {
            Play("ui_click");
            const std::string skin = key == "light" ? "lgt" : key == "medium" ? "med" : "drk";
            if (draft_.Skin != skin) {
                RememberCurrentAppearance();
                draft_.Skin = skin;
                ResetAppearance(appearanceCatalog);
            }
        } else if (key == "adult" || key == "child") {
            Play("ui_click");
            if (draft_.Child != (key == "child")) {
                RememberCurrentAppearance();
                draft_.Child = !draft_.Child;
                RestoreCachedAppearanceIndices();
                ResetAppearance(appearanceCatalog);
            }
        } else if (key == "male" || key == "female") {
            Play("ui_click");
            if (draft_.Female != (key == "female")) {
                RememberCurrentAppearance();
                draft_.Female = !draft_.Female;
                RestoreCachedAppearanceIndices();
                ResetAppearance(appearanceCatalog);
            }
        } else {
            if (SimButtonFrame(key) == 3) return;
            const int offset = key.rfind("previous", 0) == 0 ? -1 : 1;
            if (key.size() >= 4 && key.compare(key.size() - 4, 4, "Head") == 0) {
                CycleHead(offset);
                Play("ui_cac_cyclehead");
            } else {
                CycleBody(offset);
                Play("ui_cac_cycleparts");
            }
            RequestPreviewForCurrentSelection(previewAppearance);
        }
        return;
    }

    for (int index = 0; index < 5; index++) {
        const CGRect row = PersonalityRow(index);
        if (!row.InsetBy(0, -3).Contains(logical)) continue;
        const int current = draft_.Personality[static_cast<std::size_t>(index)] / 100;
        const double currentEnd = row.MinX() + row.Width * current / 10.0;
        const bool raising = logical.X > currentEnd;
        const auto next = HouseholdPersonalityEditor::Step(draft_.Personality, index, raising);
        if (!next || *next == draft_.Personality) return;
        draft_.Personality = *next;
        draft_.Zodiac.reset();
        Play("ui_cac_personpts");
        return;
    }

    if (CancelRect().Contains(logical)) {
        Play("ui_click");
        if (ClearPreview) ClearPreview();
        page_ = Page::Family;
        field_ = Field::Family;
        caretOffset_ = static_cast<int>(TextElementCount(familyName_));
        return;
    }

    if (DoneRect().Contains(logical)) {
        if (!CanFinishSim()) return;
        Play("ui_click");
        const auto Finish = [this] {
            try {
                draft_.ToMember().Validate();
                const Draft saved = draft_.Clone();
                if (editingMember_ && *editingMember_ >= 0 && *editingMember_ < static_cast<int>(members_.size())) {
                    members_[static_cast<std::size_t>(*editingMember_)] = saved;
                    selectedMember_ = *editingMember_;
                } else {
                    members_.push_back(saved);
                    selectedMember_ = static_cast<int>(members_.size()) - 1;
                }
                if (ClearPreview) ClearPreview();
                page_ = Page::Family;
                field_ = Field::Family;
                caretOffset_ = static_cast<int>(TextElementCount(familyName_));
            } catch (const std::exception& ex) {
                error_ = Truncate(ex.what(), 100);
            }
        };
        if (RemainingPoints() > 0 && ConfirmUnspent)
            ConfirmUnspent(Finish);
        else
            Finish();
    }
}

void OriginalHouseholdCreationOverlay::DeleteMember(int index) {
    if (Submitting || index < 0 || index >= static_cast<int>(members_.size())) return;
    members_.erase(members_.begin() + index);
    selectedMember_ = -1;
}

bool OriginalHouseholdCreationOverlay::SubmitFamilyIfReady(const SubmitCallback& submit) {
    if (!submit) throw Base::ArgumentNullException("submit");
    if (page_ != Page::Family || !CanFinishFamily()) return false;
    Click({DoneRect().MidX(), DoneRect().MidY()}, {800, 600}, 1.0f, submit);
    return true;
}

bool OriginalHouseholdCreationOverlay::Key(const std::string& key, const CancelCallback& cancel) {
    if (key == "\x1b") {
        if (page_ == Page::Sim) {
            if (ClearPreview) ClearPreview();
            page_ = Page::Family;
            field_ = Field::Family;
            caretOffset_ = static_cast<int>(TextElementCount(familyName_));
        } else if (cancel) {
            cancel();
        }
        return true;
    }
    if (key == "\t") {
        if (page_ == Page::Sim) {
            if (field_ == Field::Bio) {
                field_ = Field::Sim;
                caretOffset_ = static_cast<int>(TextElementCount(draft_.Name));
            } else {
                field_ = Field::Bio;
                caretOffset_ = static_cast<int>(TextElementCount(draft_.Bio));
            }
        }
        return true;
    }
    if (key == "\r" || key == "\n") {
        if (page_ == Page::Sim && field_ == Field::Bio) {
            EditCurrentField("\n");
            return true;
        }
        if (page_ == Page::Sim) Click({DoneRect().MidX(), DoneRect().MidY()}, {800, 600}, 1.0f, [](const auto&) {});
        return true;
    }
    if (key == "\xEF\x9C\x82") {  // U+F702
        caretOffset_ = std::max(0, caretOffset_ - 1);
        return true;
    }
    if (key == "\xEF\x9C\x83") {  // U+F703
        caretOffset_ = std::min(static_cast<int>(TextElementCount(CurrentFieldText())), caretOffset_ + 1);
        return true;
    }
    if (key == "\xEF\x9C\xA9") {  // U+F729
        caretOffset_ = 0;
        return true;
    }
    if (key == "\xEF\x9C\xAB") {  // U+F72B
        caretOffset_ = static_cast<int>(TextElementCount(CurrentFieldText()));
        return true;
    }
    EditCurrentField(key);
    return true;
}

const std::string& OriginalHouseholdCreationOverlay::CurrentFieldText() const {
    switch (field_) {
        case Field::Family: return familyName_;
        case Field::Sim: return draft_.Name;
        case Field::Bio: return draft_.Bio;
    }
    return familyName_;
}

void OriginalHouseholdCreationOverlay::SetCurrentFieldText(std::string value) {
    switch (field_) {
        case Field::Family: familyName_ = std::move(value); break;
        case Field::Sim: draft_.Name = std::move(value); break;
        case Field::Bio: draft_.Bio = std::move(value); break;
    }
}

void OriginalHouseholdCreationOverlay::EditCurrentField(const std::string& key) {
    std::string value = CurrentFieldText();
    HouseholdCreationRequest::TextField textField = HouseholdCreationRequest::TextField::FamilyName;
    switch (field_) {
        case Field::Family: textField = HouseholdCreationRequest::TextField::FamilyName; break;
        case Field::Sim: textField = HouseholdCreationRequest::TextField::FirstName; break;
        case Field::Bio: textField = HouseholdCreationRequest::TextField::Biography; break;
    }

    const auto boundaries = ParseCombiningCharacters(value);
    const int elementCount = static_cast<int>(boundaries.size());
    const int boundedOffset = std::min(std::max(caretOffset_, 0), elementCount);

    if (key == "\x7f" || key == "\b") {
        if (boundedOffset <= 0) return;
        const std::size_t start = boundaries[static_cast<std::size_t>(boundedOffset - 1)];
        const std::size_t end = boundedOffset < elementCount ? boundaries[static_cast<std::size_t>(boundedOffset)] : value.size();
        value.erase(start, end - start);
        caretOffset_ = boundedOffset - 1;
    } else if (key == "\xEF\x9C\xA8") {  // U+F728
        if (boundedOffset >= elementCount) return;
        const std::size_t start = boundaries[static_cast<std::size_t>(boundedOffset)];
        const std::size_t end =
            (boundedOffset + 1) < elementCount ? boundaries[static_cast<std::size_t>(boundedOffset + 1)] : value.size();
        value.erase(start, end - start);
        caretOffset_ = boundedOffset;
    } else {
        if (!HouseholdCreationRequest::CanInsert(key, value, textField)) return;
        const std::size_t insertAt = CharIndexForElement(value, boundedOffset, &boundaries);
        value.insert(insertAt, key);
        caretOffset_ = boundedOffset + static_cast<int>(TextElementCount(key));
    }
    SetCurrentFieldText(std::move(value));
}

std::string OriginalHouseholdCreationOverlay::WithCaret(const std::string& value) const {
    const std::size_t splitAt = CharIndexForElement(value, caretOffset_);
    return value.substr(0, splitAt) + "|" + value.substr(splitAt);
}

void OriginalHouseholdCreationOverlay::Failed(const std::string& message) {
    Submitting = false;
    error_ = Truncate(message, 100);
}

void OriginalHouseholdCreationOverlay::PreviewFailed(const std::string& message) { error_ = Truncate(message, 100); }

void OriginalHouseholdCreationOverlay::SetAppearanceCatalog(const HouseholdAppearanceCatalog& catalog) {
    const std::string expectedGender = draft_.Female ? "f" : "m";
    const std::string expectedAge = draft_.Child ? "child" : "adult";
    if (catalog.Gender != expectedGender || catalog.Age != expectedAge || catalog.Skin != draft_.Skin) return;

    appearanceCatalog_ = catalog;
    const auto cached = draft_.AppearanceSelections.Selection(catalog.Gender, catalog.Age);
    const int headIndex = HouseholdAppearanceSelectionCache::Sanitized(cached ? cached->Head : draft_.HeadIndex,
                                                                       static_cast<int>(catalog.Heads.size()));
    const int bodyIndex = HouseholdAppearanceSelectionCache::Sanitized(cached ? cached->Body : draft_.BodyIndex,
                                                                       static_cast<int>(catalog.Bodies.size()));
    draft_.HeadIndex = std::max(0, headIndex);
    draft_.BodyIndex = std::max(0, bodyIndex);
    if (headIndex >= 0) draft_.HeadChoice = catalog.Heads[static_cast<std::size_t>(headIndex)].Id;
    if (bodyIndex >= 0) {
        const auto& body = catalog.Bodies[static_cast<std::size_t>(bodyIndex)];
        draft_.BodyChoice = body.Id;
        draft_.BodyType = body.BodyType;
    }
    RememberCurrentAppearance();
}

void OriginalHouseholdCreationOverlay::ResetAppearance(const AppearanceCatalogCallback& requestAppearance) {
    appearanceCatalog_.reset();
    draft_.HeadChoice.reset();
    draft_.BodyChoice.reset();
    draft_.BodyType = "fit";
    if (ClearPreview) ClearPreview();
    RequestCurrentAppearance(requestAppearance);
}

void OriginalHouseholdCreationOverlay::RequestCurrentAppearance(const AppearanceCatalogCallback& requestAppearance) {
    if (requestAppearance) requestAppearance(draft_.Female ? "f" : "m", draft_.Child ? "child" : "adult", draft_.Skin);
}

void OriginalHouseholdCreationOverlay::RequestPreviewForCurrentSelection(const PreviewAppearanceCallback& requestPreview) {
    const auto selection = AppearancePreviewSelection();
    if (!selection) return;
    if (requestPreview)
        requestPreview(selection->Gender, selection->Age, selection->Skin, selection->HeadChoice, selection->BodyChoice);
}

void OriginalHouseholdCreationOverlay::CycleHead(int offset) {
    if (!appearanceCatalog_ || appearanceCatalog_->Heads.empty()) return;
    const auto& choices = appearanceCatalog_->Heads;
    const int count = static_cast<int>(choices.size());
    int current = draft_.HeadIndex;
    for (int i = 0; i < count; i++)
        if (draft_.HeadChoice && choices[static_cast<std::size_t>(i)].Id == *draft_.HeadChoice) {
            current = i;
            break;
        }
    const int next = (current + offset + count) % count;
    draft_.HeadIndex = next;
    draft_.HeadChoice = choices[static_cast<std::size_t>(next)].Id;
    RememberCurrentAppearance();
}

void OriginalHouseholdCreationOverlay::CycleBody(int offset) {
    if (!appearanceCatalog_ || appearanceCatalog_->Bodies.empty()) return;
    const auto& choices = appearanceCatalog_->Bodies;
    const int count = static_cast<int>(choices.size());
    int current = draft_.BodyIndex;
    for (int i = 0; i < count; i++)
        if (draft_.BodyChoice && choices[static_cast<std::size_t>(i)].Id == *draft_.BodyChoice) {
            current = i;
            break;
        }
    const int next = (current + offset + count) % count;
    const auto& choice = choices[static_cast<std::size_t>(next)];
    draft_.BodyIndex = next;
    draft_.BodyChoice = choice.Id;
    draft_.BodyType = choice.BodyType;
    RememberCurrentAppearance();
}

void OriginalHouseholdCreationOverlay::RememberCurrentAppearance() {
    const std::string gender = draft_.Female ? "f" : "m";
    const std::string age = draft_.Child ? "child" : "adult";
    if (appearanceCatalog_ && appearanceCatalog_->Gender == gender && appearanceCatalog_->Age == age) {
        for (std::size_t i = 0; i < appearanceCatalog_->Heads.size(); i++)
            if (draft_.HeadChoice && appearanceCatalog_->Heads[i].Id == *draft_.HeadChoice) {
                draft_.HeadIndex = static_cast<int>(i);
                break;
            }
        for (std::size_t i = 0; i < appearanceCatalog_->Bodies.size(); i++)
            if (draft_.BodyChoice && appearanceCatalog_->Bodies[i].Id == *draft_.BodyChoice) {
                draft_.BodyIndex = static_cast<int>(i);
                break;
            }
    }
    draft_.AppearanceSelections.Remember({draft_.HeadIndex, draft_.BodyIndex}, gender, age);
}

void OriginalHouseholdCreationOverlay::RestoreCachedAppearanceIndices() {
    const std::string gender = draft_.Female ? "f" : "m";
    const std::string age = draft_.Child ? "child" : "adult";
    const auto cached = draft_.AppearanceSelections.Selection(gender, age);
    draft_.HeadIndex = std::max(0, cached ? cached->Head : 0);
    draft_.BodyIndex = std::max(0, cached ? cached->Body : 0);
}

void OriginalHouseholdCreationOverlay::ShowSimPreview() {
    page_ = Page::Sim;
    field_ = Field::Sim;
    draft_ = Draft();
}

}  // namespace SimsSDL
