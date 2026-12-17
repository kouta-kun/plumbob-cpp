#include "SimsSDL/UI/OriginalOptionsPanelOverlay.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "SimsSDL/Core/PlacementTooltip.hpp"

namespace SimsSDL {

namespace {

using Button = OriginalOptionsPanelOverlay::Button;
using Page = OriginalOptionsPanelOverlay::Page;
using DetailSetting = OriginalOptionsPanelOverlay::DetailSetting;
using PlayOption = OriginalOptionsPanelOverlay::PlayOption;

constexpr std::array<Button, 7> AllButtons{Button::Neighborhood, Button::Save,  Button::Quit,        Button::Graphics,
                                           Button::Sound,        Button::Play,  Button::ResetTutorial};
constexpr std::array<DetailSetting, 2> AllDetailSettings{DetailSetting::Terrain, DetailSetting::Character};
// Without SharpText and FsrUpscaling, which this client does not have.
constexpr std::array<PlayOption, 14> AllPlayOptions{
    PlayOption::AutoCenter,  PlayOption::FreeWill,     PlayOption::EdgeScrolling, PlayOption::SimInBackground,
    PlayOption::QuickTips,   PlayOption::AutoSnapshot, PlayOption::LivePIP,       PlayOption::ExportHTML,
    PlayOption::AntiAlias,   PlayOption::Shadows,      PlayOption::Lighting,      PlayOption::InterfaceEffects,
    PlayOption::Fullscreen,  PlayOption::SmoothEdges};

bool Contains(const CGRect& rect, CGPoint point) {
    return point.X >= rect.X && point.X < rect.X + rect.Width && point.Y >= rect.Y && point.Y < rect.Y + rect.Height;
}

SimsBitmapFont TryLoadFont(const GameContent& content, const std::string& path, const SimsBitmapFont& fallback) {
    try {
        return SimsBitmapFont(content.Read(path));
    } catch (const std::exception&) {
        return fallback;
    }
}

std::optional<bool> Flag(const Base::Json& json, const char* name) {
    const auto* value = json.Find(name);
    if (value && value->IsBool()) return value->GetBoolean();
    return std::nullopt;
}

// A frame of a strip of pictures, which the C# draws with its vector kit.
struct Canvas {
    int W, H;
    Base::Bytes Rgba;
    Canvas(int w, int h) : W(w), H(h), Rgba(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4, 0) {}
    void Put(int x, int y, std::array<std::uint8_t, 3> c, std::uint8_t a = 255) {
        if (x < 0 || y < 0 || x >= W || y >= H) return;
        auto* p = &Rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(W) + static_cast<std::size_t>(x)) * 4];
        p[0] = c[0];
        p[1] = c[1];
        p[2] = c[2];
        p[3] = a;
    }
    void Fill(int x0, int y0, int w, int h, std::array<std::uint8_t, 3> c) {
        for (int y = y0; y < y0 + h; y++)
            for (int x = x0; x < x0 + w; x++) Put(x, y, c);
    }
};

using Rgb3 = std::array<std::uint8_t, 3>;

// A navy button with a light rim and a small arrow, one frame at `x0`: normal, hovered (cyan arrow), disabled.
void DrawArrowFrame(Canvas& canvas, int x0, int w, int h, bool right, int state) {
    const Rgb3 fill = {20, 32, 112};
    const Rgb3 rim = state == 2 ? Rgb3{72, 78, 111} : state == 1 ? Rgb3{214, 226, 236} : Rgb3{165, 177, 190};
    const Rgb3 arrow = state == 2 ? Rgb3{72, 78, 111} : state == 1 ? Rgb3{2, 246, 249} : Rgb3{200, 212, 222};
    canvas.Fill(x0 + 1, 1, w - 2, h - 2, fill);
    for (int i = 2; i < w - 2; i++) {
        canvas.Put(x0 + i, 0, rim);
        canvas.Put(x0 + i, h - 1, rim);
    }
    for (int j = 2; j < h - 2; j++) {
        canvas.Put(x0, j, rim);
        canvas.Put(x0 + w - 1, j, rim);
    }
    for (const auto [dx, dy] : {std::pair{1, 1}, {w - 2, 1}, {1, h - 2}, {w - 2, h - 2}}) canvas.Put(x0 + dx, dy, rim);
    // A triangle pointing the way.
    const int size = std::max(3, std::min(w, h) / 4 + 1), cx = x0 + w / 2, cy = h / 2;
    for (int i = 0; i < size; i++) {
        const int x = right ? cx - size / 2 + i : cx + size / 2 - i;
        for (int d = -(size - 1 - i); d <= size - 1 - i; d++) canvas.Put(x, cy + d, arrow);
    }
}

UIImage ArrowStrip(bool right, int w, int h) {
    Canvas canvas(w * 3, h);
    for (int state = 0; state < 3; state++) DrawArrowFrame(canvas, state * w, w, h, right, state);
    return CreateImage(canvas.W, canvas.H, canvas.Rgba);
}

UIImage WellImage(int w, int h) {
    Canvas canvas(w, h);
    canvas.Fill(1, 1, w - 2, h - 2, {0, 0, 60});
    for (int i = 3; i < w - 3; i++) {
        canvas.Put(i, 0, {16, 32, 120});
        canvas.Put(i, h - 1, {16, 32, 120});
    }
    for (int j = 3; j < h - 3; j++) {
        canvas.Put(0, j, {16, 32, 120});
        canvas.Put(w - 1, j, {16, 32, 120});
    }
    return CreateImage(w, h, canvas.Rgba);
}

}  // namespace

// --- PlayOptionsState --------------------------------------------------------------------------------------------

int OriginalOptionsPanelOverlay::PlayOptionsState::Detail(DetailSetting setting) const {
    return std::clamp(setting == DetailSetting::Terrain ? TerrainDetail : CharacterDetail, 0, 2);
}

OriginalOptionsPanelOverlay::PlayOptionsState OriginalOptionsPanelOverlay::PlayOptionsState::NormalizeLoaded(
    PlayOptionsState parsed, bool hadExplicitSchemaVersion) {
    if (!hadExplicitSchemaVersion || parsed.SchemaVersion < CurrentSchemaVersion) {
        parsed.ExportHTML = false;
        parsed.SchemaVersion = CurrentSchemaVersion;
    }
    return parsed;
}

OriginalOptionsPanelOverlay::PlayOptionsState OriginalOptionsPanelOverlay::PlayOptionsState::FromJson(
    const Base::Json& json) {
    PlayOptionsState state;
    if (!json.IsObject()) return state;
    const auto set = [&](const char* name, bool& target) {
        if (const auto value = Flag(json, name)) target = *value;
    };
    const auto number = [&](const char* name, int& target) {
        if (const auto* value = json.Find(name))
            if (const auto parsed = value->TryInt32()) target = *parsed;
    };
    number("schemaVersion", state.SchemaVersion);
    set("autoCenter", state.AutoCenter);
    set("freeWill", state.FreeWill);
    set("edgeScrolling", state.EdgeScrolling);
    set("quickTips", state.QuickTips);
    set("lighting", state.Lighting);
    set("simInBackground", state.SimInBackground);
    set("antiAlias", state.AntiAlias);
    set("shadows", state.Shadows);
    set("interfaceEffects", state.InterfaceEffects);
    set("autoSnapshot", state.AutoSnapshot);
    set("livePIP", state.LivePIP);
    set("exportHTML", state.ExportHTML);
    set("sharpText", state.SharpText);
    set("smoothEdges", state.SmoothEdges);
    set("fsrUpscaling", state.FsrUpscaling);
    set("fullscreen", state.Fullscreen);
    if (const auto* scale = json.Find("uiScale")) state.UIScale = scale->TrySingle();
    number("terrainDetail", state.TerrainDetail);
    number("characterDetail", state.CharacterDetail);
    return state;
}

Base::Json OriginalOptionsPanelOverlay::PlayOptionsState::ToJson() const {
    auto json = Base::Json::Object();
    json.Set("schemaVersion", SchemaVersion);
    json.Set("autoCenter", AutoCenter);
    json.Set("freeWill", FreeWill);
    json.Set("edgeScrolling", EdgeScrolling);
    json.Set("quickTips", QuickTips);
    json.Set("lighting", Lighting);
    json.Set("simInBackground", SimInBackground);
    json.Set("antiAlias", AntiAlias);
    json.Set("shadows", Shadows);
    json.Set("interfaceEffects", InterfaceEffects);
    json.Set("autoSnapshot", AutoSnapshot);
    json.Set("livePIP", LivePIP);
    json.Set("exportHTML", ExportHTML);
    json.Set("sharpText", SharpText);
    json.Set("smoothEdges", SmoothEdges);
    json.Set("fsrUpscaling", FsrUpscaling);
    json.Set("fullscreen", Fullscreen);
    json.Set("uiScale", UIScale ? Base::Json(*UIScale) : Base::Json());
    json.Set("terrainDetail", TerrainDetail);
    json.Set("characterDetail", CharacterDetail);
    return json;
}

// --- construction ------------------------------------------------------------------------------------------------

double OriginalOptionsPanelOverlay::NowSeconds() const {
    if (Clock) return Clock();
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

UIImage OriginalOptionsPanelOverlay::Bitmap(const std::string& path) const {
    const SimsBitmap image(content_.Read(path));
    return CreateImage(image.Width(), image.Height(), image.Rgba(), true);
}

UIImage OriginalOptionsPanelOverlay::MakeText(const std::string& text, const SimsBitmapFont& font, Rgb color) const {
    return CreateImage(font.RasterizeHiDpi(text, color.R, color.G, color.B));
}

OriginalOptionsPanelOverlay::OriginalOptionsPanelOverlay(const GameContent& content, const OriginalUIStrings& strings,
                                                         const SimsBitmapFont& font, UIImage universal)
    : content_(content),
      strings_(strings),
      tooltipFont_(font),
      labelFont_(TryLoadFont(content, "UIGraphics/Fonts/variablesans_09.ffn", font)),
      levelFont_(TryLoadFont(content, "UIGraphics/Fonts/variablesans_08.ffn", labelFont_)),
      popupTitleFont_(TryLoadFont(content, "UIGraphics/Fonts/variablesans_12.ffn", font)),
      popupBodyFont_(labelFont_),
      universal_(std::move(universal)) {
    tooltipFont_ = TryLoadFont(content, "UIGraphics/Fonts/variablesans_07.ffn", levelFont_);
    patch_ = Bitmap("UIGraphics/cpanel/Backgrounds/OptionsPatch.bmp");
    popupTiles_ = Bitmap("UIGraphics/CPanel/Backgrounds/PopupInfoTiles.bmp");
    toothpickHoriz_ = Bitmap("UIGraphics/CPanel/Backgrounds/OptionsToothpkHoriz.bmp");
    toothpickVert_ = Bitmap("UIGraphics/CPanel/Backgrounds/OptionsToothpkVert.bmp");

    for (const auto button : AllButtons) {
        const auto image = Bitmap(Asset(button));
        buttons_[button] = image;
        std::optional<CGPoint> position;
        if (button != Button::ResetTutorial) position = OriginalUIStrings::Point(strings.OptionString(StringIndex(button), ""));
        positions_[button] = position ? *position
                             : button == Button::ResetTutorial ? CGPoint{580 - image.Size.Width / 4.0 - 3, 7}
                                                               : FallbackPosition(button);
        labels_[button] = strings.OptionString(StringIndex(button) + 1, FallbackLabel(button));
    }

    const auto point = [&](int index) { return OriginalUIStrings::Point(strings.OptionString(index, "")); };
    const auto size = [&](int index) -> std::optional<CGSize> {
        if (const auto p = point(index)) return CGSize{p->X, p->Y};
        return std::nullopt;
    };
    checkbox_ = Bitmap("UIGraphics/cpanel/Buttons/optcheckbox.bmp");
    if (const auto value = point(54)) playRows_.Origin = *value;
    if (const auto value = size(55)) playRows_.Size = *value;

    radio_ = Bitmap("UIGraphics/cpanel/Buttons/optradio.bmp");
    if (const auto value = point(26)) detailLabels_.Origin = *value;
    if (const auto value = size(27)) detailLabels_.Size = *value;
    if (const auto value = size(36)) radioSize_ = *value;
    if (const auto value = point(37)) radioRows_.Origin = *value;
    if (const auto value = size(38)) radioRows_.Size = *value;

    resetTutorialAbout_ = strings.OptionString(71, "");
    arrowLeft14_ = ArrowStrip(false, 14, 14);
    arrowRight14_ = ArrowStrip(true, 14, 14);
    arrowLeft16_ = ArrowStrip(false, 16, 18);
    arrowRight16_ = ArrowStrip(true, 16, 18);
    RefreshText();
}

const UIImage& OriginalOptionsPanelOverlay::GetRecessedWell(int w, int h) {
    const std::pair<int, int> key{std::max(8, w), std::max(8, h)};
    auto found = recessedWells_.find(key);
    if (found == recessedWells_.end()) found = recessedWells_.emplace(key, WellImage(key.first, key.second)).first;
    return found->second;
}

void OriginalOptionsPanelOverlay::RefreshText() {
    tooltipImage_.reset();
    detailTitles_.clear();
    detailHoverTitles_.clear();
    detailAbout_.clear();
    levelLabels_.clear();
    playLabels_.clear();
    playHoverLabels_.clear();
    playAbout_.clear();
    subpageTitleImages_.clear();

    const auto detailBitmap = [&](const PopupTopic& topic, const std::string& path) -> UIImage {
        if (const auto found = slidePopups_.find(topic); found != slidePopups_.end() && found->second.Detail.Size.Width > 0)
            return found->second.Detail;
        try {
            return Bitmap(path);
        } catch (const std::exception&) {
            return {};
        }
    };
    const auto makeLines = [&](const std::string& raw) {
        std::string normalized;
        for (std::size_t i = 0; i < raw.size(); i++) {
            if (raw[i] == '\r') {
                if (i + 1 < raw.size() && raw[i + 1] == '\n') continue;
                normalized += '\n';
            } else {
                normalized += raw[i];
            }
        }
        std::vector<std::string> wrapped;
        std::size_t from = 0;
        while (true) {
            const auto to = normalized.find('\n', from);
            const std::string paragraph = normalized.substr(from, to == std::string::npos ? to : to - from);
            auto lines = popupBodyFont_.WrappedLines(paragraph, 357);
            if (lines.empty())
                wrapped.emplace_back();
            else
                wrapped.insert(wrapped.end(), lines.begin(), lines.end());
            if (to == std::string::npos) break;
            from = to + 1;
        }
        std::vector<UIImage> result;
        for (const auto& line : wrapped)
            result.push_back(line.empty() ? UIImage{} : MakeText(line, popupBodyFont_, {195, 205, 205}));
        return result;
    };
    const auto trim = [](const std::string& text) {
        const auto first = text.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return std::string();
        return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
    };
    const auto popupText = [&](const PopupTopic& topic, const std::string& title, const std::string& body,
                               const std::string& asset) {
        SlidePopupEntry entry;
        entry.Title = MakeText(trim(title), popupTitleFont_, {255, 255, 255});
        entry.Body = makeLines(body);
        entry.Detail = detailBitmap(topic, asset);
        slidePopups_[topic] = std::move(entry);
    };
    const auto popup = [&](const PopupTopic& topic, int titleIndex, int bodyIndex, const std::string& fallbackTitle,
                           const std::string& asset) {
        popupText(topic, strings_.OptionString(titleIndex, fallbackTitle), strings_.OptionString(bodyIndex, ""), asset);
    };

    for (const auto setting : AllDetailSettings) {
        const auto label = strings_.OptionString(StringIndex(setting), FallbackLabel(setting));
        detailTitles_[setting] = MakeText(label, labelFont_, {195, 205, 205});
        detailHoverTitles_[setting] = MakeText(label, labelFont_, {255, 255, 255});
        detailAbout_[setting] = strings_.OptionString(StringIndex(setting) + 2, "");
        popup({PopupTopic::Kind::Detail, static_cast<int>(setting)}, StringIndex(setting) + 1, StringIndex(setting) + 2,
              FallbackLabel(setting), PopupAsset(setting));
    }

    constexpr const char* levelFallbacks[] = {"Low", "Med", "High"};
    for (int i = 0; i < 3; i++)
        levelLabels_.push_back(MakeText(strings_.OptionString(39 + i, levelFallbacks[i]), levelFont_, {195, 205, 205}));

    for (const auto option : AllPlayOptions) {
        const int stringIndex = StringIndex(option);
        const auto label = stringIndex >= 0 ? strings_.OptionString(stringIndex, FallbackLabel(option))
                                            : std::string(FallbackLabel(option));
        playLabels_[option] = MakeText(label, labelFont_, {195, 205, 205});
        playHoverLabels_[option] = MakeText(label, labelFont_, {255, 255, 255});
        const PopupTopic topic{PopupTopic::Kind::Option, static_cast<int>(option)};
        if (option == PlayOption::SmoothEdges) {
            const std::string body =
                "Redraws the outlines of objects as clean, smooth lines when you zoom in, instead of stair-stepped "
                "pixels. Needs Anti-alias.";
            playAbout_[option] = body;
            popupText(topic, "About Smooth Edges", body, PopupAsset(option));
        } else if (option == PlayOption::Fullscreen) {
            const std::string body =
                "Switches between windowed mode and borderless desktop fullscreen. Shortcut: Alt+Enter.";
            playAbout_[option] = body;
            popupText(topic, "About Fullscreen", body, PopupAsset(option));
        } else {
            playAbout_[option] = strings_.OptionString(stringIndex + 2, "");
            popup(topic, stringIndex + 1, stringIndex + 2, FallbackLabel(option), PopupAsset(option));
        }
    }

    const std::string uiScaleBody =
        "Adjusts interface and camera scale for high-resolution displays. Click the scale readout to reset to "
        "automatic scaling. Shortcuts: Ctrl/Cmd +/- and Ctrl/Cmd+0.";
    uiScaleTitle_ = MakeText("UI Scale", labelFont_, {195, 205, 205});
    uiScaleHoverTitle_ = MakeText("UI Scale", labelFont_, {255, 255, 255});
    uiScaleAbout_ = uiScaleBody;
    uiScaleValueLabels_.clear();
    uiScaleValueHoverLabels_.clear();
    uiScaleHintLabels_.clear();
    popupText({PopupTopic::Kind::UIScale, 0}, "About UI Scale", uiScaleBody, "UIGraphics/CPanel/PopupOptTransUI.bmp");

    popup({PopupTopic::Kind::ResetTutorial, 0}, 70, 71, "About Reset Tutorial",
          "UIGraphics/CPanel/PopupResetTutorial.bmp");
    pageIndicatorLabels_.clear();
}

const UIImage& OriginalOptionsPanelOverlay::GetSubpageTitleImage(const std::string& title) {
    auto found = subpageTitleImages_.find(title);
    if (found == subpageTitleImages_.end())
        found = subpageTitleImages_.emplace(title, MakeText(title, labelFont_, {132, 232, 245})).first;
    return found->second;
}

const UIImage& OriginalOptionsPanelOverlay::GetPageIndicatorLabel(int currentOneBased, int total) {
    const std::string text = std::to_string(currentOneBased) + "/" + std::to_string(total);
    auto found = pageIndicatorLabels_.find(text);
    if (found == pageIndicatorLabels_.end())
        found = pageIndicatorLabels_.emplace(text, MakeText(text, levelFont_, {195, 205, 205})).first;
    return found->second;
}

const UIImage& OriginalOptionsPanelOverlay::GetUIScaleHintLabel(const std::string& text) {
    auto found = uiScaleHintLabels_.find(text);
    // SimsVectorUiKit.TextMuted.
    if (found == uiScaleHintLabels_.end())
        found = uiScaleHintLabels_.emplace(text, MakeText(text, levelFont_, {150, 168, 170})).first;
    return found->second;
}

const UIImage& OriginalOptionsPanelOverlay::GetUIScaleValueLabel(const std::string& text, bool hover) {
    auto& images = hover ? uiScaleValueHoverLabels_ : uiScaleValueLabels_;
    auto found = images.find(text);
    if (found == images.end())
        found = images.emplace(text, MakeText(text, levelFont_, hover ? Rgb{255, 255, 255} : Rgb{195, 205, 205})).first;
    return found->second;
}

// --- state -------------------------------------------------------------------------------------------------------

int OriginalOptionsPanelOverlay::ActiveSubpage() const {
    return currentPage_ == Page::Graphics ? graphicsSubpage_ : currentPage_ == Page::Play ? playSubpage_ : 0;
}

int OriginalOptionsPanelOverlay::TotalSubpages(Page page) const {
    switch (page) {
        case Page::Graphics: return BuiltinGraphicsSubpageCount;
        case Page::Play: return BuiltinPlaySubpageCount;
        case Page::Sound: return 1;
        default: return 0;
    }
}

std::string OriginalOptionsPanelOverlay::CurrentSubpageTitle() const {
    switch (currentPage_) {
        case Page::Graphics:
            return graphicsSubpage_ == 1 ? "Display & Interface" : graphicsSubpage_ == 2 ? "Sprite Quality" : "Scene Graphics";
        case Page::Play: return "Gameplay";
        case Page::Sound: return "Sound";
        default: return "";
    }
}

void OriginalOptionsPanelOverlay::SetLotSaveDisabled(bool value) {
    lotSaveDisabled_ = value;
    if (hovered_ && !IsEnabled(*hovered_)) {
        hovered_.reset();
        suppressedTooltipButton_.reset();
        tooltipText_.reset();
        tooltipStartedAt_.reset();
    }
    if (hoveredOption_ && !IsEnabled(*hoveredOption_)) hoveredOption_.reset();
}

bool OriginalOptionsPanelOverlay::IsTransitioning() const {
    if (!playOptions_.InterfaceEffects || !pageTransitionStarted_) return false;
    const double total = currentPage_ != Page::None ? pageFadeInDelay_ + pageTransitionDuration_ : pageTransitionDuration_;
    return NowSeconds() - *pageTransitionStarted_ < total;
}

bool OriginalOptionsPanelOverlay::IsEnabled(Button button) const {
    // There is no audio, so there is nothing to set on the sound page.
    if (button == Button::Sound) return false;
    return !(lotSaveDisabled_ && (button == Button::ResetTutorial || button == Button::Save));
}

bool OriginalOptionsPanelOverlay::IsEnabled(PlayOption option) const {
    if (lotSaveDisabled_ &&
        (option == PlayOption::LivePIP || option == PlayOption::AutoSnapshot || option == PlayOption::QuickTips))
        return false;
    if ((option == PlayOption::SmoothEdges || option == PlayOption::FsrUpscaling) && !playOptions_.AntiAlias)
        return false;
    return true;
}

bool OriginalOptionsPanelOverlay::IsShown(Button button) const {
    return button != Button::ResetTutorial || (currentPage_ == Page::Play && playSubpage_ == 0);
}

void OriginalOptionsPanelOverlay::Select(Page page) {
    if (hovered_) suppressedTooltipButton_ = hovered_;
    tooltipText_.reset();
    tooltipStartedAt_.reset();
    if (currentPage_ == page) return;
    const bool hadActivePage = currentPage_ != Page::None;
    transitionFromParts_ = playOptions_.InterfaceEffects ? std::optional(lastPageContent_) : std::nullopt;
    pageFadeInDelay_ = playOptions_.InterfaceEffects && hadActivePage ? 0.333 : 0.0;
    pageTransitionDuration_ = 0.333;
    currentPage_ = page;
    graphicsSubpage_ = 0;
    playSubpage_ = 0;
    hoveredSubpageArrow_ = 0;
    pageTransitionStarted_ = playOptions_.InterfaceEffects ? std::optional(NowSeconds()) : std::nullopt;
    activePopupTopic_.reset();
    popupOpenedAt_.reset();
}

void OriginalOptionsPanelOverlay::SelectSubpage(Page page, int subpage) {
    if (currentPage_ != page) Select(page);
    const int total = TotalSubpages(page);
    if (total <= 0) return;
    const int clamped = std::clamp(subpage, 0, total - 1);
    if (page == Page::Graphics)
        graphicsSubpage_ = clamped;
    else if (page == Page::Play)
        playSubpage_ = clamped;
    ClearSubpageItemHover();
}

void OriginalOptionsPanelOverlay::ClearSubpageItemHover() {
    hoveredOption_.reset();
    hoveredRadio_.reset();
    hoveredDetail_.reset();
    hoveredUIScaleStep_.reset();
    hoveredUIScaleRow_ = false;
    activePopupTopic_.reset();
    popupOpenedAt_.reset();
}

void OriginalOptionsPanelOverlay::StepSubpage(int delta) {
    const int totalPages = TotalSubpages(currentPage_);
    if (totalPages <= 1 || (currentPage_ != Page::Graphics && currentPage_ != Page::Play)) return;
    if (playOptions_.InterfaceEffects) {
        transitionFromParts_ = lastPageContent_;
        pageFadeInDelay_ = 0.0;
        pageTransitionDuration_ = 0.16;
        pageTransitionStarted_ = NowSeconds();
    }
    int& subpage = currentPage_ == Page::Graphics ? graphicsSubpage_ : playSubpage_;
    subpage = ((subpage + delta) % totalPages + totalPages) % totalPages;
    ClearSubpageItemHover();
}

std::string OriginalOptionsPanelOverlay::CurrentUIScaleText() const {
    if (playOptions_.UIScale && *playOptions_.UIScale > 0.0f)
        return std::to_string(static_cast<int>(std::nearbyint(*playOptions_.UIScale * 100.0f))) + "%";
    return "Auto";
}

std::string OriginalOptionsPanelOverlay::CurrentUIScaleHintText() const {
    if (playOptions_.UIScale && *playOptions_.UIScale > 0.0f) return "Click % for Auto";
    return "Active: " +
           std::to_string(static_cast<int>(std::nearbyint(std::clamp(EffectiveUIScale, 0.75f, 3.5f) * 100.0f))) + "%";
}

// --- layout ------------------------------------------------------------------------------------------------------

OriginalOptionsPanelOverlay::UIScaleGeometry OriginalOptionsPanelOverlay::UIScaleRects(double top) const {
    constexpr double yLocal = 36.0, h = 18.0;
    const double titleW = uiScaleTitle_.Size.Width > 0 ? uiScaleTitle_.Size.Width : 54;
    const double xStart = SubpanelOrigin.X + 468;
    const double y = top + SubpanelOrigin.Y + yLocal;
    const CGRect minus{xStart, y, 16, h}, value{xStart + 18, y, 64, h}, plus{xStart + 84, y, 16, h};
    const double rowLeft = SubpanelOrigin.X + 460 - titleW;
    const CGRect row{rowLeft, y - 2, (xStart + 100) - rowLeft, h + 18};
    return {row, minus, value, plus};
}

std::optional<int> OriginalOptionsPanelOverlay::UIScaleStepAt(CGPoint point, CGSize canvas) const {
    if (currentPage_ != Page::Graphics || graphicsSubpage_ != 1) return std::nullopt;
    const auto rects = UIScaleRects(canvas.Height - 150);
    if (Contains(rects.Minus, point)) return -1;
    if (Contains(rects.Plus, point)) return 1;
    if (Contains(rects.Value, point)) return 0;
    return std::nullopt;
}

bool OriginalOptionsPanelOverlay::ShowsSubpageHeader() const {
    return (currentPage_ == Page::Graphics || currentPage_ == Page::Play) && TotalSubpages(currentPage_) > 1;
}

OriginalOptionsPanelOverlay::NavRects OriginalOptionsPanelOverlay::SubpageNavRects(double top) const {
    const double navX = SubpanelOrigin.X + 504, navY = top + SubpanelOrigin.Y + 2;
    return {{navX, navY, 14, 14}, {navX + 15, navY, 36, 14}, {navX + 52, navY, 14, 14}};
}

int OriginalOptionsPanelOverlay::SubpageArrowAt(CGPoint point, CGSize canvas) const {
    if (!ShowsSubpageHeader()) return 0;
    const auto rects = SubpageNavRects(canvas.Height - 150);
    if (Contains(rects.Left, point)) return -1;
    if (Contains(rects.Right, point)) return 1;
    return 0;
}

CGRect OriginalOptionsPanelOverlay::Rect(Button button, double top) const {
    const auto image = buttons_.find(button);
    const auto position = positions_.find(button);
    if (image == buttons_.end() || position == positions_.end()) return {};
    const double w = image->second.Size.Width / 4.0, h = image->second.Size.Height;
    if (button == Button::ResetTutorial && ShowsSubpageHeader())
        return {SubpanelOrigin.X + 548, top + SubpanelOrigin.Y + 44, w, h};
    return {SubpanelOrigin.X + position->second.X, top + SubpanelOrigin.Y + position->second.Y, w, h};
}

std::optional<Button> OriginalOptionsPanelOverlay::ButtonAt(CGPoint point, CGSize canvas) const {
    const double top = canvas.Height - 150;
    for (const auto button : AllButtons)
        if (IsShown(button) && Contains(Rect(button, top), point)) return button;
    return std::nullopt;
}

bool OriginalOptionsPanelOverlay::IsBuiltinOptionVisibleOnCurrentSubpage(PlayOption option) const {
    if (PageOf(option) != currentPage_) return false;
    if (currentPage_ == Page::Graphics) return GraphicsBuiltinSubpage(option) == graphicsSubpage_;
    if (currentPage_ == Page::Play) return playSubpage_ == 0;
    return false;
}

OriginalOptionsPanelOverlay::Placement OriginalOptionsPanelOverlay::BuiltinOptionPlacement(PlayOption option) const {
    if (PageOf(option) == Page::Graphics) {
        const double boxY = GraphicsLeftStartY + Row(option) * GraphicsLeftPitchY;
        const double labelY = boxY + std::max(0.0, std::floor((20.0 - labelFont_.LineHeight()) / 2.0));
        return {245.0, 271.0, boxY, labelY, 20.0};
    }
    if (ShowsSubpageHeader()) {
        const bool colB = IsColumnA(option);
        const double boxX = colB ? 392.0 : 245.0, labelX = boxX + 23.0, boxY = 21.0 + Row(option) * 18.0;
        const double labelY = boxY + std::max(0.0, std::floor((18.0 - labelFont_.LineHeight()) / 2.0));
        return {boxX, labelX, boxY, labelY, 18.0};
    }
    const auto column = PlayColumnClassic(option);
    const double classicLabelY = column.Y + Row(option) * playRows_.Size.Height;
    const double classicBoxY =
        classicLabelY + (labelFont_.LineHeight() - static_cast<int>(checkbox_.Size.Height)) / 2.0;
    return {column.Box, column.Label, classicBoxY, classicLabelY, 20.0};
}

CGRect OriginalOptionsPanelOverlay::OptionRect(PlayOption option, double top) const {
    const auto p = BuiltinOptionPlacement(option);
    const auto label = playLabels_.find(option);
    const double labelWidth = label != playLabels_.end() ? label->second.Size.Width : 90.0;
    const double height =
        PageOf(option) == Page::Graphics ? 20.0 : (ShowsSubpageHeader() ? 18.0 : playRows_.Size.Height);
    return {SubpanelOrigin.X + p.BoxX, top + SubpanelOrigin.Y + p.BoxY, p.LabelX - p.BoxX + labelWidth,
            std::min(height, std::max(p.BoxSize, 100.0 - p.BoxY))};
}

OriginalOptionsPanelOverlay::ColumnPlacement OriginalOptionsPanelOverlay::PlayColumnClassic(PlayOption option) const {
    const double inset = checkbox_.Size.Width / 4.0;
    const double boxB = playRows_.Origin.X - inset;
    if (!IsColumnA(option)) return {boxB, playRows_.Origin.X, playRows_.Origin.Y};
    double widest = 0;
    for (const auto candidate : AllPlayOptions) {
        if (PageOf(candidate) != Page::Play || IsColumnA(candidate)) continue;
        const auto label = playLabels_.find(candidate);
        if (label != playLabels_.end() && label->second.Size.Width > widest) widest = label->second.Size.Width;
    }
    const double label = boxB + widest + 70;
    return {label - inset, label, playRows_.Origin.Y};
}

std::optional<PlayOption> OriginalOptionsPanelOverlay::OptionRowAt(CGPoint point, CGSize canvas) const {
    if (currentPage_ != Page::Play && currentPage_ != Page::Graphics) return std::nullopt;
    const double top = canvas.Height - 150;
    for (const auto option : AllPlayOptions)
        if (IsBuiltinOptionVisibleOnCurrentSubpage(option) && Contains(OptionRect(option, top), point)) return option;
    return std::nullopt;
}

std::optional<PlayOption> OriginalOptionsPanelOverlay::OptionAt(CGPoint point, CGSize canvas) const {
    const auto option = OptionRowAt(point, canvas);
    return option && IsEnabled(*option) ? option : std::nullopt;
}

CGRect OriginalOptionsPanelOverlay::RadioRect(DetailSetting setting, int level, double top) const {
    constexpr double button = 20.0;
    const double x = SubpanelOrigin.X + radioRows_.Origin.X + level * (radioSize_.Width - button) / 2.0;
    return {std::floor(x), top + SubpanelOrigin.Y + GraphicsDetailStartY + static_cast<int>(setting) * GraphicsDetailPitchY,
            button, button};
}

CGRect OriginalOptionsPanelOverlay::DetailRowRect(DetailSetting setting, double top) const {
    double widest = 0;
    for (const auto& [key, image] : detailTitles_) widest = std::max(widest, image.Size.Width);
    const double y = top + SubpanelOrigin.Y + GraphicsDetailStartY + static_cast<int>(setting) * GraphicsDetailPitchY;
    constexpr double labelRightX = 478.0;
    return {SubpanelOrigin.X + labelRightX - widest, y, widest + (radioRows_.Origin.X - labelRightX) + radioSize_.Width,
            20.0};
}

std::optional<std::pair<DetailSetting, int>> OriginalOptionsPanelOverlay::RadioAt(CGPoint point, CGSize canvas) const {
    if (currentPage_ != Page::Graphics || graphicsSubpage_ != 0) return std::nullopt;
    const double top = canvas.Height - 150;
    for (const auto setting : AllDetailSettings)
        for (int level = 0; level < 3; level++)
            if (Contains(RadioRect(setting, level, top), point)) return std::pair{setting, level};
    return std::nullopt;
}

// --- pointer -----------------------------------------------------------------------------------------------------

void OriginalOptionsPanelOverlay::Hover(CGPoint point, CGSize canvas) {
    const double top = canvas.Height - 150;
    const auto hitButton = ButtonAt(point, canvas);
    const std::optional<Button> nextHovered = hitButton && IsEnabled(*hitButton) ? hitButton : std::nullopt;
    if (nextHovered != suppressedTooltipButton_) suppressedTooltipButton_.reset();
    hovered_ = nextHovered;
    hoveredOption_ = OptionAt(point, canvas);
    hoveredRadio_ = RadioAt(point, canvas);
    hoveredUIScaleStep_ = UIScaleStepAt(point, canvas);
    hoveredSubpageArrow_ = SubpageArrowAt(point, canvas);

    std::optional<DetailSetting> detailHit;
    bool scaleRowHit = false;
    if (currentPage_ == Page::Graphics && graphicsSubpage_ == 0) {
        for (const auto setting : AllDetailSettings)
            if (Contains(DetailRowRect(setting, top), point)) {
                detailHit = setting;
                break;
            }
    } else if (currentPage_ == Page::Graphics && graphicsSubpage_ == 1) {
        scaleRowHit = Contains(UIScaleRects(top).Row, point);
    }
    hoveredDetail_ = detailHit;
    hoveredUIScaleRow_ = scaleRowHit;

    std::optional<PopupTopic> newTopic;
    if (const auto rowOption = OptionRowAt(point, canvas))
        newTopic = PopupTopic{PopupTopic::Kind::Option, static_cast<int>(*rowOption)};
    else if (hoveredDetail_)
        newTopic = PopupTopic{PopupTopic::Kind::Detail, static_cast<int>(*hoveredDetail_)};
    else if (hoveredUIScaleRow_)
        newTopic = PopupTopic{PopupTopic::Kind::UIScale, 0};
    else if (hitButton == Button::ResetTutorial)
        newTopic = PopupTopic{PopupTopic::Kind::ResetTutorial, 0};

    if (newTopic) {
        if (!popupOpenedAt_) popupOpenedAt_ = NowSeconds();
        activePopupTopic_ = newTopic;
    } else if (point.Y < canvas.Height - 100 || (hovered_ && *hovered_ != Button::ResetTutorial)) {
        activePopupTopic_.reset();
        popupOpenedAt_.reset();
    }

    const std::optional<Button> tipButton = hovered_ && hovered_ != suppressedTooltipButton_ ? hovered_ : std::nullopt;
    std::optional<std::string> text;
    if (tipButton)
        if (const auto label = labels_.find(*tipButton); label != labels_.end()) text = label->second;
    if (text != tooltipText_) {
        tooltipText_ = text;
        tooltipStartedAt_.reset();
    }
    if (tipButton && text) {
        const auto buttonRect = Rect(*tipButton, top);
        tooltipAnchor_ = {point.X, std::min(point.Y, buttonRect.MinY() - 1)};
    }
}

void OriginalOptionsPanelOverlay::ClearHover() {
    hovered_.reset();
    suppressedTooltipButton_.reset();
    hoveredOption_.reset();
    hoveredRadio_.reset();
    hoveredDetail_.reset();
    hoveredUIScaleStep_.reset();
    hoveredUIScaleRow_ = false;
    hoveredSubpageArrow_ = 0;
    activePopupTopic_.reset();
    popupOpenedAt_.reset();
    tooltipText_.reset();
    tooltipStartedAt_.reset();
}

std::vector<UIPart> OriginalOptionsPanelOverlay::TooltipParts(CGSize canvas, bool enabled, bool quickTips) {
    if (tooltipQuickTips_ != quickTips) {
        tooltipStartedAt_.reset();
        tooltipQuickTips_ = quickTips;
    }
    if (!enabled || !tooltipText_) {
        tooltipStartedAt_.reset();
        return {};
    }
    const auto progress = PlacementTooltip::Progress(tooltipStartedAt_, quickTips, NowSeconds());
    if (!progress) return {};
    try {
        if (!tooltipImage_ || tooltipImage_->first != *tooltipText_)
            tooltipImage_.emplace(*tooltipText_, CreateImage(PlacementTooltip::RasterizeHiDpi(*tooltipText_, tooltipFont_)));
        const auto& image = tooltipImage_->second;
        const auto rect = PlacementTooltip::Rect(image.Size, {tooltipAnchor_.X, tooltipAnchor_.Y - 1}, canvas);
        if (rect.Height <= 0) return {};
        const double lift = (1.0 - *progress) * 2.0;
        return {UIPart{image,
                       {rect.MinX(), rect.MinY() + lift, rect.Width, rect.Height},
                       {0, 0, 1, 1},
                       static_cast<float>(std::clamp(*progress, 0.0, 1.0))}};
    } catch (const std::exception&) {
        return {};
    }
}

std::string OriginalOptionsPanelOverlay::AboutText(CGPoint point, CGSize canvas) const {
    const double top = canvas.Height - 150;
    std::optional<DetailSetting> detail;
    if (currentPage_ == Page::Graphics && graphicsSubpage_ == 0)
        for (const auto setting : AllDetailSettings)
            if (Contains(DetailRowRect(setting, top), point)) {
                detail = setting;
                break;
            }
    std::string result;
    const auto option = OptionRowAt(point, canvas);
    if (option && playAbout_.count(*option))
        result = playAbout_.at(*option);
    else if (detail && detailAbout_.count(*detail))
        result = detailAbout_.at(*detail);
    else if (currentPage_ == Page::Graphics && graphicsSubpage_ == 1 && Contains(UIScaleRects(top).Row, point))
        result = uiScaleAbout_;
    else if (ButtonAt(point, canvas) == Button::ResetTutorial)
        result = resetTutorialAbout_;
    return result;
}

std::vector<std::pair<std::string, CGRect>> OriginalOptionsPanelOverlay::Controls(CGSize canvas) const {
    const double top = canvas.Height - 150;
    std::vector<std::pair<std::string, CGRect>> result;
    for (const auto button : AllButtons)
        if (IsEnabled(button) && IsShown(button)) {
            const auto label = labels_.find(button);
            result.emplace_back(label != labels_.end() ? label->second : std::string(FallbackLabel(button)),
                                Rect(button, top));
        }
    if (currentPage_ != Page::Play && currentPage_ != Page::Graphics) return result;

    if (ShowsSubpageHeader()) {
        const auto rects = SubpageNavRects(top);
        const std::string category = currentPage_ == Page::Graphics ? "Graphics" : "Play";
        result.emplace_back("Previous " + category + " Page", rects.Left);
        result.emplace_back("Next " + category + " Page", rects.Right);
    }
    for (const auto option : AllPlayOptions)
        if (IsBuiltinOptionVisibleOnCurrentSubpage(option) && IsEnabled(option))
            result.emplace_back(std::string(FallbackLabel(option)) + (Value(option, playOptions_) ? ", on" : ", off"),
                                OptionRect(option, top));

    if (currentPage_ == Page::Graphics && graphicsSubpage_ == 0) {
        constexpr const char* levels[] = {"Low", "Med", "High"};
        for (const auto setting : AllDetailSettings)
            for (int level = 0; level < 3; level++)
                result.emplace_back(std::string(FallbackLabel(setting)) + " " + levels[level] +
                                        (playOptions_.Detail(setting) == level ? ", on" : ", off"),
                                    RadioRect(setting, level, top));
    } else if (currentPage_ == Page::Graphics && graphicsSubpage_ == 1) {
        const auto rects = UIScaleRects(top);
        result.emplace_back("Decrease UI Scale", rects.Minus);
        result.emplace_back("UI Scale " + CurrentUIScaleText(), rects.Value);
        result.emplace_back("Increase UI Scale", rects.Plus);
    }
    return result;
}

// --- drawing -----------------------------------------------------------------------------------------------------

std::vector<UIPart> OriginalOptionsPanelOverlay::SlidePopupParts(CGSize canvas) {
    const auto found = activePopupTopic_ ? slidePopups_.find(*activePopupTopic_) : slidePopups_.end();
    if (found == slidePopups_.end()) return {};
    const auto& entry = found->second;
    const int textHeight = static_cast<int>(entry.Title.Size.Height) +
                           static_cast<int>(entry.Body.size()) * popupBodyFont_.LineHeight();
    const double height = std::max(127, textHeight + 24);
    constexpr double width = 540;
    const double panelBottom = canvas.Height - 100;
    const double elapsed = playOptions_.InterfaceEffects ? (popupOpenedAt_ ? NowSeconds() - *popupOpenedAt_ : 0.25) : 0.25;
    const double progress = std::clamp(elapsed / 0.25, 0.0, 1.0);
    const double visibleHeight = std::round(height * progress);
    if (visibleHeight <= 0) return {};

    const double x = std::min(std::max(8.0, SubpanelOrigin.X + 580 - width), canvas.Width - width);
    const double y = panelBottom - visibleHeight;
    std::vector<UIPart> parts;

    const double tileW = popupTiles_.Size.Width / 3.0, tileH = popupTiles_.Size.Height / 3.0;
    const double xs[] = {x, x + tileW, x + width - tileW, x + width};
    const double ys[] = {y, y + tileH, y + height - tileH, y + height};
    for (int row = 0; row < 3; row++)
        for (int col = 0; col < 3; col++) {
            const CGRect cell{xs[col], ys[row], xs[col + 1] - xs[col], ys[row + 1] - ys[row]};
            if (cell.MinY() >= panelBottom) continue;
            const double clippedH = std::min(cell.MaxY(), panelBottom) - cell.MinY();
            const float vScale = static_cast<float>(clippedH / std::max(1.0, cell.Height)) / 3.0f;
            parts.push_back({popupTiles_,
                             {cell.MinX(), cell.MinY(), cell.Width, clippedH},
                             {col / 3.0f, row / 3.0f, 1.0f / 3.0f, vScale}});
        }

    const auto& detail = entry.Detail;
    if (detail.Size.Width > 0 && detail.Size.Height > 0) {
        const double detailX = x + std::floor((168 - detail.Size.Width) / 2.0);
        const double detailY = y + std::floor((height - detail.Size.Height) / 2.0);
        if (detailY < panelBottom) {
            const double clippedH = std::min(detail.Size.Height, panelBottom - detailY);
            parts.push_back({detail,
                             {detailX, detailY, detail.Size.Width, clippedH},
                             {0, 0, 1, static_cast<float>(clippedH / detail.Size.Height)}});
        }
    }

    const double titleY = y + 12;
    if (titleY + entry.Title.Size.Height <= panelBottom)
        parts.push_back({entry.Title, {x + 178, titleY, entry.Title.Size.Width, entry.Title.Size.Height}});

    double lineY = titleY + popupTitleFont_.LineHeight();
    for (const auto& line : entry.Body) {
        if (line.Size.Width > 0 && lineY + line.Size.Height <= panelBottom)
            parts.push_back({line, {x + 178, lineY, line.Size.Width, line.Size.Height}});
        lineY += popupBodyFont_.LineHeight();
    }
    return parts;
}

void OriginalOptionsPanelOverlay::AppendArrowButton(std::vector<UIPart>& target, bool right, const CGRect& rect,
                                                    bool hovered, bool enabled) const {
    const auto& strip = rect.Width <= 14.5 ? (right ? arrowRight14_ : arrowLeft14_) : (right ? arrowRight16_ : arrowLeft16_);
    const float state = !enabled ? 2.0f : hovered ? 1.0f : 0.0f;
    target.push_back({strip, rect, {state / 3.0f, 0, 1.0f / 3.0f, 1}});
}

const UIImage& OriginalOptionsPanelOverlay::Label(const std::map<PlayOption, UIImage>& images, PlayOption option) const {
    static const UIImage none;
    const auto found = images.find(option);
    return found != images.end() ? found->second : none;
}

std::vector<UIPart> OriginalOptionsPanelOverlay::Parts(CGSize canvas) {
    const double top = canvas.Height - 150;
    auto parts = SlidePopupParts(canvas);
    parts.push_back({universal_, {0, top - 33, universal_.Size.Width, universal_.Size.Height}});
    parts.push_back({patch_, {183, top - 33 + 83, patch_.Size.Width, patch_.Size.Height}});
    parts.push_back({toothpickHoriz_,
                     {SubpanelOrigin.X + 16, top + SubpanelOrigin.Y + 51, toothpickHoriz_.Size.Width,
                      toothpickHoriz_.Size.Height}});
    parts.push_back({toothpickVert_,
                     {SubpanelOrigin.X + 222, top + SubpanelOrigin.Y + 6, toothpickVert_.Size.Width,
                      toothpickVert_.Size.Height}});

    for (const auto button : AllButtons) {
        if (button == Button::ResetTutorial || !IsShown(button)) continue;
        const auto image = buttons_.find(button);
        if (image == buttons_.end()) continue;
        const bool selected = (button == Button::Sound && currentPage_ == Page::Sound) ||
                              (button == Button::Graphics && currentPage_ == Page::Graphics) ||
                              (button == Button::Play && currentPage_ == Page::Play);
        const float frame = !IsEnabled(button) ? 3.0f : selected ? 1.0f : hovered_ == button ? 2.0f : 0.0f;
        parts.push_back({image->second, Rect(button, top), {frame / 4.0f, 0, 0.25f, 1}});
    }

    float effectOpacity;
    std::optional<float> outgoingOpacity;
    if (pageTransitionStarted_ && playOptions_.InterfaceEffects) {
        const double elapsed = NowSeconds() - *pageTransitionStarted_;
        const float outProgress = std::clamp(static_cast<float>(elapsed / pageTransitionDuration_), 0.0f, 1.0f);
        if (outProgress < 1.0f) outgoingOpacity = 1.0f - outProgress;
        if (currentPage_ != Page::None) {
            const float inProgress =
                elapsed > pageFadeInDelay_
                    ? std::clamp(static_cast<float>((elapsed - pageFadeInDelay_) / pageTransitionDuration_), 0.0f, 1.0f)
                    : 0.0f;
            effectOpacity = inProgress;
            if (inProgress >= 1.0f) {
                pageTransitionStarted_.reset();
                transitionFromParts_.reset();
                pageFadeInDelay_ = 0.0;
            }
        } else {
            effectOpacity = 0.0f;
            if (outProgress >= 1.0f) {
                pageTransitionStarted_.reset();
                transitionFromParts_.reset();
                pageFadeInDelay_ = 0.0;
            }
        }
    } else {
        if (!playOptions_.InterfaceEffects) {
            pageTransitionStarted_.reset();
            transitionFromParts_.reset();
            pageFadeInDelay_ = 0.0;
        }
        effectOpacity = 1.0f;
    }

    std::vector<UIPart> pageContent;

    if (ShowsSubpageHeader()) {
        const auto& titleImg = GetSubpageTitleImage(CurrentSubpageTitle());
        if (titleImg.Size.Width > 0 && titleImg.Size.Height > 0)
            pageContent.push_back({titleImg,
                                   {SubpanelOrigin.X + 245,
                                    top + SubpanelOrigin.Y + 2 + std::floor((14.0 - titleImg.Size.Height) / 2.0),
                                    titleImg.Size.Width, titleImg.Size.Height}});

        const auto nav = SubpageNavRects(top);
        const auto& pageImg = GetPageIndicatorLabel(ActiveSubpage() + 1, TotalSubpages(currentPage_));
        AppendArrowButton(pageContent, false, nav.Left, hoveredSubpageArrow_ == -1);
        pageContent.push_back({pageImg,
                               {nav.Label.MinX() + std::floor((nav.Label.Width - pageImg.Size.Width) / 2.0),
                                nav.Label.MinY() + std::floor((nav.Label.Height - pageImg.Size.Height) / 2.0),
                                pageImg.Size.Width, pageImg.Size.Height}});
        AppendArrowButton(pageContent, true, nav.Right, hoveredSubpageArrow_ == 1);
        pageContent.push_back({toothpickHoriz_,
                               {SubpanelOrigin.X + 242, top + SubpanelOrigin.Y + 18, 328, 2},
                               {0, 0, 1, 1},
                               0.55f});
    }

    if (IsShown(Button::ResetTutorial)) {
        if (const auto reset = buttons_.find(Button::ResetTutorial); reset != buttons_.end()) {
            const float frame = !IsEnabled(Button::ResetTutorial) ? 3.0f : hovered_ == Button::ResetTutorial ? 2.0f : 0.0f;
            pageContent.push_back({reset->second, Rect(Button::ResetTutorial, top), {frame / 4.0f, 0, 0.25f, 1}});
        }
    }

    if (currentPage_ == Page::Play || currentPage_ == Page::Graphics) {
        for (const auto option : AllPlayOptions) {
            if (!IsBuiltinOptionVisibleOnCurrentSubpage(option)) continue;
            const float pair = !IsEnabled(option) ? 2.0f : hoveredOption_ == option ? 1.0f : 0.0f;
            const float frame = pair * 2.0f + (Value(option, playOptions_) ? 1.0f : 0.0f);
            const auto& label = hoveredOption_ == option ? Label(playHoverLabels_, option) : Label(playLabels_, option);
            const auto p = BuiltinOptionPlacement(option);
            const double drawH = p.BoxSize < 19.0 ? 18.0 : checkbox_.Size.Height;
            pageContent.push_back({checkbox_,
                                   {SubpanelOrigin.X + p.BoxX, top + SubpanelOrigin.Y + p.BoxY, p.BoxSize, drawH},
                                   {frame / 6.0f, 0, 1.0f / 6.0f, 1}});
            if (label.Size.Width > 0 && label.Size.Height > 0)
                pageContent.push_back({label,
                                       {SubpanelOrigin.X + p.LabelX, top + SubpanelOrigin.Y + p.LabelY, label.Size.Width,
                                        label.Size.Height},
                                       {0, 0, 1, 1},
                                       IsEnabled(option) ? 1.0f : 0.55f});
        }
    }

    if (currentPage_ == Page::Graphics && graphicsSubpage_ == 0) {
        constexpr double labelRightX = 478.0;
        for (const auto setting : AllDetailSettings) {
            const auto& titles = hoveredDetail_ == setting ? detailHoverTitles_ : detailTitles_;
            if (const auto found = titles.find(setting); found != titles.end()) {
                const auto& title = found->second;
                if (title.Size.Width > 0 && title.Size.Height > 0) {
                    const double radioY =
                        top + SubpanelOrigin.Y + GraphicsDetailStartY + static_cast<int>(setting) * GraphicsDetailPitchY;
                    pageContent.push_back({title,
                                           {SubpanelOrigin.X + labelRightX - title.Size.Width,
                                            radioY + std::floor((20.0 - title.Size.Height) / 2.0), title.Size.Width,
                                            title.Size.Height}});
                }
            }
            for (int level = 0; level < 3; level++) {
                const bool isHovered = hoveredRadio_ && hoveredRadio_->first == setting && hoveredRadio_->second == level;
                const float pair = isHovered ? 1.0f : 0.0f;
                const float frame = pair * 2.0f + (playOptions_.Detail(setting) == level ? 1.0f : 0.0f);
                pageContent.push_back({radio_, RadioRect(setting, level, top), {frame / 6.0f, 0, 1.0f / 6.0f, 1}});
            }
        }

        const auto first = RadioRect(DetailSetting::Terrain, 0, top);
        const double spanMinX = first.MinX() - 8, spanWidth = radioSize_.Width + 13;
        const double third = std::floor(spanWidth / 3.0);
        for (std::size_t level = 0; level < levelLabels_.size(); level++) {
            const auto& label = levelLabels_[level];
            pageContent.push_back({label,
                                   {std::floor(spanMinX + static_cast<double>(level) * third + (third - label.Size.Width) / 2.0),
                                    top + SubpanelOrigin.Y + 23.0, label.Size.Width, label.Size.Height}});
        }
    } else if (currentPage_ == Page::Graphics && graphicsSubpage_ == 1) {
        const auto rects = UIScaleRects(top);
        const auto& scaleTitle = hoveredUIScaleRow_ ? uiScaleHoverTitle_ : uiScaleTitle_;
        if (scaleTitle.Size.Width > 0 && scaleTitle.Size.Height > 0)
            pageContent.push_back({scaleTitle,
                                   {SubpanelOrigin.X + 460 - scaleTitle.Size.Width,
                                    rects.Minus.MinY() + std::floor((rects.Minus.Height - scaleTitle.Size.Height) / 2.0),
                                    scaleTitle.Size.Width, scaleTitle.Size.Height}});

        pageContent.push_back({GetRecessedWell(static_cast<int>(rects.Value.Width), static_cast<int>(rects.Value.Height)),
                               rects.Value});
        AppendArrowButton(pageContent, false, rects.Minus, hoveredUIScaleStep_ == -1);
        AppendArrowButton(pageContent, true, rects.Plus, hoveredUIScaleStep_ == 1);

        const auto& valImg = GetUIScaleValueLabel(CurrentUIScaleText(), hoveredUIScaleStep_ == 0);
        pageContent.push_back({valImg,
                               {rects.Value.MinX() + std::floor((rects.Value.Width - valImg.Size.Width) / 2.0),
                                rects.Value.MinY() + std::floor((rects.Value.Height - valImg.Size.Height) / 2.0),
                                valImg.Size.Width, valImg.Size.Height}});

        const auto& hintImg = GetUIScaleHintLabel(CurrentUIScaleHintText());
        if (hintImg.Size.Width > 0 && hintImg.Size.Height > 0) {
            const double spanCenter = (rects.Minus.MinX() + rects.Plus.MaxX()) * 0.5;
            pageContent.push_back({hintImg,
                                   {std::floor(spanCenter - hintImg.Size.Width * 0.5), rects.Value.MaxY() + 5.0,
                                    hintImg.Size.Width, hintImg.Size.Height}});
        }
    }

    lastPageContent_ = pageContent;
    if (transitionFromParts_ && outgoingOpacity && *outgoingOpacity > 0.0f)
        for (const auto& p : *transitionFromParts_) parts.push_back({p.Image, p.Rect, p.UV, p.Opacity * *outgoingOpacity});
    if (effectOpacity > 0.0f)
        for (const auto& p : pageContent) parts.push_back({p.Image, p.Rect, p.UV, p.Opacity * effectOpacity});
    return parts;
}

// --- the extension methods ---------------------------------------------------------------------------------------

const char* OriginalOptionsPanelOverlay::Asset(Button button) {
    switch (button) {
        case Button::Neighborhood: return "UIGraphics/cpanel/Buttons/OptNbhd.bmp";
        case Button::Save: return "UIGraphics/cpanel/Buttons/OptSave.BMP";
        case Button::Quit: return "UIGraphics/cpanel/Buttons/OptExit.bmp";
        case Button::Graphics: return "UIGraphics/cpanel/Buttons/optgraphics.bmp";
        case Button::Sound: return "UIGraphics/cpanel/Buttons/optsound.bmp";
        case Button::Play: return "UIGraphics/cpanel/Buttons/optplay.bmp";
        case Button::ResetTutorial: return "UIGraphics/cpanel/Buttons/opttutreset.BMP";
    }
    return "";
}

int OriginalOptionsPanelOverlay::StringIndex(Button button) {
    constexpr int indexes[] = {0, 2, 4, 6, 8, 10, 68};
    return indexes[static_cast<int>(button)];
}

CGPoint OriginalOptionsPanelOverlay::FallbackPosition(Button button) {
    constexpr CGPoint positions[] = {{88, 6}, {29, 6}, {159, 6}, {29, 58}, {89, 58}, {151, 58}, {555, 7}};
    return positions[static_cast<int>(button)];
}

const char* OriginalOptionsPanelOverlay::FallbackLabel(Button button) {
    constexpr const char* labels[] = {"Neighborhood",  "Save",         "Quit",          "Graphics Options",
                                      "Sound Options", "Play Options", "Reset Tutorial"};
    return labels[static_cast<int>(button)];
}

int OriginalOptionsPanelOverlay::StringIndex(DetailSetting setting) { return setting == DetailSetting::Terrain ? 28 : 31; }

const char* OriginalOptionsPanelOverlay::FallbackLabel(DetailSetting setting) {
    return setting == DetailSetting::Terrain ? "Terrain Detail" : "Character Detail";
}

const char* OriginalOptionsPanelOverlay::PopupAsset(DetailSetting setting) {
    return setting == DetailSetting::Terrain ? "UIGraphics/CPanel/PopupOptTerrainDetail.bmp"
                                             : "UIGraphics/CPanel/PopupOptCharDetail.bmp";
}

Page OriginalOptionsPanelOverlay::PageOf(PlayOption option) {
    return static_cast<int>(option) < 8 ? Page::Play : Page::Graphics;
}

int OriginalOptionsPanelOverlay::GraphicsBuiltinSubpage(PlayOption option) {
    switch (option) {
        case PlayOption::AntiAlias:
        case PlayOption::Shadows:
        case PlayOption::Lighting: return 0;
        case PlayOption::Fullscreen:
        case PlayOption::SharpText:
        case PlayOption::InterfaceEffects: return 1;
        case PlayOption::SmoothEdges:
        case PlayOption::FsrUpscaling: return 2;
        default: return 0;
    }
}

int OriginalOptionsPanelOverlay::Row(PlayOption option) {
    switch (option) {
        case PlayOption::AntiAlias: return 0;
        case PlayOption::Shadows: return 1;
        case PlayOption::Lighting: return 2;
        case PlayOption::Fullscreen: return 0;
        case PlayOption::SharpText: return 1;
        case PlayOption::InterfaceEffects: return 2;
        case PlayOption::SmoothEdges: return 0;
        case PlayOption::FsrUpscaling: return 1;
        default: return static_cast<int>(option) % 4;
    }
}

bool OriginalOptionsPanelOverlay::IsColumnA(PlayOption option) {
    const int value = static_cast<int>(option);
    return value >= 4 && value < 8;
}

int OriginalOptionsPanelOverlay::StringIndex(PlayOption option) {
    constexpr int indexes[] = {56, 59, 62, 65, 72, 75, 78, 81, 14, 17, 20, 23, -1, -1, -1, -1};
    return indexes[static_cast<int>(option)];
}

const char* OriginalOptionsPanelOverlay::FallbackLabel(PlayOption option) {
    constexpr const char* labels[] = {"Auto-Centering", "Free Will",    "Edge Scrolling",    "Sim In Background",
                                      "Quick Tips",     "Auto Snapshot", "Live PIP",         "Export HTML",
                                      "Anti-alias",     "Shadows",       "Lighting",         "Interface Effects",
                                      "Sharp Text",     "Fullscreen",    "Smooth Edges",     "FSR Upscaling"};
    return labels[static_cast<int>(option)];
}

const char* OriginalOptionsPanelOverlay::PopupAsset(PlayOption option) {
    switch (option) {
        case PlayOption::AutoCenter: return "UIGraphics/CPanel/PopupOptAutoCenter.bmp";
        case PlayOption::FreeWill: return "UIGraphics/CPanel/PopupOptFreeWill.bmp";
        case PlayOption::EdgeScrolling: return "UIGraphics/CPanel/PopupOptEdgeScroll.bmp";
        case PlayOption::SimInBackground: return "UIGraphics/CPanel/PopupOptSimInBack.bmp";
        case PlayOption::QuickTips: return "UIGraphics/CPanel/PopupOptQuickTips.bmp";
        case PlayOption::AutoSnapshot: return "UIGraphics/CPanel/PopupOptAutoSnap.bmp";
        case PlayOption::LivePIP: return "UIGraphics/CPanel/PopupOptLivePIP.bmp";
        case PlayOption::ExportHTML: return "UIGraphics/CPanel/PopupExportHTML.bmp";
        case PlayOption::AntiAlias: return "UIGraphics/CPanel/PopupOptAntiAlias.bmp";
        case PlayOption::Shadows: return "UIGraphics/CPanel/PopupOptShadows.bmp";
        case PlayOption::Lighting: return "UIGraphics/CPanel/PopupOptLighting.bmp";
        case PlayOption::InterfaceEffects: return "UIGraphics/CPanel/PopupOptTransUI.bmp";
        case PlayOption::SharpText: return "UIGraphics/CPanel/PopupOptAntiAlias.bmp";
        case PlayOption::Fullscreen: return "UIGraphics/CPanel/PopupOptTransUI.bmp";
        case PlayOption::SmoothEdges: return "UIGraphics/CPanel/PopupOptAntiAlias.bmp";
        case PlayOption::FsrUpscaling: return "UIGraphics/CPanel/PopupOptAntiAlias.bmp";
    }
    return "";
}

bool OriginalOptionsPanelOverlay::Value(PlayOption option, const PlayOptionsState& options) {
    switch (option) {
        case PlayOption::AutoCenter: return options.AutoCenter;
        case PlayOption::FreeWill: return options.FreeWill;
        case PlayOption::EdgeScrolling: return options.EdgeScrolling;
        case PlayOption::QuickTips: return options.QuickTips;
        case PlayOption::Lighting: return options.Lighting;
        case PlayOption::SimInBackground: return options.SimInBackground;
        case PlayOption::AntiAlias: return options.AntiAlias;
        case PlayOption::Shadows: return options.Shadows;
        case PlayOption::InterfaceEffects: return options.InterfaceEffects;
        case PlayOption::ExportHTML: return options.ExportHTML;
        case PlayOption::AutoSnapshot: return options.AutoSnapshot;
        case PlayOption::LivePIP: return options.LivePIP;
        case PlayOption::SharpText: return options.SharpText;
        case PlayOption::Fullscreen: return options.Fullscreen;
        case PlayOption::SmoothEdges: return options.SmoothEdges;
        case PlayOption::FsrUpscaling: return options.FsrUpscaling;
    }
    return false;
}

OriginalOptionsPanelOverlay::PlayOptionsState OriginalOptionsPanelOverlay::Toggled(PlayOption option,
                                                                                    const PlayOptionsState& options) {
    auto copy = options;
    switch (option) {
        case PlayOption::Lighting: copy.Lighting = !copy.Lighting; break;
        case PlayOption::AutoCenter: copy.AutoCenter = !copy.AutoCenter; break;
        case PlayOption::FreeWill: copy.FreeWill = !copy.FreeWill; break;
        case PlayOption::EdgeScrolling: copy.EdgeScrolling = !copy.EdgeScrolling; break;
        case PlayOption::QuickTips: copy.QuickTips = !copy.QuickTips; break;
        case PlayOption::SimInBackground: copy.SimInBackground = !copy.SimInBackground; break;
        case PlayOption::ExportHTML: copy.ExportHTML = !copy.ExportHTML; break;
        case PlayOption::AntiAlias: copy.AntiAlias = !copy.AntiAlias; break;
        case PlayOption::Shadows: copy.Shadows = !copy.Shadows; break;
        case PlayOption::InterfaceEffects: copy.InterfaceEffects = !copy.InterfaceEffects; break;
        case PlayOption::AutoSnapshot: copy.AutoSnapshot = !copy.AutoSnapshot; break;
        case PlayOption::LivePIP: copy.LivePIP = !copy.LivePIP; break;
        case PlayOption::SharpText: copy.SharpText = !copy.SharpText; break;
        case PlayOption::Fullscreen: copy.Fullscreen = !copy.Fullscreen; break;
        case PlayOption::SmoothEdges: copy.SmoothEdges = !copy.SmoothEdges; break;
        case PlayOption::FsrUpscaling: copy.FsrUpscaling = !copy.FsrUpscaling; break;
    }
    return copy;
}

}  // namespace SimsSDL
