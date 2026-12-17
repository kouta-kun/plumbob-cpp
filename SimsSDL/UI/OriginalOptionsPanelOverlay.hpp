#pragma once

// OriginalOptionsPanelOverlay.cs: the options in place of the live panel, with its Graphics, Sound and Play pages.
// Left out: plugin subpages, the sharp text option and the vector kit (the arrow buttons and the value wells are drawn
// here as plain pictures), the FSR option (the renderer has none), the sound page (there is no audio). Works in
// logical canvas units like the other panels; the controller acts on what ButtonAt, OptionAt and the others find.
#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Json.hpp"
#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/UI/OriginalUIStrings.hpp"
#include "SimsSDL/UI/UIDraw.hpp"

namespace SimsSDL {

class OriginalOptionsPanelOverlay {
public:
    enum class Button { Neighborhood, Save, Quit, Graphics, Sound, Play, ResetTutorial };
    enum class Page { None, Graphics, Sound, Play };

    enum class DetailSetting { Terrain, Character };

    // What options.json holds (the member names are the C#'s JSON names with a capital).
    struct PlayOptionsState {
        static constexpr int CurrentSchemaVersion = 2;

        int SchemaVersion = CurrentSchemaVersion;
        bool AutoCenter = true;
        bool FreeWill = true;
        bool EdgeScrolling = true;
        bool QuickTips = true;
        bool Lighting = true;
        bool SimInBackground = true;
        bool AntiAlias = true;
        bool Shadows = true;
        bool InterfaceEffects = true;
        bool AutoSnapshot = true;
        bool LivePIP = true;
        bool ExportHTML = false;
        bool SharpText = true;
        bool SmoothEdges = true;
        bool FsrUpscaling = false;
        bool Fullscreen = false;
        std::optional<float> UIScale;
        int TerrainDetail = 2;
        int CharacterDetail = 2;

        int Detail(DetailSetting setting) const;  // 0 to 2
        static PlayOptionsState NormalizeLoaded(PlayOptionsState parsed, bool hadExplicitSchemaVersion);
        // System.Text.Json's reading and writing of the C# record: missing members keep their defaults.
        static PlayOptionsState FromJson(const Base::Json& json);
        Base::Json ToJson() const;
    };

    enum class PlayOption {
        AutoCenter,
        FreeWill,
        EdgeScrolling,
        SimInBackground,
        QuickTips,
        AutoSnapshot,
        LivePIP,
        ExportHTML,
        AntiAlias,
        Shadows,
        Lighting,
        InterfaceEffects,
        SharpText,
        Fullscreen,
        SmoothEdges,
        FsrUpscaling
    };

    static constexpr CGPoint SubpanelOrigin{220, 50};

    OriginalOptionsPanelOverlay(const GameContent& content, const OriginalUIStrings& strings,
                                const SimsBitmapFont& font, UIImage universal);

    // Seconds.
    std::function<double()> Clock;
    float EffectiveUIScale = 1.15f;
    std::optional<int> HoveredUIScaleStep() const { return hoveredUIScaleStep_; }
    bool HoveredUIScaleRow() const { return hoveredUIScaleRow_; }

    const std::map<Button, std::string>& Labels() const { return labels_; }
    Page CurrentPage() const { return currentPage_; }
    int GraphicsSubpage() const { return graphicsSubpage_; }
    int PlaySubpage() const { return playSubpage_; }
    int ActiveSubpage() const;
    int TotalSubpages(Page page) const;
    std::string CurrentSubpageTitle() const;
    std::optional<Button> Hovered() const { return hovered_; }
    int HoveredSubpageArrow() const { return hoveredSubpageArrow_; }

    const PlayOptionsState& PlayOptions() const { return playOptions_; }
    void SetPlayOptions(const PlayOptionsState& value) { playOptions_ = value; }
    bool LotSaveDisabled() const { return lotSaveDisabled_; }
    void SetLotSaveDisabled(bool value);
    // True while a page fades.
    bool IsTransitioning() const;

    bool IsEnabled(Button button) const;
    bool IsEnabled(PlayOption option) const;
    bool IsShown(Button button) const;
    void Select(Page page);
    void SelectSubpage(Page page, int subpage);
    void StepSubpage(int delta);
    std::string CurrentUIScaleText() const;
    std::optional<int> UIScaleStepAt(CGPoint point, CGSize canvas) const;
    int SubpageArrowAt(CGPoint point, CGSize canvas) const;
    std::optional<Button> ButtonAt(CGPoint point, CGSize canvas) const;
    void Hover(CGPoint point, CGSize canvas);
    void ClearHover();
    std::optional<std::pair<DetailSetting, int>> RadioAt(CGPoint point, CGSize canvas) const;
    std::optional<PlayOption> OptionAt(CGPoint point, CGSize canvas) const;
    std::string AboutText(CGPoint point, CGSize canvas) const;
    std::vector<std::pair<std::string, CGRect>> Controls(CGSize canvas) const;
    std::vector<UIPart> TooltipParts(CGSize canvas, bool enabled, bool quickTips = true);
    std::vector<UIPart> Parts(CGSize canvas);

    // The extension methods at the end of the C# file.
    static const char* Asset(Button button);
    static int StringIndex(Button button);
    static CGPoint FallbackPosition(Button button);
    static const char* FallbackLabel(Button button);
    static int StringIndex(DetailSetting setting);
    static const char* FallbackLabel(DetailSetting setting);
    static const char* PopupAsset(DetailSetting setting);
    static Page PageOf(PlayOption option);
    static int GraphicsBuiltinSubpage(PlayOption option);
    static int Row(PlayOption option);
    static bool IsColumnA(PlayOption option);
    static int StringIndex(PlayOption option);
    static const char* FallbackLabel(PlayOption option);
    static const char* PopupAsset(PlayOption option);
    static bool Value(PlayOption option, const PlayOptionsState& options);
    static PlayOptionsState Toggled(PlayOption option, const PlayOptionsState& options);

private:
    // What a popup is about: an option, a detail setting, the scale or the tutorial reset.
    struct PopupTopic {
        enum class Kind { Option, Detail, UIScale, ResetTutorial } What = Kind::Option;
        int Value = 0;
        friend auto operator<=>(const PopupTopic&, const PopupTopic&) = default;
    };
    struct SlidePopupEntry {
        UIImage Title;
        std::vector<UIImage> Body;
        UIImage Detail;
    };
    struct RowLayout {
        CGPoint Origin;
        CGSize Size;
    };
    struct Rgb {
        std::uint8_t R, G, B;
    };

    double NowSeconds() const;
    UIImage MakeText(const std::string& text, const SimsBitmapFont& font, Rgb color) const;
    UIImage Bitmap(const std::string& path) const;
    void RefreshText();
    const UIImage& GetSubpageTitleImage(const std::string& title);
    const UIImage& GetPageIndicatorLabel(int currentOneBased, int total);
    const UIImage& GetUIScaleValueLabel(const std::string& text, bool hover);
    const UIImage& GetUIScaleHintLabel(const std::string& text);
    const UIImage& GetRecessedWell(int w, int h);
    std::string CurrentUIScaleHintText() const;
    void ClearSubpageItemHover();

    bool ShowsSubpageHeader() const;
    CGRect Rect(Button button, double top) const;
    struct UIScaleGeometry {
        CGRect Row, Minus, Value, Plus;
    };
    UIScaleGeometry UIScaleRects(double top) const;
    struct NavRects {
        CGRect Left, Label, Right;
    };
    NavRects SubpageNavRects(double top) const;
    bool IsBuiltinOptionVisibleOnCurrentSubpage(PlayOption option) const;
    struct Placement {
        double BoxX, LabelX, BoxY, LabelY, BoxSize;
    };
    Placement BuiltinOptionPlacement(PlayOption option) const;
    CGRect OptionRect(PlayOption option, double top) const;
    struct ColumnPlacement {
        double Box, Label, Y;
    };
    ColumnPlacement PlayColumnClassic(PlayOption option) const;
    std::optional<PlayOption> OptionRowAt(CGPoint point, CGSize canvas) const;
    CGRect RadioRect(DetailSetting setting, int level, double top) const;
    CGRect DetailRowRect(DetailSetting setting, double top) const;
    std::vector<UIPart> SlidePopupParts(CGSize canvas);
    void AppendArrowButton(std::vector<UIPart>& target, bool right, const CGRect& rect, bool hovered,
                           bool enabled = true) const;
    const UIImage& Label(const std::map<PlayOption, UIImage>& images, PlayOption option) const;

    static constexpr double GraphicsDetailStartY = 39.0;
    static constexpr double GraphicsDetailPitchY = 25.0;
    static constexpr double GraphicsLeftStartY = 25.0;
    static constexpr double GraphicsLeftPitchY = 24.0;
    static constexpr int BuiltinGraphicsSubpageCount = 3;
    static constexpr int BuiltinPlaySubpageCount = 1;

    RowLayout playRows_{{275, 9}, {200, 20}};
    RowLayout detailLabels_{{480, 30}, {200, 26}};
    CGSize radioSize_{80, 20};
    RowLayout radioRows_{{485, 30}, {200, 26}};

    const GameContent& content_;
    const OriginalUIStrings& strings_;
    SimsBitmapFont tooltipFont_, labelFont_, levelFont_, popupTitleFont_, popupBodyFont_;
    UIImage radio_, checkbox_, arrowLeft14_, arrowRight14_, arrowLeft16_, arrowRight16_;
    UIImage popupTiles_, toothpickHoriz_, toothpickVert_, universal_, patch_;
    std::map<std::pair<int, int>, UIImage> recessedWells_;
    std::map<PopupTopic, SlidePopupEntry> slidePopups_;
    std::optional<PopupTopic> activePopupTopic_;
    std::optional<double> popupOpenedAt_;
    std::optional<std::pair<std::string, UIImage>> tooltipImage_;
    std::optional<std::string> tooltipText_;
    CGPoint tooltipAnchor_{0, 0};
    std::optional<double> tooltipStartedAt_;
    bool tooltipQuickTips_ = true;
    std::optional<Button> suppressedTooltipButton_;
    std::map<DetailSetting, UIImage> detailTitles_, detailHoverTitles_;
    std::map<DetailSetting, std::string> detailAbout_;
    std::vector<UIImage> levelLabels_;
    std::map<PlayOption, UIImage> playLabels_, playHoverLabels_;
    std::map<PlayOption, std::string> playAbout_;
    std::string resetTutorialAbout_;
    std::map<Button, UIImage> buttons_;
    std::map<Button, CGPoint> positions_;
    std::map<std::string, UIImage> subpageTitleImages_, pageIndicatorLabels_, uiScaleValueLabels_,
        uiScaleValueHoverLabels_, uiScaleHintLabels_;
    UIImage uiScaleTitle_, uiScaleHoverTitle_;
    std::string uiScaleAbout_;

    PlayOptionsState playOptions_;
    std::optional<int> hoveredUIScaleStep_;
    bool hoveredUIScaleRow_ = false;
    bool lotSaveDisabled_ = false;
    std::optional<double> pageTransitionStarted_;
    double pageFadeInDelay_ = 0;
    double pageTransitionDuration_ = 0.333;
    std::optional<std::vector<UIPart>> transitionFromParts_;
    std::vector<UIPart> lastPageContent_;
    std::map<Button, std::string> labels_;
    Page currentPage_ = Page::None;
    int graphicsSubpage_ = 0, playSubpage_ = 0;
    int hoveredSubpageArrow_ = 0;
    std::optional<Button> hovered_;
    std::optional<DetailSetting> hoveredDetail_;
    std::optional<std::pair<DetailSetting, int>> hoveredRadio_;
    std::optional<PlayOption> hoveredOption_;
};

}  // namespace SimsSDL
