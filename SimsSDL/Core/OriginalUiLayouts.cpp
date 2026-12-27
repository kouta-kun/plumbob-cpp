// OriginalUiLayouts.cs
#include "Base/FloatClass.hpp"
#include "SimsSDL/Core/OriginalUiLayouts.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "Base/Text.hpp"

namespace SimsSDL {
namespace OriginalUIScalingLayout {

float AutomaticUIScale(int width, int height, float pixelDensity) {
    if (width <= 0 || height <= 0) return std::max(1.0f, pixelDensity) * DefaultUIScaleBoost;
    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    const float fit800x600 = std::min(w / 800.0f, h / 600.0f);
    float targetScale = std::max(1.0f, pixelDensity) * DefaultUIScaleBoost;
    if (fit800x600 >= 1.80f) {
        // MathF.Round(x, 2)
        const float rounded = std::nearbyint(fit800x600 * 0.72f * 100.0f) / 100.0f;
        targetScale = std::max(targetScale, rounded);
    }
    return std::max(0.25f, std::min(targetScale, fit800x600));
}

double FullscreenOverlayScale(CGSize canvas, float uiScale) {
    if (canvas.Width <= 0 || canvas.Height <= 0) return std::max(0.25, static_cast<double>(uiScale));
    const double fit = std::min(canvas.Width / 800.0, canvas.Height / 600.0);
    const double capped = uiScale > 0.0f ? std::min(fit, std::max(0.25, uiScale * 1.15)) : fit;
    return std::max(0.25, capped);
}

double LivePopupOriginX(double anchorMidX, double canvasWidth, double popupWidth, double minX, double rightMargin) {
    const double maxOrigin = std::max(8.0, canvasWidth - popupWidth - rightMargin);
    const double effectiveMin = std::min(minX, maxOrigin);
    const double desired = std::floor(anchorMidX - popupWidth / 2.0);
    return std::min(std::max(effectiveMin, desired), maxOrigin);
}

PanelBackLayout GetPanelBackLayout(double canvasWidth, bool expandsToCanvas, double compactRightEdge,
                                   int bitmapWidth) {
    constexpr double originX = PanelBackLayout::PanelOriginX;
    constexpr double capWidth = PanelBackLayout::RightBevelCapWidth;
    const int bmpWidth = std::max(static_cast<int>(capWidth) + 2, bitmapWidth);
    const double maxBodyCols = bmpWidth - capWidth;
    const double targetRight = expandsToCanvas ? canvasWidth : std::min(canvasWidth, compactRightEdge);
    const double clampedRight = std::max(originX + capWidth, targetRight);
    const double totalWidth = clampedRight - originX;
    const double desiredBodyWidth = std::max(0.0, totalWidth - capWidth);
    const double leftBodyWidth = std::min(maxBodyCols, desiredBodyWidth);
    const double stretchBodyWidth = std::max(0.0, desiredBodyWidth - maxBodyCols);
    const double rightCapX = originX + leftBodyWidth + stretchBodyWidth;
    return {rightCapX + capWidth,
            leftBodyWidth,
            stretchBodyWidth,
            rightCapX,
            capWidth,
            std::max(0, static_cast<int>(maxBodyCols) - 1),
            static_cast<int>(maxBodyCols)};
}

double CatalogPopupOriginX(double canvasWidth, double popupWidth, double catalogLeft,
                           std::optional<double> anchorMidX, double rightMargin) {
    if (anchorMidX) return LivePopupOriginX(*anchorMidX, canvasWidth, popupWidth, catalogLeft, rightMargin);
    const double catalogWidth = std::max(popupWidth, canvasWidth - catalogLeft);
    const double centered = catalogLeft + std::floor((catalogWidth - popupWidth) / 2.0);
    return std::min(std::max(8.0, centered), std::max(8.0, canvasWidth - popupWidth));
}

}  // namespace OriginalUIScalingLayout

namespace OriginalTutorialHighlight {

int Frame(double elapsed) {
    static constexpr int frames[] = {0, 1, 2, 1};
    const int ticks = std::max(0, static_cast<int>(elapsed * 1000.0) / 167);
    return frames[ticks % 4];
}

std::optional<CGRect> Rect(CGRect button, int textureWidth, int textureHeight) {
    const int width = textureWidth / 3;
    if (width <= 0 || textureHeight <= 0) return std::nullopt;
    return CGRect{button.MinX() + (static_cast<int>(button.Width) - width) / 2,
                  button.MinY() - (textureHeight + 3), static_cast<double>(width),
                  static_cast<double>(textureHeight)};
}

}  // namespace OriginalTutorialHighlight

const std::array<OriginalSpeedControl, 4> OriginalSpeedControl::All{{
    {"UIGraphics/cpanel/Buttons/pause.bmp", {85, 135}, {15, 15}, 4, 2, 0},
    {"UIGraphics/cpanel/Buttons/Speed1.bmp", {105, 135}, {11, 15}, 4, 1, 1},
    {"UIGraphics/cpanel/Buttons/Speed2.bmp", {120, 135}, {20, 15}, 4, 1, 3},
    {"UIGraphics/cpanel/Buttons/Speed3.bmp", {141, 135}, {32, 15}, 4, 1, 10},
}};

std::optional<int> OriginalSpeedControl::Hit(CGPoint point, CGSize canvas, double scale) {
    if (scale <= 0) return std::nullopt;
    const CGPoint local{point.X / scale, (point.Y - canvas.Height + PanelHeight * scale) / scale};
    for (const auto& control : All) {
        const CGRect rect{control.Position.X, control.Position.Y, control.Size.Width, control.Size.Height};
        if (rect.Contains(local)) return control.Speed;
    }
    return std::nullopt;
}

int OriginalSpeedControl::TooltipIndex() const {
    switch (Speed) {
        case 1: return 16;
        case 3: return 17;
        case 10: return 18;
        default: return 15;
    }
}

int OriginalSpeedControl::ImageId() const {
    switch (Speed) {
        case 1: return 4705;
        case 3: return 4706;
        case 10: return 4707;
        default: return 2026;
    }
}

std::optional<int> OriginalSpeedControl::SelectedImageId(int speed) {
    for (const auto& control : All)
        if (control.Speed == speed) return control.ImageId();
    return std::nullopt;
}

const std::array<OriginalUniversalControl, 15> OriginalUniversalControl::All{{
    {Action::Live, "People.bmp", "Live mode", {10, 6}, {50, 50}},
    {Action::Buy, "Objects.bmp", "Buy mode", {69, 20}, {45, 47}},
    {Action::Build, "Arch.bmp", "Build mode", {117, 45}, {39, 39}},
    {Action::Options, "Options.bmp", "Options", {193, 125}, {23, 23}},
    {Action::ZoomIn, "ZoomIn.bmp", "Zoom in", {26, 105}, {27, 27}},
    {Action::ZoomOut, "ZoomOut.bmp", "Zoom out", {26, 149}, {27, 27}},
    {Action::WallsUp, "NoCut.bmp", "Walls up", {56, 80}, {21, 21}},
    {Action::WallsCutaway, "Dynacut.bmp", "Wall cutaway", {80, 85}, {21, 21}},
    {Action::WallsDown, "NoWall.bmp", "Walls down", {103, 95}, {22, 15}},
    {Action::Roofs, "LevRoof.bmp", "Roof view", {32, 78}, {22, 19}},
    {Action::Story1, "Lev1.BMP", "Ground floor", {5, 92}, {21, 11}},
    {Action::Story2, "Lev2.BMP", "Second floor", {5, 77}, {22, 15}},
    {Action::CameraLeft, "RotLeft.bmp", "Rotate view counterclockwise", {43, 127}, {27, 27}},
    {Action::CameraRight, "RotRight.bmp", "Rotate view clockwise", {9, 127}, {27, 27}},
    {Action::Help, "HelpButton.BMP", "Help", {5, 164}, {24, 19}},
}};

int OriginalUniversalControl::TooltipIndex() const {
    switch (Kind) {
        case Action::Story1: return 0;
        case Action::Story2: return 1;
        case Action::Roofs: return 2;
        case Action::CameraLeft: return 3;
        case Action::CameraRight: return 4;
        case Action::ZoomIn: return 5;
        case Action::ZoomOut: return 6;
        case Action::WallsUp: return 7;
        case Action::WallsCutaway: return 8;
        case Action::WallsDown: return 9;
        case Action::Live: return 10;
        case Action::Buy: return 11;
        case Action::Build: return 12;
        case Action::Options: return 13;
        case Action::Help: return 23;
    }
    return 0;
}

int OriginalUniversalControl::ImageId() const {
    switch (Kind) {
        case Action::Live: return 2010;
        case Action::Buy: return 2008;
        case Action::Build: return 2003;
        case Action::Options: return 2009;
        case Action::Help: return 4993;
        case Action::ZoomIn: return 2013;
        case Action::ZoomOut: return 2014;
        case Action::WallsUp: return 2006;
        case Action::WallsCutaway: return 2004;
        case Action::WallsDown: return 2007;
        case Action::Story1: return 2023;
        case Action::Story2: return 2024;
        case Action::Roofs: return 2025;
        case Action::CameraLeft: return 2012;
        case Action::CameraRight: return 2011;
    }
    return 2010;
}

CGRect OriginalUniversalControl::Rect(CGSize canvas) const {
    return {Position.X, Position.Y + (canvas.Height - OriginalSpeedControl::PanelHeight), Size.Width, Size.Height};
}

CGRect OriginalUniversalControl::Rect(CGSize canvas, std::optional<CGSize> helpButtonSize) const {
    const CGSize size = Kind == Action::Help ? helpButtonSize.value_or(Size) : Size;
    return {Position.X, Position.Y + (canvas.Height - OriginalSpeedControl::PanelHeight), size.Width, size.Height};
}

const OriginalUniversalControl* OriginalUniversalControl::Hit(CGPoint point, CGSize canvas, double scale,
                                                              std::optional<CGSize> helpButtonSize) {
    if (!Base::IsFinite(scale) || scale <= 0) return nullptr;
    const CGPoint local{point.X / scale, point.Y / scale};
    const CGSize scaledCanvas{canvas.Width / scale, canvas.Height / scale};
    for (auto control = All.rbegin(); control != All.rend(); ++control)
        if (control->Rect(scaledCanvas, helpButtonSize).Contains(local)) return &*control;
    return nullptr;
}

namespace OriginalBuyLayout {

int ExtraPluginColumns(int pluginViewCount) {
    return pluginViewCount <= 0 ? 0 : (std::min(pluginViewCount, 6) + 1) / 2;
}

double ExtraLeftWidth(int pluginViewCount) {
    return ExtraPluginColumns(pluginViewCount) * PluginCategoryColumnWidth;
}

CGPoint PluginCategoryPosition(int index) {
    const int col = std::max(0, index) / 2;
    const int row = std::max(0, index) % 2;
    return {403.0 + col * PluginCategoryColumnWidth, row == 0 ? 58.0 : 109.0};
}

int Columns(CGSize canvas, int pluginViewCount) {
    if (!Base::IsFinite(canvas.Width)) return 1;
    const double reserved = 435.0 + ExtraLeftWidth(pluginViewCount);
    return std::max(1, static_cast<int>(std::min(32.0, std::max(0.0, canvas.Width - reserved) / 45.0)));
}

int Capacity(CGSize canvas, int pluginViewCount) { return Columns(canvas, pluginViewCount) * 2; }

namespace {

double GridStartX(CGSize canvas, int pluginViewCount, int& cols) {
    cols = Columns(canvas, pluginViewCount);
    const double extra = ExtraLeftWidth(pluginViewCount);
    const double baseStartX = 415.0 + extra;
    if (!Base::IsFinite(canvas.Width)) return baseStartX;
    const double reserved = 435.0 + extra;
    const double slack = std::max(0.0, canvas.Width - reserved - cols * 45.0);
    return baseStartX + std::floor(slack * 0.5);
}

}  // namespace

CGRect Thumbnail(int index, CGSize canvas, int pluginViewCount) {
    int cols = 0;
    const double startX = GridStartX(canvas, pluginViewCount, cols);
    return {startX + (index % cols) * 45, canvas.Height - 95 + (index / cols) * 45, 45, 45};
}

CGRect Arrow(bool forward, CGSize size, CGSize canvas, int pluginViewCount) {
    int cols = 0;
    const double startX = GridStartX(canvas, pluginViewCount, cols);
    const double zoneX = forward ? startX + cols * 45.0 : startX - 20.0;
    const double x = zoneX + (20.0 - size.Width) / 2.0;
    return {x, canvas.Height - 50 - size.Height / 2.0, size.Width, size.Height};
}

}  // namespace OriginalBuyLayout

namespace OriginalBuildLayout {

int HistoryFrameIndex(bool enabled) { return enabled ? 0 : 3; }

int Columns(CGSize canvas) {
    if (!Base::IsFinite(canvas.Width)) return 1;
    return std::max(1, std::min(32, static_cast<int>(std::max(0.0, canvas.Width - 617.0) / 45.0)));
}

int Capacity(CGSize canvas) { return Columns(canvas) * 2; }

CGRect HistoryControl(int index, CGSize canvas, CGSize imageSize) {
    if (index < 0 || index >= static_cast<int>(HistoryPositions.size()) || imageSize.Width <= 0 ||
        imageSize.Height <= 0)
        return {};
    const auto position = HistoryPositions[static_cast<std::size_t>(index)];
    return CGRect{position.X, position.Y, imageSize.Width / 4.0, imageSize.Height}.OffsetBy(0, canvas.Height - 100);
}

namespace {

double GridStartX(CGSize canvas, int& cols) {
    cols = Columns(canvas);
    if (!Base::IsFinite(canvas.Width)) return 597.0;
    const double slack = std::max(0.0, canvas.Width - 617.0 - cols * 45.0);
    return 597.0 + std::floor(slack * 0.5);
}

}  // namespace

CGRect Arrow(bool forward, CGSize size, CGSize canvas) {
    int cols = 0;
    const double startX = GridStartX(canvas, cols);
    const double zoneX = forward ? startX + cols * 45.0 : startX - 20.0;
    const double x = zoneX + (20.0 - size.Width) / 2.0;
    return {x, canvas.Height - 50 - size.Height / 2.0, size.Width, size.Height};
}

CGRect Thumbnail(int index, CGSize canvas) {
    int cols = 0;
    const double startX = GridStartX(canvas, cols);
    return {startX + (index % cols) * 45,
            static_cast<double>(static_cast<int>(canvas.Height) - 95 + (index / cols) * 45), 45, 45};
}

}  // namespace OriginalBuildLayout

namespace OriginalBuildObjectToolExtensions {

std::optional<int> Category(OriginalBuildObjectTool tool) {
    switch (tool) {
        case OriginalBuildObjectTool::Door: return 8;
        case OriginalBuildObjectTool::Window: return 9;
        case OriginalBuildObjectTool::Stairs: return 10;
        case OriginalBuildObjectTool::Plants: return 11;
        case OriginalBuildObjectTool::Fireplace: return 12;
        case OriginalBuildObjectTool::Hand: break;
    }
    return std::nullopt;
}

int ButtonIndex(OriginalBuildObjectTool tool) {
    switch (tool) {
        case OriginalBuildObjectTool::Door: return 8;
        case OriginalBuildObjectTool::Window: return 9;
        case OriginalBuildObjectTool::Stairs: return 4;
        case OriginalBuildObjectTool::Plants: return 6;
        case OriginalBuildObjectTool::Fireplace: return 5;
        case OriginalBuildObjectTool::Hand: break;
    }
    return 11;
}

std::string_view Label(OriginalBuildObjectTool tool) {
    switch (tool) {
        case OriginalBuildObjectTool::Door: return "Doors";
        case OriginalBuildObjectTool::Window: return "Windows";
        case OriginalBuildObjectTool::Stairs: return "Stairs";
        case OriginalBuildObjectTool::Plants: return "Trees and plants";
        case OriginalBuildObjectTool::Fireplace: return "Fireplaces";
        case OriginalBuildObjectTool::Hand: break;
    }
    return "Move objects";
}

std::optional<OriginalBuildObjectTool> CatalogTool(int category) {
    for (const auto tool : AllCases)
        if (Category(tool) == category) return tool;
    return std::nullopt;
}

}  // namespace OriginalBuildObjectToolExtensions

namespace OriginalHouseholdCreationLayout {

const std::array<std::pair<std::string_view, CGRect>, 22> Frames{{
    {"name", {260, 44, 282, 40}},
    {"add", {593, 103, 139, 103}},
    {"delete", {594, 208, 149, 99}},
    {"edit", {594, 311, 137, 99}},
    {"familyDone", {100, 529, 200, 62}},
    {"familyCancel", {500, 529, 200, 62}},
    {"child", {404, 112, 92, 90}},
    {"adult", {500, 102, 57, 100}},
    {"light", {396, 202, 55, 71}},
    {"medium", {452, 202, 46, 71}},
    {"dark", {499, 202, 57, 71}},
    {"male", {400, 275, 98, 111}},
    {"female", {498, 270, 57, 121}},
    {"previousHead", {598, 159, 18, 34}},
    {"nextHead", {714, 159, 18, 34}},
    {"previousBody", {582, 290, 18, 34}},
    {"nextBody", {730, 290, 18, 34}},
    {"personality", {80, 124, 225, 160}},
    {"zodiac", {126, 284, 132, 32}},
    {"biography", {24, 424, 752, 96}},
    {"simDone", {100, 529, 200, 62}},
    {"simCancel", {500, 529, 200, 62}},
}};

const CGRect* Frame(std::string_view name) {
    for (const auto& [key, rect] : Frames)
        if (key == name) return &rect;
    return nullptr;
}

}  // namespace OriginalHouseholdCreationLayout

namespace OriginalFamilyPickerLayout {

CGRect MemberFrameRect(CGPoint rowOrigin, int index) {
    return {rowOrigin.X + 110 + index * 48, rowOrigin.Y + 20, 45, 45};
}

CGRect MemberPortraitRect(CGRect frame, std::optional<CGSize> portraitSize) {
    const CGSize size = portraitSize.value_or(CGSize{25, 25});
    return {frame.MinX() + std::floor((frame.Width - size.Width) / 2.0),
            frame.MinY() + std::floor((frame.Height - size.Height) / 2.0), size.Width, size.Height};
}

CGRect CancelButtonRect(int textWidth) {
    const double width = std::max(91.0, static_cast<double>(textWidth + 70));
    return {std::floor(200 - width / 2.0), 529, width, 62};
}

}  // namespace OriginalFamilyPickerLayout

namespace OriginalCreditsLayout {

std::string_view Music(int neighborhoodMode) { return neighborhoodMode == 7 ? MagicTownMusic : DefaultMusic; }

std::vector<std::uint16_t> Blocks(const std::vector<std::string>& installedFolders) {
    const auto has = [&](std::string_view name) {
        return std::any_of(installedFolders.begin(), installedFolders.end(), [&](const std::string& folder) {
            return Base::EqualsOrdinalIgnoreCase(folder, name);
        });
    };
    std::vector<std::uint16_t> ids;
    if (has("ExpansionPack7")) ids.push_back(171);
    if (has("ExpansionPack6")) ids.push_back(170);
    if (has("ExpansionPack5")) ids.push_back(169);
    if (has("ExpansionPack4")) ids.push_back(167);
    if (has("ExpansionPack3")) ids.push_back(166);
    if (has("ExpansionPack2")) ids.push_back(165);
    if (has("Deluxe") || has("ExpansionPackGOLD")) {
        ids.push_back(168);
    } else {
        if (has("ExpansionPack") || has("ExpansionPack1")) ids.push_back(164);
        ids.push_back(163);
    }
    return ids;
}

std::vector<std::string> TokenizeEntry(std::string_view entry) {
    // CR and LF are one byte each in UTF-8, so bytes do what the C#'s runes do.
    std::vector<std::string> result;
    if (entry.empty()) return result;
    const auto isBreak = [&](std::size_t at) { return entry[at] == '\r' || entry[at] == '\n'; };

    std::size_t index = 0;
    while (index < entry.size()) {
        std::size_t end = index;
        while (end < entry.size() && !isBreak(end)) end++;

        const std::string token(entry.substr(index, end - index));
        result.push_back(token);
        if (!token.empty()) index = end;

        do {
            index++;
            if (index >= entry.size()) break;
        } while (isBreak(index));
    }

    if (entry.ends_with("\r\n")) result.emplace_back();
    return result;
}

}  // namespace OriginalCreditsLayout

namespace OriginalPictureInPictureLayout {

CGSize Size(int sizeIndex) {
    if (sizeIndex <= 0) return {100, 100};
    if (sizeIndex == 1) return {200, 200};
    return {300, 300};
}

CGRect WindowRect(CGSize canvas, CGSize size, bool panelMinimized, bool expandedPanel) {
    const double bottomOffset = panelMinimized ? 5 : expandedPanel ? 155 : 105;
    return {canvas.Width - size.Width - 5, canvas.Height - size.Height - bottomOffset, size.Width, size.Height};
}

CGRect CloseBoxRect(CGRect windowRect, std::optional<CGSize> buttonSize) {
    const CGSize size = buttonSize.value_or(CGSize{12, 11});
    return {windowRect.MaxX() - size.Width - 4, windowRect.MinY() + 4, size.Width, size.Height};
}

}  // namespace OriginalPictureInPictureLayout

namespace {

[[noreturn]] void BadInteraction(std::string_view name) {
    throw Base::JsonException("Invalid interaction JSON: " + std::string(name));
}

const Base::Json& Member(const Base::Json& json, std::string_view name) {
    const auto* member = json.Find(name);
    if (member == nullptr) BadInteraction(name);
    return *member;
}

std::optional<std::string> OptionalText(const Base::Json& json, std::string_view name) {
    const auto* member = json.Find(name);
    if (member == nullptr || member->IsNull()) return std::nullopt;
    if (!member->IsString()) BadInteraction(name);
    return member->GetString();
}

CGRect RectUnion(CGRect a, CGRect b) {
    const double minX = std::min(a.MinX(), b.MinX());
    const double minY = std::min(a.MinY(), b.MinY());
    const double maxX = std::max(a.MaxX(), b.MaxX());
    const double maxY = std::max(a.MaxY(), b.MaxY());
    return {minX, minY, maxX - minX, maxY - minY};
}

void Insert(const std::vector<std::string>& labels, std::size_t at, const SimInteraction& action,
            std::vector<OriginalPieNode>& nodes) {
    const std::string& label = labels[at];
    if (at + 1 == labels.size()) {
        nodes.push_back({label, action, {}});
        return;
    }
    auto existing = std::find_if(nodes.begin(), nodes.end(), [&](const OriginalPieNode& node) {
        return node.Label == label && !node.Action;
    });
    if (existing == nodes.end()) {
        nodes.push_back({label, std::nullopt, {}});
        existing = nodes.end() - 1;
    }
    Insert(labels, at + 1, action, existing->Children);
}

}  // namespace

SimInteraction SimInteraction::FromJson(const Base::Json& json) {
    if (!json.IsObject()) BadInteraction("entry");
    SimInteraction result;
    result.Name = OptionalText(json, "name");
    const auto interaction = Member(json, "interaction").TryByte();
    if (!interaction) BadInteraction("interaction");
    result.Interaction = *interaction;
    const auto param0 = Member(json, "param0").TryInt16();
    if (!param0) BadInteraction("param0");
    result.Param0 = *param0;
    const auto& global = Member(json, "global");
    if (!global.IsBool()) BadInteraction("global");
    result.Global = global.GetBoolean();
    if (const auto* objectId = json.Find("objectID"); objectId != nullptr && !objectId->IsNull()) {
        result.ObjectId = objectId->TryInt32();
        if (!result.ObjectId) BadInteraction("objectID");
    }
    result.Plugin = OptionalText(json, "plugin");
    result.Entry = OptionalText(json, "entry");
    return result;
}

std::vector<SimInteraction> SimInteraction::ListFromJson(const Base::Json& json) {
    if (!json.IsArray()) BadInteraction("list");
    std::vector<SimInteraction> result;
    for (const auto& item : json.Items()) result.push_back(FromJson(item));
    return result;
}

Base::Json SimInteraction::InteractParameters(int objectId) const {
    auto parameters = Base::Json::Object({{"objectID", ObjectId.value_or(objectId)},
                                          {"interaction", static_cast<int>(Interaction)},
                                          {"param0", static_cast<int>(Param0)},
                                          {"global", Global}});
    if (Plugin && Entry) {
        parameters.Set("plugin", *Plugin);
        parameters.Set("entry", *Entry);
    }
    return parameters;
}

std::vector<OriginalPieNode> OriginalPieNode::Build(const std::vector<SimInteraction>& entries) {
    if (entries.size() > 512) throw ContentError("Interaction menu exceeds size limit");

    std::vector<OriginalPieNode> roots;
    for (const auto& entry : entries) {
        if (!entry.Name || entry.Name->empty()) continue;
        const std::string& name = *entry.Name;
        std::vector<std::string> labels;
        for (std::size_t start = 0;;) {
            const auto slash = name.find('/', start);
            labels.push_back(name.substr(start, slash - start));
            if (slash == std::string::npos) break;
            start = slash + 1;
        }
        if (Base::Utf16Length(name) > 512 || labels.size() > 16) throw ContentError("Invalid interaction menu label");

        for (const auto& label : labels) {
            if (label.empty()) throw ContentError("Invalid interaction menu label");
            for (const char c : label)
                if (static_cast<unsigned char>(c) < 32) throw ContentError("Invalid interaction menu label");
        }

        Insert(labels, 0, entry, roots);
    }
    return roots;
}

OriginalPieLayout::OriginalPieLayout(CGPoint anchor, const std::vector<CGSize>& sizes, CGSize viewport,
                                     std::optional<CGSize> centerSize, bool submenu) {
    const int count = static_cast<int>(sizes.size());
    const int spokes = count <= 2 ? 2 : count <= 4 ? 4 : 8;
    constexpr double cardinal = 60;
    constexpr double diagonal = 30;
    std::vector<CGRect> rectangles;

    for (int index = 0; index < count; index++) {
        const CGSize size = sizes[static_cast<std::size_t>(index)];
        CGPoint position;
        if (index >= spokes) {
            const CGRect previous = rectangles[static_cast<std::size_t>(
                index == spokes ? 0 : index == spokes + 1 ? spokes / 2 : index - 2)];
            position = {-size.Width / 2.0, index % 2 == 0 ? previous.MinY() - size.Height : previous.MaxY()};
        } else {
            switch (index * 8 / spokes) {
                case 0: position = {-size.Width / 2.0, -cardinal - size.Height}; break;
                case 1: position = {diagonal, -diagonal - size.Height}; break;
                case 2: position = {cardinal, -size.Height / 2.0}; break;
                case 3: position = {diagonal, diagonal}; break;
                case 4: position = {-size.Width / 2.0, cardinal}; break;
                case 5: position = {-diagonal - size.Width, diagonal}; break;
                case 6: position = {-cardinal - size.Width, -size.Height / 2.0}; break;
                default: position = {-diagonal - size.Width, -diagonal - size.Height}; break;
            }
        }
        rectangles.push_back({position.X, position.Y, size.Width, size.Height});
    }

    CGRect bounds = submenu ? CGRect{-8, -8, 16, 16} : CGRect{-36, -40, 72, 80};
    if (centerSize && centerSize->Width > 0 && centerSize->Height > 0)
        bounds = RectUnion(bounds, {-centerSize->Width / 2.0, -centerSize->Height / 2.0, centerSize->Width,
                                    centerSize->Height});
    for (const auto& r : rectangles) bounds = RectUnion(bounds, r);
    bounds = bounds.InsetBy(-4, -4);

    const auto clamped = [](double requested, double minimum, double maximum) {
        return maximum >= minimum ? std::min(maximum, std::max(minimum, requested)) : (minimum + maximum) / 2.0;
    };
    center_ = {clamped(anchor.X, -bounds.MinX(), viewport.Width - bounds.MaxX()),
               clamped(anchor.Y, -bounds.MinY(), viewport.Height - bounds.MaxY())};

    for (const auto& r : rectangles) rectangles_.push_back(r.OffsetBy(center_.X, center_.Y));
}

int OriginalPieLayout::Direction(CGRect rect, CGPoint center) {
    const double turn = std::atan2(rect.MidX() - center.X, center.Y - rect.MidY()) / (2.0 * std::numbers::pi);
    return static_cast<int>(std::floor((turn < 0 ? turn + 1 : turn) * 8.0 + 0.5)) % 8;
}

std::optional<int> OriginalPieLayout::Hit(CGPoint point) const {
    const int count = static_cast<int>(rectangles_.size());
    for (int i = 0; i < count; i++)
        if (rectangles_[static_cast<std::size_t>(i)].Contains(point)) return i;

    const double x = point.X - center_.X;
    const double y = point.Y - center_.Y;
    const double radius = std::hypot(x, y);
    if (!(radius > 35 && radius <= 150 && count > 0)) return std::nullopt;

    const int spokes = count <= 2 ? 2 : count <= 4 ? 4 : 8;
    const double turn = std::atan2(x, -y) / (2.0 * std::numbers::pi);
    const int index = static_cast<int>(std::floor((turn < 0 ? turn + 1 : turn) * spokes + 0.5)) % spokes;
    if (index < count) return index;
    return std::nullopt;
}

namespace OriginalTravelLoadScreenExtensions {

bool PrefersHighRes(double logicalWidth) { return logicalWidth > 800; }

std::vector<std::string> ResourcePaths(OriginalTravelLoadScreen screen, bool highRes) {
    const std::string suffix = highRes ? "1024x768.bmp" : "800x600.bmp";
    switch (screen) {
        case OriginalTravelLoadScreen::DowntownTaxi:
            return {"UIGraphics/Downtown/Taxi_loadscreen_" + suffix};
        case OriginalTravelLoadScreen::VacationSuv:
            return {"UIGraphics/VIsland/vacation_loadscreen_" + suffix};
        case OriginalTravelLoadScreen::VacationCruiseShip:
            return {"UIGraphics/VIsland/vacation_loadscreen2_" + suffix,
                    "UIGraphics/VIsland/vacation_loadscreen_" + suffix};
        case OriginalTravelLoadScreen::OldTownTrolley:
            return {"UIGraphics/Community/Bus_loadscreen_" + suffix, "UIGraphics/Nbhd/Bus_loadscreen_" + suffix};
        case OriginalTravelLoadScreen::StudioTownLimo:
            return {"UIGraphics/Studiotown/Studiotown_loadscreen_" + suffix};
        case OriginalTravelLoadScreen::StudioTownFanBus:
            return {"UIGraphics/Studiotown/Studiotown_loadscreen_fan_" + suffix,
                    "UIGraphics/Studiotown/Studiotown_loadscreen_" + suffix};
        case OriginalTravelLoadScreen::MagicTownBalloon:
            return {"UIGraphics/Magicland/magicland_loadscreen_" + suffix};
        case OriginalTravelLoadScreen::MagicTownHole:
            return {"UIGraphics/Magicland/magicland_loadscreen_hole_" + suffix,
                    "UIGraphics/Magicland/magicland_loadscreen_" + suffix};
    }
    return {};
}

std::optional<OriginalTravelLoadScreen> Select(std::optional<int> sourceHouse, int destination,
                                               std::optional<int> sourceStateClass,
                                               std::optional<int> destinationStateClass, int travellerFameScore,
                                               int travellerJobType, int lotTransitInfo, bool isReturnHome) {
    if (isReturnHome) return std::nullopt;

    if (destination >= 21 && destination <= 30) return OriginalTravelLoadScreen::DowntownTaxi;
    if (destination >= 40 && destination <= 48) {
        bool fromResidential = false;
        if (sourceStateClass) fromResidential = *sourceStateClass == 1;
        else if (sourceHouse) fromResidential = *sourceHouse < 40 || *sourceHouse > 48;
        return fromResidential ? OriginalTravelLoadScreen::VacationCruiseShip : OriginalTravelLoadScreen::VacationSuv;
    }
    if (destination >= 81 && destination <= 89) {
        const bool isFanBusEligible = travellerFameScore > 0 && travellerJobType == 0;
        return isFanBusEligible ? OriginalTravelLoadScreen::StudioTownFanBus
                                : OriginalTravelLoadScreen::StudioTownLimo;
    }
    if (destination >= 90 && destination <= 98)
        return lotTransitInfo == 0 ? OriginalTravelLoadScreen::MagicTownHole
                                   : OriginalTravelLoadScreen::MagicTownBalloon;
    if (destinationStateClass == 2) return OriginalTravelLoadScreen::OldTownTrolley;
    return std::nullopt;
}

}  // namespace OriginalTravelLoadScreenExtensions

int NeighborhoodRolloverLayout::HeadsHeight(int members, int textWidth) {
    return members > 0 ? 10 + (members > textWidth / Head ? 2 * Head : Head) : 0;
}

NeighborhoodRolloverLayout::NeighborhoodRolloverLayout(std::string_view text, int lineHeight, int memberCount,
                                                       const Measure& measure, const Wrap& wrap) {
    // CRLF, CR and LF each end a paragraph.
    std::vector<std::string> paragraphs(1);
    for (std::size_t i = 0; i < text.size(); i++) {
        if (text[i] == '\r' || text[i] == '\n') {
            if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') i++;
            paragraphs.emplace_back();
        } else {
            paragraphs.back() += text[i];
        }
    }

    int textWidth = measure(paragraphs[0]);
    int attempt = 0;
    while (true) {
        textWidth = std::min(320, std::max(150, textWidth));
        lines_.clear();
        for (const auto& paragraph : paragraphs) {
            auto wrapped = wrap(paragraph, textWidth);
            lines_.insert(lines_.end(), wrapped.begin(), wrapped.end());
        }
        const int h = static_cast<int>(lines_.size()) * lineHeight + 2 * Inset + HeadsHeight(memberCount, textWidth);
        if (h < (textWidth + 2 * Inset) * 2 / 3 || attempt > 1) break;
        textWidth = textWidth * 3 / 2;
        attempt++;
    }

    width_ = textWidth + 2 * Inset;
    height_ = static_cast<int>(lines_.size()) * lineHeight + 2 * Inset + HeadsHeight(memberCount, textWidth);

    const int perRow = std::max(1, textWidth / Head);
    const bool twoRows = memberCount > perRow;
    for (int member = 0; member < memberCount; member++) {
        const int row = member < perRow ? 0 : 1;
        const int column = row == 0 ? member : member - perRow;
        const int bottom = height_ - Inset - (row == 0 && twoRows ? Head : 0);
        heads_.push_back({Inset + column * Head, bottom - Head, Head, Head});
    }
}

}  // namespace SimsSDL
