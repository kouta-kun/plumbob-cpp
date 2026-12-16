#pragma once

// OriginalUiLayouts.cs: metrics and hit tests of the original interface. Where the C# measures or wraps text,
// the caller passes the result or a function.
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Base/Json.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

namespace SimsSDL {

namespace OriginalUIScalingLayout {

struct PanelBackLayout {
    static constexpr double PanelOriginX = 220;
    // Right corner bevel taper width in the 804px control panel background bitmap (columns 794..803).
    static constexpr double RightBevelCapWidth = 10;

    double RightEdge = 0, LeftBodyWidth = 0, StretchBodyWidth = 0, RightCapX = 0, RightCapWidth = 0;
    int StretchSampleColumn = 0, RightCapStartColumn = 0;
    friend bool operator==(const PanelBackLayout&, const PanelBackLayout&) = default;
};

inline constexpr float DefaultUIScaleBoost = 1.15f;

float AutomaticUIScale(int width, int height, float pixelDensity);
double FullscreenOverlayScale(CGSize canvas, float uiScale = 1.0f);
double LivePopupOriginX(double anchorMidX, double canvasWidth, double popupWidth = 559, double minX = 220,
                        double rightMargin = 8);
PanelBackLayout GetPanelBackLayout(double canvasWidth, bool expandsToCanvas, double compactRightEdge = 800,
                                   int bitmapWidth = 804);
double CatalogPopupOriginX(double canvasWidth, double popupWidth = 559, double catalogLeft = 220,
                           std::optional<double> anchorMidX = std::nullopt, double rightMargin = 8);

}  // namespace OriginalUIScalingLayout

namespace OriginalTutorialHighlight {

int Frame(double elapsed);
std::optional<CGRect> Rect(CGRect button, int textureWidth, int textureHeight);

}  // namespace OriginalTutorialHighlight

struct OriginalSpeedControl {
    std::string_view Asset;
    CGPoint Position;
    CGSize Size;
    int Columns = 0, Rows = 0, Speed = 0;

    static constexpr double PanelHeight = 183;
    static const std::array<OriginalSpeedControl, 4> All;

    static std::optional<int> Hit(CGPoint point, CGSize canvas, double scale);
    int TooltipIndex() const;
    int ImageId() const;
    static std::optional<int> SelectedImageId(int speed);
};

struct OriginalUniversalControl {
    enum class Action {
        Live, Buy, Build, Options, Help, ZoomIn, ZoomOut, WallsUp, WallsCutaway, WallsDown, Story1, Story2, Roofs,
        CameraLeft, CameraRight,
    };

    Action Kind = Action::Live;
    std::string_view Asset, Label;
    CGPoint Position;
    CGSize Size;

    bool Enabled() const { return true; }
    int TooltipIndex() const;
    int ImageId() const;

    static const std::array<OriginalUniversalControl, 15> All;

    CGRect Rect(CGSize canvas) const;
    CGRect Rect(CGSize canvas, std::optional<CGSize> helpButtonSize) const;
    // Points into All.
    static const OriginalUniversalControl* Hit(CGPoint point, CGSize canvas, double scale,
                                               std::optional<CGSize> helpButtonSize = std::nullopt);
};

namespace OriginalBuyLayout {

inline constexpr std::array<std::string_view, 8> Categories{"Seating", "Surfaces", "Decorative", "Electronics",
                                                            "Appliances", "Plumbing", "Lighting", "Misc"};
inline constexpr std::array<std::string_view, 8> RoomNames{"Living", "Dining", "Bedroom", "Study",
                                                           "Kitchen", "Bathroom", "Outside", "Misc"};
inline constexpr std::array<std::string_view, 8> FunctionSubsortNames{"One", "Two", "Three", "Four",
                                                                      "Pets", "Magic", "Other", "All"};
inline constexpr std::array<int, 8> FunctionSubsortMaskByButton{0x01, 0x02, 0x04, 0x08, 0x20, 0x40, 0x90, 0xff};
inline constexpr std::array<CGPoint, 8> RoomPositions{{
    {242, 57}, {281, 53}, {323, 57}, {361, 54}, {239, 103}, {284, 109}, {322, 105}, {364, 114},
}};
inline constexpr std::array<std::string_view, 8> RoomSubSortNames = Categories;
inline constexpr std::array<CGPoint, 8> RoomSubSortPositions{{
    {251, 60}, {289, 60}, {327, 60}, {365, 60}, {251, 108}, {289, 108}, {327, 108}, {365, 108},
}};
inline constexpr CGPoint RoomBackPosition{218, 87};
inline constexpr std::array<CGPoint, 8> FunctionSubsortPositions = RoomSubSortPositions;
inline constexpr std::array<CGPoint, 8> Positions{{
    {242, 58}, {279, 66}, {322, 58}, {369, 57}, {241, 111}, {285, 109}, {322, 105}, {364, 114},
}};
// OBJD category bit indices (log2 of each category flag) for each function button.
inline constexpr std::array<int, 8> EngineCategories{0, 1, 5, 3, 2, 4, 7, 6};

inline constexpr double PluginCategoryColumnWidth = 42.0;
inline constexpr double PluginCategoryIconWidth = 34.0;
inline constexpr double PluginCategoryIconHeight = 32.0;

int ExtraPluginColumns(int pluginViewCount);
double ExtraLeftWidth(int pluginViewCount);
CGPoint PluginCategoryPosition(int index);
int Columns(CGSize canvas, int pluginViewCount = 0);
int Capacity(CGSize canvas, int pluginViewCount = 0);
CGRect Thumbnail(int index, CGSize canvas, int pluginViewCount = 0);
CGRect Arrow(bool forward, CGSize size, CGSize canvas, int pluginViewCount = 0);

}  // namespace OriginalBuyLayout

namespace OriginalBuildLayout {

inline constexpr std::array<std::string_view, 12> Assets{"Terrain", "Water", "Wall", "Wallpaper", "Stairs",
                                                         "Fireplace", "Tree", "Floor", "Door", "Window",
                                                         "Roof", "Hand"};
inline constexpr std::array<CGPoint, 12> Positions{{
    {278, 4}, {325, 6}, {364, 4}, {408, 3}, {450, 4}, {502, 8},
    {279, 57}, {317, 64}, {367, 55}, {409, 55}, {449, 55}, {502, 55},
}};
inline constexpr CGPoint FoundationPosition{542, 30};
inline constexpr std::array<CGPoint, 2> HistoryPositions{{{231, 15}, {231, 53}}};
inline constexpr double ThumbnailInner = 37;

int HistoryFrameIndex(bool enabled);
int Columns(CGSize canvas);
int Capacity(CGSize canvas);
CGRect HistoryControl(int index, CGSize canvas, CGSize imageSize);
CGRect Arrow(bool forward, CGSize size, CGSize canvas);
CGRect Thumbnail(int index, CGSize canvas);

}  // namespace OriginalBuildLayout

enum class OriginalBuildObjectTool { Door, Window, Stairs, Plants, Fireplace, Hand };

namespace OriginalBuildObjectToolExtensions {

inline constexpr std::array<OriginalBuildObjectTool, 6> AllCases{
    OriginalBuildObjectTool::Door, OriginalBuildObjectTool::Window, OriginalBuildObjectTool::Stairs,
    OriginalBuildObjectTool::Plants, OriginalBuildObjectTool::Fireplace, OriginalBuildObjectTool::Hand};

std::optional<int> Category(OriginalBuildObjectTool tool);
int ButtonIndex(OriginalBuildObjectTool tool);
std::string_view Label(OriginalBuildObjectTool tool);
std::optional<OriginalBuildObjectTool> CatalogTool(int category);

}  // namespace OriginalBuildObjectToolExtensions

namespace OriginalHouseholdCreationLayout {

// In the C# dictionary's order.
extern const std::array<std::pair<std::string_view, CGRect>, 22> Frames;
// Null when there is no such frame.
const CGRect* Frame(std::string_view name);

}  // namespace OriginalHouseholdCreationLayout

namespace OriginalFamilyPickerLayout {

inline constexpr CGPoint RowOrigin{41, 76};
inline constexpr CGSize RowSize{690, 68};
inline constexpr double RowPitch = 68;
inline constexpr int RowsPerPage = 6;
inline constexpr CGRect ScrollbarRect{763, 76, 25, 408};
inline constexpr double ScrollArrowHeight = 30;
inline constexpr double ScrollThumbHeight = 30;
inline constexpr CGRect AddRect{322, 530, 92, 62};
inline constexpr CGRect DeleteRect{414, 530, 92, 62};
inline constexpr CGRect MoveInRect{506, 530, 164, 62};

CGRect MemberFrameRect(CGPoint rowOrigin, int index);
CGRect MemberPortraitRect(CGRect frame, std::optional<CGSize> portraitSize = std::nullopt);
CGRect CancelButtonRect(int textWidth);

}  // namespace OriginalFamilyPickerLayout

namespace OriginalCreditsLayout {

inline constexpr std::string_view DefaultMusic = "bkground_credits";
inline constexpr std::string_view MagicTownMusic = "music_magictown_credits";

std::string_view Music(int neighborhoodMode);
std::vector<std::uint16_t> Blocks(const std::vector<std::string>& installedFolders);
std::vector<std::string> TokenizeEntry(std::string_view entry);

}  // namespace OriginalCreditsLayout

namespace OriginalPictureInPictureLayout {

CGSize Size(int sizeIndex);
CGRect WindowRect(CGSize canvas, CGSize size, bool panelMinimized, bool expandedPanel);
CGRect CloseBoxRect(CGRect windowRect, std::optional<CGSize> buttonSize = std::nullopt);

}  // namespace OriginalPictureInPictureLayout

// An entry of the server's "menu" result.
struct SimInteraction {
    std::optional<std::string> Name;
    std::uint8_t Interaction = 0;
    std::int16_t Param0 = 0;
    bool Global = false;
    std::optional<int> ObjectId;
    std::optional<std::string> Plugin, Entry;

    static SimInteraction FromJson(const Base::Json& json);
    // JsonSerializer.Deserialize<List<SimInteraction>>.
    static std::vector<SimInteraction> ListFromJson(const Base::Json& json);
    // An object for SimulationBridge::Send.
    Base::Json InteractParameters(int objectId) const;
};

struct OriginalPieNode {
    std::string Label;
    std::optional<SimInteraction> Action;
    std::vector<OriginalPieNode> Children;

    static std::vector<OriginalPieNode> Build(const std::vector<SimInteraction>& entries);
};

class OriginalPieLayout {
public:
    OriginalPieLayout(CGPoint anchor, const std::vector<CGSize>& sizes, CGSize viewport,
                      std::optional<CGSize> centerSize = std::nullopt, bool submenu = false);
    CGPoint Center() const { return center_; }
    const std::vector<CGRect>& Rectangles() const { return rectangles_; }
    static int Direction(CGRect rect, CGPoint center);
    std::optional<int> Hit(CGPoint point) const;

private:
    CGPoint center_;
    std::vector<CGRect> rectangles_;
};

enum class OriginalTravelLoadScreen {
    DowntownTaxi = 0,
    VacationSuv = 1,
    VacationCruiseShip = 2,
    OldTownTrolley = 3,
    StudioTownLimo = 4,
    StudioTownFanBus = 5,
    MagicTownBalloon = 6,
    MagicTownHole = 7,
};

namespace OriginalTravelLoadScreenExtensions {

bool PrefersHighRes(double logicalWidth);
std::vector<std::string> ResourcePaths(OriginalTravelLoadScreen screen, bool highRes);
std::optional<OriginalTravelLoadScreen> Select(std::optional<int> sourceHouse, int destination,
                                               std::optional<int> sourceStateClass = std::nullopt,
                                               std::optional<int> destinationStateClass = std::nullopt,
                                               int travellerFameScore = 0, int travellerJobType = 0,
                                               int lotTransitInfo = 0, bool isReturnHome = false);

}  // namespace OriginalTravelLoadScreenExtensions

class NeighborhoodRolloverLayout {
public:
    static constexpr int Inset = 25;
    static constexpr int Head = 25;

    struct Rect {
        int X = 0, Y = 0, Width = 0, Height = 0;
        friend bool operator==(const Rect&, const Rect&) = default;
    };

    using Measure = std::function<int(std::string_view text)>;
    using Wrap = std::function<std::vector<std::string>(std::string_view paragraph, int width)>;

    NeighborhoodRolloverLayout(std::string_view text, int lineHeight, const Measure& measure, const Wrap& wrap)
        : NeighborhoodRolloverLayout(text, lineHeight, 0, measure, wrap) {}
    NeighborhoodRolloverLayout(std::string_view text, int lineHeight, int memberCount, const Measure& measure,
                               const Wrap& wrap);

    const std::vector<std::string>& Lines() const { return lines_; }
    int Width() const { return width_; }
    int Height() const { return height_; }
    const std::vector<Rect>& Heads() const { return heads_; }
    static int HeadsHeight(int members, int textWidth);
    friend bool operator==(const NeighborhoodRolloverLayout&, const NeighborhoodRolloverLayout&) = default;

private:
    std::vector<std::string> lines_;
    int width_ = 0, height_ = 0;
    std::vector<Rect> heads_;
};

}  // namespace SimsSDL
