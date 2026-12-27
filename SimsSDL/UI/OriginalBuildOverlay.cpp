#include "SimsSDL/UI/OriginalBuildOverlay.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <type_traits>

#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsSDL/Core/PlacementTooltip.hpp"
#include "SimsSDL/UI/RoofShapeIconArt.hpp"
#include "SimsSimulation/SpecialBuildCatalogPage.hpp"

namespace SimsSDL {

namespace Layout = OriginalBuildLayout;

namespace {

bool Contains(const CGRect& rect, CGPoint point) {
    return rect.Width > 0 && rect.Height > 0 && point.X >= rect.X && point.X < rect.X + rect.Width &&
           point.Y >= rect.Y && point.Y < rect.Y + rect.Height;
}

std::string Grouped(int value) {
    std::string digits = std::to_string(std::llabs(static_cast<long long>(value)));
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3)
        digits.insert(static_cast<std::size_t>(at), 1, ',');
    return (value < 0 ? "-" : "") + digits;
}

constexpr int FloorTool = 7, WallpaperTool = 3, WallTool = 2;

}  // namespace

namespace {

struct RoofText {
    const char* Title;
    const char* Description;
};

constexpr RoofText RoofShapeText[] = {
    {"Automatic Hip Roof",
     "Every room is covered by a roof that slopes down on all sides, the way roofs have always been built here."},
    {"Automatic Gable Roof",
     "Covers every room with gable roofs in one go. Click any piece afterwards to change its pitch or trim, press , or . to turn it, or Delete to remove it."},
    {"No Automatic Roof", "Rooms are left open to the sky, so you can cover the house with roofs you draw yourself."},
    {"Gable Roof",
     "Drag across the house to draw a roof with two slopes and a peaked wall at each end. Press , or . to turn the ridge. Hold Ctrl and drag to remove drawn roofs."},
    {"Hip Roof",
     "Drag across the house to draw a roof that slopes down on all four sides. Hold Ctrl and drag to remove drawn roofs."},
    {"Shed Roof",
     "Drag to draw a roof with a single slope, good for porches and lean-tos. Press , or . to turn the slope. Hold Ctrl and drag to remove drawn roofs."},
    {"Dormer",
     "Point at a sloped roof and click to raise a dormer facing down the slope. Pick a window on the right to set it in the dormer's front, or click a dormer you already built to change its window. Hold Ctrl and drag to remove drawn roofs."},
};
constexpr int RoofShapeCount = 7;

constexpr RoofText RoofTrimText[] = {
    {"No Roof Trim",
     "Roof edges stay thin, the way roofs have always looked here. Applies to the selected roof, or to the whole lot when no roof is selected."},
    {"Roof Trim Matching the Roof",
     "A board along the roof edges in a darker shade of the roof. Applies to the selected roof, or to the whole lot when no roof is selected."},
    {"White Roof Trim",
     "A white board along the roof edges. Applies to the selected roof, or to the whole lot when no roof is selected."},
};

struct TerrainModeInfo {
    TerrainBrushMode Mode;
    const char* Label;
};
constexpr TerrainModeInfo TerrainModes[] = {{TerrainBrushMode::Lower, "Lower terrain"},
                                            {TerrainBrushMode::Level, "Level terrain"},
                                            {TerrainBrushMode::Raise, "Raise terrain"},
                                            {TerrainBrushMode::Grass, "Grass"}};

constexpr float RoofPitchValues[] = {0.0f, 0.4f, 0.6f, 1.0f};
constexpr int RoofTileColumns = 4, FoundationTileColumns = 4, AutoRoofCount = 3;
constexpr double PanelBlockX = 596.0;
constexpr double RoofShapeStartX = PanelBlockX;
constexpr double RoofPitchX = RoofShapeStartX + RoofTileColumns * 45.0 + 6.0;
constexpr double RoofShapeBlockWidth = RoofTileColumns * 45.0 + 6.0 + 38.0;
constexpr double FoundationPanelX = PanelBlockX;
constexpr double RoofPatternGap = 8.0;
constexpr double FoundationGridLeft = FoundationPanelX + FoundationTileColumns * 45 + RoofPatternGap + 14;

int FoundationColumns(CGSize canvas) {
    return std::clamp(static_cast<int>(std::max(0.0, canvas.Width - FoundationGridLeft - 20.0) / 45.0), 1, 32);
}

double FoundationGridStartX(CGSize canvas, int& cols) {
    cols = FoundationColumns(canvas);
    const double slack = std::max(0.0, canvas.Width - FoundationGridLeft - 20.0 - cols * 45.0);
    return FoundationGridLeft + std::floor(slack * 0.5);
}

double RoofGridStartX(CGSize canvas, int& cols) {
    cols = OriginalBuildOverlay::RoofColumns(canvas);
    const double startX = RoofShapeStartX + RoofShapeBlockWidth + RoofPatternGap;
    const double slack = std::max(0.0, canvas.Width - startX - 20.0 - cols * 45.0);
    return startX + std::floor(slack * 0.5);
}

CGRect RoofShapeTile(int index, CGSize canvas) {
    const bool draws = index >= AutoRoofCount;
    return {RoofShapeStartX + (draws ? index - AutoRoofCount : index) * 45,
            static_cast<double>(static_cast<int>(canvas.Height) - 94 + (draws ? 0 : 45)), 45, 45};
}

CGRect RoofTrimTile(CGSize canvas) {
    return {RoofShapeStartX + AutoRoofCount * 45, static_cast<double>(static_cast<int>(canvas.Height) - 94 + 45), 45, 45};
}

CGRect RoofThumbnail(int index, CGSize canvas) {
    int cols;
    const double startX = RoofGridStartX(canvas, cols);
    return {startX + (index % cols) * 45, static_cast<double>(static_cast<int>(canvas.Height) - 94 + (index / cols) * 45),
            45, 45};
}

CGRect FoundationThumbnail(int index, CGSize canvas) {
    int cols;
    const double startX = FoundationGridStartX(canvas, cols);
    return {startX + (index % cols) * 45,
            static_cast<double>(static_cast<int>(canvas.Height) - 95 + (index / cols) * 45), 45, 45};
}

CGRect FoundationHeightButton(int index, CGSize canvas) {
    return {FoundationPanelX + index * 45, static_cast<double>(static_cast<int>(canvas.Height) - 50), 45, 45};
}

CGRect FoundationModeTile(int index, CGSize canvas) {
    return {FoundationPanelX + index * 45, static_cast<double>(static_cast<int>(canvas.Height) - 95), 45, 45};
}

UIImage RasterImage(const SimsBitmapFont::HiDpiRaster& raster) { return CreateImage(raster); }

// The foundation tool's four frames (normal, pressed, hovered, disabled): a flat button with the foundation on it.
UIImage FoundationToolStrip() {
    constexpr int frame = 40, scale = std::min(2, RoofShapeIconArt::DefaultScale);
    const auto icon = RoofShapeIconArt::RenderFoundation(false, 32, 32, scale);
    struct Face {
        std::uint8_t R, G, B;
    };
    const Face faces[4] = {{209, 214, 230}, {26, 217, 230}, {242, 245, 255}, {84, 89, 128}};
    const int width = frame * 4 * scale, height = frame * scale;
    Base::Bytes pixels(static_cast<std::size_t>(width * height * 4));
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            const int f = x / (frame * scale), local = x % (frame * scale);
            const bool border = local < scale || local >= frame * scale - scale || y < scale || y >= height - scale;
            const auto at = static_cast<std::size_t>((y * width + x) * 4);
            const Face face = border ? Face{18, 23, 69} : faces[f];
            pixels[at] = face.R;
            pixels[at + 1] = face.G;
            pixels[at + 2] = face.B;
            pixels[at + 3] = 255;
            const int ix = local - (frame * scale - icon.PixelWidth) / 2, iy = y - (height - icon.PixelHeight) / 2;
            if (ix < 0 || iy < 0 || ix >= icon.PixelWidth || iy >= icon.PixelHeight) continue;
            const auto from = static_cast<std::size_t>((iy * icon.PixelWidth + ix) * 4);
            const float a = static_cast<float>(icon.Rgba[from + 3]) / 255.0f * (f == 3 ? 0.6f : 1.0f);
            for (int c = 0; c < 3; c++)
                pixels[at + static_cast<std::size_t>(c)] = static_cast<std::uint8_t>(
                    std::lround(static_cast<float>(icon.Rgba[from + static_cast<std::size_t>(c)]) * a +
                                static_cast<float>(pixels[at + static_cast<std::size_t>(c)]) * (1.0f - a)));
        }
    auto image = CreateImage(width, height, pixels);
    image.Size = {static_cast<double>(frame * 4), static_cast<double>(frame)};
    return image;
}

}  // namespace

int OriginalBuildOverlay::RoofColumns(CGSize canvas) {
    if (!std::isfinite(canvas.Width)) return 1;
    return std::clamp(static_cast<int>(std::max(0.0, canvas.Width - RoofShapeStartX - RoofShapeBlockWidth -
                                                         RoofPatternGap - 20.0) / 45.0),
                      1, 32);
}

int OriginalBuildOverlay::FoundationHeight() const {
    const auto& choices = SimsEngine::World::LotFoundation::HeightChoices;
    return choices[static_cast<std::size_t>(std::clamp(FoundationHeightIndex, 0, static_cast<int>(choices.size()) - 1))];
}

int OriginalBuildOverlay::SelectedRoofTrimChoice() const {
    if (SelectedRoofPiece && SelectedRoofPiece->second) return *SelectedRoofPiece->second;
    return SelectedRoofTrim == 0 ? 0 : std::clamp(SelectedRoofTrimColor, 0, 1) + 1;
}

bool OriginalBuildOverlay::IsRoofShapeChosen(int index) const {
    return index < AutoRoofCount ? SelectedRoofAuto == index : RoofDrawShape == index - AutoRoofCount;
}

OriginalBuildOverlay::OriginalBuildOverlay(const GameContent& content, const SimsBitmapFont& font,
                                           const OriginalUIStrings& strings)
    : tooltipFont_([&]() -> SimsBitmapFont {
          try {
              return SimsBitmapFont(content.Read("UIGraphics/Fonts/variablesans_07.ffn"));
          } catch (const std::exception&) {
              return font;
          }
      }()),
      strings_(strings),
      content_(&content) {}

// The art is loaded when the overlay is first used: it is only drawn in build mode, and costs about 11 MB and half a second.
void OriginalBuildOverlay::EnsureArt() const {
    if (!artLoaded_) const_cast<OriginalBuildOverlay*>(this)->LoadArt();
}

void OriginalBuildOverlay::LoadArt() {
    artLoaded_ = true;
    const GameContent& content = *content_;
    const auto load = [&](const std::string& path) {
        const SimsBitmap bitmap(content.Read("UIGraphics/cpanel/" + path));
        return CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), true);
    };
    // The HD folder may be missing from the installed game; its pictures then come from the plain ones.
    const auto loadOr = [&](const std::string& path, const std::string& other) {
        try {
            return load(path);
        } catch (const std::exception&) {
            return load(other);
        }
    };
    const SimsTarga targa(content.Read("UIGraphics/cpanel/Backgrounds/UniversalBack.tga"));
    universal_ = CreateImage(targa.Width(), targa.Height(), targa.Rgba());
    patch_ = load("Backgrounds/BuildPatch.bmp");
    for (const auto asset : Layout::Assets) buttons_.push_back(load("Buttons/ToolBtn" + std::string(asset) + ".bmp"));
    frame_ = load("Catalog/ThumbTemplate.bmp");
    unknown_ = load("CatalogUnknown.bmp");
    previous_ = load("Buttons/ScrollLeft.bmp");
    next_ = load("Buttons/ScrollRight.bmp");
    history_[0] = load("Buttons/Undo.bmp");
    history_[1] = load("Buttons/Redo.bmp");

    terrainModeIcons_ = {load("Build/TerrainDownIcon.BMP"), load("Build/TerrainLevelIcon.BMP"),
                         load("Build/TerrainUpIcon.BMP"),
                         loadOr("HDBuild/TerrainGrassIcon.BMP", "Build/TerrainUpIcon.BMP")};
    terrainModePreviews_ = {load("Build/PopupTerrainDown.bmp"), load("Build/PopupTerrainLevel.bmp"),
                            load("Build/PopupTerrainUp.BMP"),
                            loadOr("HDBuild/popupGrass.bmp", "Build/PopupTerrainUp.BMP")};
    poolToolIcon_ = load("Build/PoolToolIcon.bmp");
    waterToolIcon_ = loadOr("HDBuild/WaterToolIcon.bmp", "Build/PoolToolIcon.bmp");
    poolPopupPreview_ = load("Build/PopupPool.BMP");
    waterPopupPreview_ = loadOr("HDBuild/PopupWaterTool.bmp", "Build/PopupPool.BMP");

    roofPitchButtons_ = {load("Build/roofflat.bmp"), load("Build/roofshallow.bmp"), load("Build/roofmedium.bmp"),
                         load("Build/roofsteep.bmp")};
    roofPatternTemplate_ = load("Build/roofpatterntemplate.bmp");
    roofPitchPreview_ = load("Build/popuproofpitch.bmp");
    roofPatternFallbackPreview_ = load("Build/popuproofpattern.bmp");
    using Art = RoofShapeIconArt::Kind;
    for (int kind = 0; kind < RoofShapeCount; kind++) {
        roofShapeIcons_.push_back(RasterImage(RoofShapeIconArt::Render(static_cast<Art>(kind), 36, 36)));
        roofShapePreviews_.push_back(RasterImage(RoofShapeIconArt::Render(static_cast<Art>(kind), 96, 80)));
    }
    for (const int size : {36, 96}) {
        const int h = size == 36 ? 36 : 80;
        auto& icons = size == 36 ? foundationIcons_ : foundationPreviews_;
        icons.push_back(RasterImage(RoofShapeIconArt::RenderFoundation(false, size, h)));
        icons.push_back(RasterImage(RoofShapeIconArt::RenderFoundation(true, size, h)));
        icons.push_back(RasterImage(RoofShapeIconArt::RenderRaisedHouse(size, h)));
        icons.push_back(RasterImage(RoofShapeIconArt::RenderBasement(size, h)));
    }
    foundationTool_ = FoundationToolStrip();
    for (const int units : SimsEngine::World::LotFoundation::HeightChoices) {
        std::array<UIImage, 4> states;
        for (int state = 0; state < 4; state++)
            states[static_cast<std::size_t>(state)] = RasterImage(
                RoofShapeIconArt::RenderFoundationHeightButton(units, static_cast<RoofShapeIconArt::ButtonState>(state), 36, 36));
        foundationHeightButtons_.push_back(std::move(states));
        foundationHeightPreviews_.push_back(RasterImage(RoofShapeIconArt::RenderFoundationHeight(units, 96, 80)));
    }
    using namespace SimsEngine::World;
    const auto trimArt = [&](int width, int height) {
        return std::array<UIImage, 3>{
            RasterImage(RoofShapeIconArt::RenderTrim(RoofTrim::None, RoofTrimColor::Matching, width, height)),
            RasterImage(RoofShapeIconArt::RenderTrim(LotRoofPlan::DefaultTrim, RoofTrimColor::Matching, width, height)),
            RasterImage(RoofShapeIconArt::RenderTrim(LotRoofPlan::DefaultTrim, RoofTrimColor::White, width, height))};
    };
    roofTrimIcons_ = trimArt(36, 36);
    roofTrimPreviews_ = trimArt(96, 80);
}

void OriginalBuildOverlay::ReleaseArt() {
    artLoaded_ = false;
    universal_ = patch_ = frame_ = unknown_ = previous_ = next_ = {};
    buttons_ = {};
    history_ = {};
    terrainModeIcons_ = terrainModePreviews_ = {};
    poolToolIcon_ = waterToolIcon_ = poolPopupPreview_ = waterPopupPreview_ = {};
    roofPitchButtons_ = {};
    roofPatternTemplate_ = roofPitchPreview_ = roofPatternFallbackPreview_ = {};
    roofShapeIcons_ = {};
    roofShapePreviews_ = {};
    foundationIcons_ = {};
    foundationPreviews_ = {};
    foundationTool_ = {};
    foundationHeightButtons_ = {};
    foundationHeightPreviews_ = {};
    roofTrimIcons_ = roofTrimPreviews_ = {};
    priceTips_.clear();
}

const BuildCatalogPage::Item* OriginalBuildOverlay::SelectedItem() const {
    if (!selected_ || !page_) return nullptr;
    for (const auto& item : page_->Items)
        if (item.Id == *selected_ && !item.Guid) return &item;
    return nullptr;
}

void OriginalBuildOverlay::Clear() {
    page_.reset();
    objectPage_.reset();
    icons_.clear();
    previews_.clear();
    selected_.reset();
    selectedObjectGuid_.reset();
}

void OriginalBuildOverlay::ChangeKind(BuildCatalogPage::CatalogKind kind) {
    Clear();
    objectTool_.reset();
    terrainMode_.reset();
    kind_ = kind;
}

void OriginalBuildOverlay::ChangeTerrainMode(TerrainBrushMode mode) {
    Clear();
    objectTool_.reset();
    terrainMode_ = mode;
}

void OriginalBuildOverlay::ChangeObjectTool(OriginalBuildObjectTool tool) {
    Clear();
    terrainMode_.reset();
    objectTool_ = tool;
}

void OriginalBuildOverlay::CancelSelection() {
    selected_.reset();
    selectedObjectGuid_.reset();
}

void OriginalBuildOverlay::Choose(std::uint16_t id) {
    if (!page_) return;
    for (const auto& item : page_->Items)
        if (item.Id == id && !item.Guid) {
            selected_ = id;
            selectedObjectGuid_.reset();
            return;
        }
}

void OriginalBuildOverlay::ChooseObject(std::uint32_t guid) {
    const auto has = [&](const auto& page) {
        return page && std::any_of(page->Items.begin(), page->Items.end(),
                                   [&](const auto& item) { return item.Guid == guid; });
    };
    if (!has(page_) && !has(objectPage_)) return;
    selected_.reset();
    selectedObjectGuid_ = guid;
}

void OriginalBuildOverlay::Update(BuildCatalogPage page, const std::string& root) {
    page.Validate();
    std::vector<UIImage> icons, previews;
    for (const auto& item : page.Items) {
        if (!item.Guid && item.Icon && (item.Icon->Columns < 1 || item.Icon->Columns > 4 || item.Icon->Rows != 1))
            throw ContentError("Invalid build thumbnail frames");
        icons.push_back(LoadCatalogThumbnail(item.Icon, root));
        previews.push_back(LoadCatalogThumbnail(item.Preview, root));
    }
    kind_ = page.Kind;
    objectTool_.reset();
    terrainMode_.reset();
    objectPage_.reset();
    page_ = std::move(page);
    icons_ = std::move(icons);
    previews_ = std::move(previews);

    if (selected_ && !SelectedItem()) selected_.reset();
    if (selectedObjectGuid_ &&
        std::none_of(page_->Items.begin(), page_->Items.end(),
                     [&](const auto& item) { return item.Guid == selectedObjectGuid_; }))
        selectedObjectGuid_.reset();
    if (kind_ == BuildCatalogPage::CatalogKind::Foundation && !selected_ && !page_->Items.empty()) {
        selected_ = page_->Items.front().Id;
        for (const auto& item : page_->Items)
            if (item.Id == SimsEngine::World::LotFoundation::DefaultPattern) {
                selected_ = item.Id;
                break;
            }
    }
    if (kind_ == BuildCatalogPage::CatalogKind::WallStyle && !selected_ && !selectedObjectGuid_)
        for (const auto& item : page_->Items)
            if (!item.Guid && item.Id == 1) {
                selected_ = item.Id;
                break;
            }
}

std::pair<std::vector<UIImage>, std::vector<UIImage>> OriginalBuildOverlay::LoadObjectThumbnails(
    const BuyCatalogPage& page, const std::string& root) const {
    std::vector<UIImage> icons, previews;
    for (const auto& item : page.Items) {
        icons.push_back(LoadCatalogThumbnail(item.Icon, root));
        previews.push_back(LoadCatalogThumbnail(item.Preview, root));
    }
    return {std::move(icons), std::move(previews)};
}

void OriginalBuildOverlay::UpdateObjects(BuyCatalogPage page, const std::string& root) {
    page.Validate(true);
    const auto tool = (page.Category >= 8 && page.Category <= 12)
                          ? OriginalBuildObjectToolExtensions::CatalogTool(page.Category)
                          : std::nullopt;
    if (!tool) throw ContentError("Unknown build object category");
    auto [icons, previews] = LoadObjectThumbnails(page, root);
    Clear();
    objectTool_ = tool;
    objectPage_ = std::move(page);
    icons_ = std::move(icons);
    previews_ = std::move(previews);
}

void OriginalBuildOverlay::UpdateDormerWindows(BuyCatalogPage page, const std::string& root) {
    page.Validate(true);
    auto [icons, previews] = LoadObjectThumbnails(page, root);
    page_.reset();
    selected_.reset();
    objectPage_ = std::move(page);
    icons_ = std::move(icons);
    previews_ = std::move(previews);
}

int OriginalBuildOverlay::VisibleCapacity(CGSize canvas) const {
    return ShowsRoofPanel() ? RoofCapacity(canvas)
           : ShowsFoundationPanel() ? FoundationColumns(canvas) * 2
                                    : OriginalBuildLayout::Capacity(canvas);
}

CGRect OriginalBuildOverlay::ItemThumbnail(int index, CGSize canvas) const {
    return ShowsRoofPanel() ? RoofThumbnail(index, canvas)
           : ShowsFoundationPanel() ? FoundationThumbnail(index, canvas)
                                    : Layout::Thumbnail(index, canvas);
}

CGRect OriginalBuildOverlay::ToolRect(int index, CGSize canvas) const {
    EnsureArt();
    const auto i = static_cast<std::size_t>(index);
    return CGRect{Layout::Positions[i].X, Layout::Positions[i].Y, buttons_[i].Size.Width / 4.0, buttons_[i].Size.Height}
        .OffsetBy(0, canvas.Height - 100);
}

CGRect OriginalBuildOverlay::FoundationToolRect(CGSize canvas) const {
    EnsureArt();
    return CGRect{Layout::FoundationPosition.X, Layout::FoundationPosition.Y, foundationTool_.Size.Width / 4.0,
                  foundationTool_.Size.Height}
        .OffsetBy(0, canvas.Height - 100);
}

CGRect OriginalBuildOverlay::ArrowRect(bool forward, CGSize canvas) const {
    EnsureArt();
    const UIImage& image = forward ? next_ : previous_;
    const CGSize size{image.Size.Width / 4.0, image.Size.Height};
    if (ShowsFoundationPanel() || ShowsRoofPanel()) {
        int cols;
        const double startX = ShowsFoundationPanel() ? FoundationGridStartX(canvas, cols) : RoofGridStartX(canvas, cols);
        const double zoneX = forward ? startX + cols * 45.0 : startX - 20.0;
        return {zoneX + (20.0 - size.Width) / 2.0, canvas.Height - 50 - size.Height / 2.0, size.Width, size.Height};
    }
    return Layout::Arrow(forward, size, canvas);
}

UIPart OriginalBuildOverlay::IconAt(std::size_t index, const std::optional<GameplayPanelState::Image>& spec,
                                    bool highlighted) const {
    EnsureArt();
    return CatalogIcon(index < icons_.size() ? icons_[index] : UIImage{}, spec, unknown_, highlighted);
}

UIImage OriginalBuildOverlay::PriceTooltip(int price, bool unaffordable) {
    const std::pair key{price, unaffordable};
    if (const auto found = priceTips_.find(key); found != priceTips_.end()) return found->second;
    try {
        const SimsBitmapFont::Color color{static_cast<std::uint8_t>(unaffordable ? 255 : 0), 0, 0};
        return priceTips_
            .emplace(key, CreateImage(PlacementTooltip::RasterizeBoxHiDpi("\xc2\xa7" + Grouped(price), tooltipFont_,
                                                                          color)))
            .first->second;
    } catch (const std::exception&) {
        return {};
    }
}

CGRect OriginalBuildOverlay::RoofPitchControl(int index, CGSize canvas) const {
    EnsureArt();
    constexpr double yOffsets[] = {71, 50, 30, 1};
    const auto& image = roofPitchButtons_[static_cast<std::size_t>(index)];
    return {RoofPitchX, canvas.Height - 95 + yOffsets[index], image.Size.Width / 4.0, image.Size.Height};
}

bool OriginalBuildOverlay::IsRoofPitchSelected(int index) const {
    const float pitch = SelectedRoofPiece ? SelectedRoofPiece->first : SelectedRoofPitch;
    switch (index) {
        case 0: return pitch < 0.2f;
        case 1: return std::abs(pitch - 0.4f) < 0.1f;
        case 2: return std::abs(pitch - 0.6f) < 0.1f;
        default: return pitch > 0.8f;
    }
}

std::string OriginalBuildOverlay::RoofPitchTip(int index) const {
    switch (index) {
        case 0: return strings_.RoofString(12, "Flat Roof");
        case 1: return strings_.RoofString(1, "Shallow Roof Pitch");
        case 2: return strings_.RoofString(3, "Medium Roof Pitch");
        default: return strings_.RoofString(5, "Steep Roof Pitch");
    }
}

std::vector<std::pair<std::string, CGRect>> OriginalBuildOverlay::ToolControls(CGSize canvas) const {
    const std::pair<int, const char*> fixedTools[] = {{0, "Terrain"},          {1, "Water"},   {7, "Floor patterns"},
                                                      {3, "Wallpaper patterns"}, {2, "Walls and fences"}, {10, "Roof"}};
    std::vector<std::pair<std::string, CGRect>> result;
    for (const auto& [index, fallback] : fixedTools)
        result.emplace_back(strings_.BuildToolTip(index, fallback), ToolRect(index, canvas));
    for (const auto tool : OriginalBuildObjectToolExtensions::AllCases) {
        const int index = OriginalBuildObjectToolExtensions::ButtonIndex(tool);
        result.emplace_back(strings_.BuildToolTip(index, OriginalBuildObjectToolExtensions::Label(tool)),
                            ToolRect(index, canvas));
    }
    result.emplace_back("Foundation", FoundationToolRect(canvas));
    return result;
}

std::optional<std::pair<std::string, CGRect>> OriginalBuildOverlay::ToolTipAt(CGPoint point, CGSize canvas,
                                                                              bool canUndo, bool canRedo) const {
    EnsureArt();
    const auto nonEmpty = [](const std::string& text, const CGRect& rect) -> std::optional<std::pair<std::string, CGRect>> {
        if (text.find_first_not_of(" \t\r\n") == std::string::npos) return std::nullopt;
        return std::pair{text, rect};
    };
    for (const auto& [label, rect] : ToolControls(canvas))
        if (Contains(rect, point)) return nonEmpty(label, rect);

    const CGRect undo = Layout::HistoryControl(0, canvas, history_[0].Size);
    if (canUndo && Contains(undo, point)) return nonEmpty(strings_.BuildToolTip(12, "Undo Last"), undo);
    const CGRect redo = Layout::HistoryControl(1, canvas, history_[1].Size);
    if (canRedo && Contains(redo, point)) return nonEmpty(strings_.BuildToolTip(13, "Redo Last"), redo);

    if (ShowsRoofPanel())
        for (int i = 0; i < 4; i++) {
            const CGRect rect = RoofPitchControl(i, canvas);
            if (Contains(rect, point)) return nonEmpty(RoofPitchTip(i), rect);
        }

    const int capacity = VisibleCapacity(canvas);
    const int offset = objectPage_ ? objectPage_->Offset : page_ ? page_->Offset : 0;
    const auto next = objectPage_ ? objectPage_->NextOffset(capacity) : page_ ? page_->NextOffset(capacity) : std::nullopt;
    const bool canPrev = offset > 0 && !terrainMode_, canNext = next && !terrainMode_;
    const CGRect previous = ArrowRect(false, canvas);
    if (canPrev && Contains(previous, point)) return nonEmpty(strings_.BuildToolTip(14, "Previous Page"), previous);
    const CGRect forward = ArrowRect(true, canvas);
    if (canNext && Contains(forward, point)) return nonEmpty(strings_.BuildToolTip(15, "Next Page"), forward);
    return std::nullopt;
}

std::vector<std::pair<std::string, CGRect>> OriginalBuildOverlay::Controls(CGSize canvas) const {
    EnsureArt();
    std::vector<std::pair<std::string, CGRect>> result;
    const std::pair<int, const char*> fixedTools[] = {{0, "Terrain"},          {1, "Water"},   {7, "Floor patterns"},
                                                      {3, "Wallpaper patterns"}, {2, "Walls and fences"}, {10, "Roof"}};
    for (const auto& [index, fallback] : fixedTools) result.emplace_back(fallback, ToolRect(index, canvas));
    for (const auto tool : OriginalBuildObjectToolExtensions::AllCases)
        result.emplace_back(std::string(OriginalBuildObjectToolExtensions::Label(tool)),
                            ToolRect(OriginalBuildObjectToolExtensions::ButtonIndex(tool), canvas));
    for (const auto& [index, fallback] : fixedTools) {
        const auto tip = strings_.BuildToolTip(index, fallback);
        const CGRect rect = ToolRect(index, canvas);
        if (tip != fallback) result.emplace_back(tip, rect);
    }
    for (const auto tool : OriginalBuildObjectToolExtensions::AllCases) {
        const int index = OriginalBuildObjectToolExtensions::ButtonIndex(tool);
        const std::string label(OriginalBuildObjectToolExtensions::Label(tool));
        const auto tip = strings_.BuildToolTip(index, label);
        if (tip != label) result.emplace_back(tip, ToolRect(index, canvas));
    }
    result.emplace_back("Foundation", FoundationToolRect(canvas));
    result.emplace_back("Foundation tool", FoundationToolRect(canvas));
    if (ShowsFoundationPanel()) {
        for (int i = 0; i < 3; i++)
            result.emplace_back(SimsSimulation::SpecialBuildCatalogPage::FoundationHeights[static_cast<std::size_t>(i)].Name,
                                FoundationHeightButton(i, canvas));
        for (int i = 0; i < 4; i++)
            result.emplace_back(
                std::string(SimsSimulation::SpecialBuildCatalogPage::FoundationModes[static_cast<std::size_t>(i)].Name) + " mode",
                FoundationModeTile(i, canvas));
    }
    result.emplace_back("Undo construction", Layout::HistoryControl(0, canvas, history_[0].Size));
    result.emplace_back("Redo construction", Layout::HistoryControl(1, canvas, history_[1].Size));
    if (ShowsRoofPanel()) {
        for (int i = 0; i < 4; i++) {
            char text[16];
            std::snprintf(text, sizeof text, "%.1f", static_cast<double>(RoofPitchValues[i]));
            result.emplace_back(std::string("Roof pitch ") + text, RoofPitchControl(i, canvas));
        }
        for (int i = 0; i < RoofShapeCount; i++) result.emplace_back(RoofShapeText[i].Title, RoofShapeTile(i, canvas));
        result.emplace_back("Roof trim", RoofTrimTile(canvas));
    }

    const int capacity = VisibleCapacity(canvas);
    const auto items = [&](const auto& page) {
        const int count = std::min(static_cast<int>(page.Items.size()), capacity);
        for (int i = 0; i < count; i++) {
            const auto& item = page.Items[static_cast<std::size_t>(i)];
            result.emplace_back(item.Name + " \xe2\x80\x94 \xc2\xa7" + std::to_string(item.Price), ItemThumbnail(i, canvas));
        }
        if (page.Offset > 0) result.emplace_back("Previous build catalog page", ArrowRect(false, canvas));
        if (page.NextOffset(capacity)) result.emplace_back("Next build catalog page", ArrowRect(true, canvas));
    };
    if (terrainMode_) {
        for (int i = 0; i < 4; i++) result.emplace_back(TerrainModes[i].Label, Layout::Thumbnail(i, canvas));
    } else if (objectPage_) {
        items(*objectPage_);
    } else if (page_) {
        items(*page_);
    }
    return result;
}

std::optional<OriginalBuildOverlay::Action> OriginalBuildOverlay::ActionAt(CGPoint point, CGSize canvas) const {
    EnsureArt();
    using Kind = Action::Kind;
    const auto make = [](Kind what) {
        Action action;
        action.What = what;
        return action;
    };
    const auto kindAction = [&](BuildCatalogPage::CatalogKind catalog) {
        Action action = make(Kind::Kind);
        action.Catalog = catalog;
        return action;
    };
    for (const auto tool : OriginalBuildObjectToolExtensions::AllCases)
        if (Contains(ToolRect(OriginalBuildObjectToolExtensions::ButtonIndex(tool), canvas), point)) {
            Action action = make(Kind::ObjectTool);
            action.Tool = tool;
            return action;
        }
    if (Contains(ToolRect(0, canvas), point)) return make(Kind::Terrain);
    if (Contains(ToolRect(10, canvas), point)) return kindAction(BuildCatalogPage::CatalogKind::Roof);
    if (Contains(ToolRect(1, canvas), point)) return kindAction(BuildCatalogPage::CatalogKind::Water);
    if (Contains(ToolRect(WallTool, canvas), point)) return kindAction(BuildCatalogPage::CatalogKind::WallStyle);
    if (Contains(ToolRect(FloorTool, canvas), point)) return kindAction(BuildCatalogPage::CatalogKind::Floor);
    if (Contains(ToolRect(WallpaperTool, canvas), point)) return kindAction(BuildCatalogPage::CatalogKind::Wall);
    if (Contains(FoundationToolRect(canvas), point)) return kindAction(BuildCatalogPage::CatalogKind::Foundation);

    if (ShowsFoundationPanel()) {
        for (int i = 0; i < 3; i++)
            if (!FoundationHeightless() && Contains(FoundationHeightButton(i, canvas), point)) {
                Action action = make(Kind::FoundationHeight);
                action.Index = i;
                return action;
            }
        for (int i = 0; i < 4; i++)
            if (Contains(FoundationModeTile(i, canvas), point)) {
                Action action = make(Kind::FoundationMode);
                action.Index = i;
                return action;
            }
    }

    for (int index = 0; index < 2; index++)
        if (Contains(Layout::HistoryControl(index, canvas, history_[static_cast<std::size_t>(index)].Size), point)) {
            Action action = make(Kind::History);
            action.Undo = index == 0;
            return action;
        }

    if (ShowsRoofPanel()) {
        for (int i = 0; i < 4; i++)
            if (Contains(RoofPitchControl(i, canvas), point)) {
                Action action = make(Kind::RoofPitch);
                action.Pitch = RoofPitchValues[i];
                return action;
            }
        for (int i = 0; i < RoofShapeCount; i++) {
            if (!Contains(RoofShapeTile(i, canvas), point)) continue;
            Action action = make(i < AutoRoofCount ? Kind::RoofAuto : Kind::RoofDraw);
            action.Index = i < AutoRoofCount ? i : i - AutoRoofCount;
            return action;
        }
        if (Contains(RoofTrimTile(canvas), point)) {
            Action action = make(Kind::RoofTrim);
            action.Index = (SelectedRoofTrimChoice() + 1) % 3;
            return action;
        }
    }

    const int capacity = VisibleCapacity(canvas);
    if (terrainMode_) {
        for (int i = 0; i < 4; i++)
            if (Contains(Layout::Thumbnail(i, canvas), point)) {
                Action action = make(Kind::TerrainMode);
                action.Mode = TerrainModes[i].Mode;
                return action;
            }
        return std::nullopt;
    }
    const auto paged = [&](const auto& page) -> std::optional<Action> {
        Action action;
        if (page.Offset > 0 && Contains(ArrowRect(false, canvas), point)) {
            action.What = Kind::Page;
            action.Offset = std::max(0, page.Offset - capacity);
            return action;
        }
        if (const auto next = page.NextOffset(capacity); next && Contains(ArrowRect(true, canvas), point)) {
            action.What = Kind::Page;
            action.Offset = *next;
            return action;
        }
        const int count = std::min(static_cast<int>(page.Items.size()), capacity);
        for (int i = 0; i < count; i++) {
            if (!Contains(ItemThumbnail(i, canvas), point)) continue;
            const auto& item = page.Items[static_cast<std::size_t>(i)];
            if constexpr (std::is_same_v<std::decay_t<decltype(item)>, BuyCatalogPage::Item>) {
                action.What = Kind::SelectObject;
                action.Guid = item.Guid;
            } else if (item.Guid) {
                action.What = Kind::SelectObject;
                action.Guid = *item.Guid;
            } else {
                action.What = Kind::Select;
                action.Id = item.Id;
            }
            return action;
        }
        return std::nullopt;
    };
    if (objectPage_) return paged(*objectPage_);
    if (page_) return paged(*page_);
    return std::nullopt;
}

std::optional<OriginalBuildOverlay::Popup> OriginalBuildOverlay::PopupAt(CGPoint point, CGSize canvas) const {
    EnsureArt();
    const auto whole = [](const UIImage& image) { return UIPart{image, {0, 0, image.Size.Width, image.Size.Height}}; };
    if (terrainMode_) {
        for (int i = 0; i < 4; i++) {
            const CGRect thumb = Layout::Thumbnail(i, canvas);
            if (!Contains(thumb, point)) continue;
            const auto info = strings_.TerrainCatalogItem(TerrainModes[i].Mode);
            return Popup{OriginalCatalogPopup::Item{info.Name, info.Price, info.Description, {}},
                         whole(terrainModePreviews_[static_cast<std::size_t>(i)]), thumb.MidX()};
        }
        return std::nullopt;
    }

    const int capacity = VisibleCapacity(canvas);
    const auto objectPopup = [&](const BuyCatalogPage& page) -> std::optional<Popup> {
        const int count = std::min(static_cast<int>(page.Items.size()), capacity);
        for (int i = 0; i < count; i++) {
            const CGRect rect = ItemThumbnail(i, canvas);
            if (!Contains(rect, point)) continue;
            const auto index = static_cast<std::size_t>(i);
            const auto& item = page.Items[index];
            const UIImage preview = index < previews_.size() ? previews_[index] : UIImage{};
            const UIImage icon = index < icons_.size() ? icons_[index] : UIImage{};
            return Popup{OriginalCatalogPopup::Item{item.Name, item.Price, item.Description,
                                                    item.Ratings.value_or(std::vector<std::string>{})},
                         CatalogIcon(preview.Texture ? preview : icon, preview.Texture ? item.Preview : item.Icon,
                                     unknown_),
                         rect.MidX()};
        }
        return std::nullopt;
    };
    if (objectPage_ && !ShowsRoofPanel()) return objectPopup(*objectPage_);

    if (ShowsFoundationPanel()) {
        for (int i = 0; i < 3; i++) {
            const CGRect rect = FoundationHeightButton(i, canvas);
            if (!Contains(rect, point)) continue;
            const auto& height = SimsSimulation::SpecialBuildCatalogPage::FoundationHeights[static_cast<std::size_t>(i)];
            return Popup{OriginalCatalogPopup::Item{height.Name, 0, height.Description, {}},
                         whole(foundationHeightPreviews_[static_cast<std::size_t>(i)]), rect.MidX()};
        }
        for (int i = 0; i < 4; i++) {
            const CGRect rect = FoundationModeTile(i, canvas);
            if (!Contains(rect, point)) continue;
            const auto& mode = SimsSimulation::SpecialBuildCatalogPage::FoundationModes[static_cast<std::size_t>(i)];
            return Popup{OriginalCatalogPopup::Item{mode.Name, mode.Price, mode.Description, {}},
                         whole(foundationPreviews_[static_cast<std::size_t>(i)]), rect.MidX()};
        }
    }

    if (ShowsRoofPanel()) {
        for (int i = 0; i < 4; i++) {
            const CGRect rect = RoofPitchControl(i, canvas);
            if (Contains(rect, point))
                return Popup{OriginalCatalogPopup::Item{strings_.RoofString(14, "Roof Pitch"), 0,
                                                        strings_.RoofString(15, ""), {}},
                             whole(roofPitchPreview_), rect.MidX()};
        }
        for (int i = 0; i < RoofShapeCount; i++) {
            const CGRect rect = RoofShapeTile(i, canvas);
            if (Contains(rect, point))
                return Popup{OriginalCatalogPopup::Item{RoofShapeText[i].Title, 0, RoofShapeText[i].Description, {}},
                             whole(roofShapePreviews_[static_cast<std::size_t>(i)]), rect.MidX()};
        }
        const CGRect trim = RoofTrimTile(canvas);
        if (Contains(trim, point)) {
            const int choice = SelectedRoofTrimChoice();
            return Popup{OriginalCatalogPopup::Item{RoofTrimText[choice].Title, 0,
                                                    std::string(RoofTrimText[choice].Description) +
                                                        " Click to change the trim.",
                                                    {}},
                         whole(roofTrimPreviews_[static_cast<std::size_t>(choice)]), trim.MidX()};
        }
        if (objectPage_) return objectPopup(*objectPage_);
        if (!page_) return std::nullopt;
        const int count = std::min(static_cast<int>(page_->Items.size()), capacity);
        for (int i = 0; i < count; i++) {
            const CGRect rect = RoofThumbnail(i, canvas);
            if (!Contains(rect, point)) continue;
            const auto index = static_cast<std::size_t>(i);
            const UIImage& preview = index < previews_.size() && previews_[index].Texture ? previews_[index]
                                                                                           : roofPatternFallbackPreview_;
            return Popup{OriginalCatalogPopup::Item{strings_.RoofString(16, "Roof Patterns"), 0,
                                                    strings_.RoofString(17, ""), {}},
                         whole(preview), rect.MidX()};
        }
        return std::nullopt;
    }

    if (!page_) return std::nullopt;
    const int count = std::min(static_cast<int>(page_->Items.size()), capacity);
    for (int i = 0; i < count; i++) {
        const CGRect rect = ItemThumbnail(i, canvas);
        if (!Contains(rect, point)) continue;
        const auto index = static_cast<std::size_t>(i);
        const auto& item = page_->Items[index];
        if (kind_ == BuildCatalogPage::CatalogKind::Water && !item.Guid) {
            const UIImage& preview = item.Id == 65535 ? poolPopupPreview_ : waterPopupPreview_;
            return Popup{OriginalCatalogPopup::Item{item.Name, item.Price, item.Description, {}}, whole(preview),
                         rect.MidX()};
        }
        const UIImage preview = index < previews_.size() ? previews_[index] : UIImage{};
        const UIImage icon = index < icons_.size() ? icons_[index] : UIImage{};
        return Popup{OriginalCatalogPopup::Item{item.Name, item.Price, item.Description, {},
                                                kind_ == BuildCatalogPage::CatalogKind::Floor && !item.Guid},
                     CatalogIcon(preview.Texture ? preview : icon, preview.Texture ? item.Preview : item.Icon, unknown_),
                     rect.MidX()};
    }
    return std::nullopt;
}

std::vector<UIPart> OriginalBuildOverlay::Parts(CGSize canvas, std::optional<int> budget,
                                                std::optional<std::uint32_t> selectedObject, bool canUndo,
                                                bool canRedo) {
    EnsureArt();
    const double top = canvas.Height - 183;
    std::vector<UIPart> result{{universal_, {0, top, universal_.Size.Width, universal_.Size.Height}},
                               {patch_, {113, top + 51, patch_.Size.Width, patch_.Size.Height}}};
    const auto hovers = [this](const CGRect& rect) { return hoveredPoint_ && Contains(rect, *hoveredPoint_); };
    const auto frameState = [](float state) { return Base::Vector4{state / 4, 0, 0.25f, 1}; };

    int selectedTool = FloorTool;
    if (terrainMode_) {
        selectedTool = 0;
    } else if (objectTool_) {
        selectedTool = OriginalBuildObjectToolExtensions::ButtonIndex(*objectTool_);
    } else {
        switch (kind_) {
            case BuildCatalogPage::CatalogKind::Floor: selectedTool = FloorTool; break;
            case BuildCatalogPage::CatalogKind::Wall: selectedTool = WallpaperTool; break;
            case BuildCatalogPage::CatalogKind::Water: selectedTool = 1; break;
            case BuildCatalogPage::CatalogKind::Roof: selectedTool = 10; break;
            case BuildCatalogPage::CatalogKind::Foundation: selectedTool = -1; break;
            default: selectedTool = WallTool; break;
        }
    }
    for (int index = 0; index < static_cast<int>(buttons_.size()); index++) {
        const CGRect rect = ToolRect(index, canvas);
        const float x = index == selectedTool ? 0.25f : hovers(rect) ? 0.50f : 0.0f;
        result.push_back({buttons_[static_cast<std::size_t>(index)], rect, {x, 0, 0.25f, 1}});
    }
    {
        const CGRect rect = FoundationToolRect(canvas);
        const float x = ShowsFoundationPanel() ? 0.25f : hovers(rect) ? 0.50f : 0.0f;
        result.push_back({foundationTool_, rect, {x, 0, 0.25f, 1}});
    }

    if (ShowsFoundationPanel()) {
        for (int index = 0; index < static_cast<int>(foundationHeightButtons_.size()); index++) {
            const CGRect rect = FoundationHeightButton(index, canvas);
            const bool chosen = !FoundationHeightless() && FoundationHeightIndex == index;
            const bool hovered = !FoundationHeightless() && hovers(rect);
            const auto art = FoundationHeightless() ? RoofShapeIconArt::ButtonState::Disabled
                             : chosen               ? RoofShapeIconArt::ButtonState::Selected
                                                    : RoofShapeIconArt::ButtonState::Normal;
            result.push_back({frame_, rect, frameState(chosen ? 1.0f : hovered ? 2.0f : 0.0f)});
            result.push_back({foundationHeightButtons_[static_cast<std::size_t>(index)][static_cast<std::size_t>(art)],
                              {rect.MinX() + 4, rect.MinY() + 4, 36, 36}});
        }
        for (int index = 0; index < static_cast<int>(foundationIcons_.size()); index++) {
            const CGRect rect = FoundationModeTile(index, canvas);
            const float state = FoundationModeIndex == index ? 1.0f : hovers(rect) ? 2.0f : 0.0f;
            result.push_back({frame_, rect, frameState(state)});
            result.push_back({foundationIcons_[static_cast<std::size_t>(index)], {rect.MinX() + 4, rect.MinY() + 4, 36, 36}});
        }
    }

    for (int index = 0; index < 2; index++) {
        const UIImage& image = history_[static_cast<std::size_t>(index)];
        const bool enabled = index == 0 ? canUndo : canRedo;
        const CGRect rect = Layout::HistoryControl(index, canvas, image.Size);
        const float x = !enabled ? 0.75f : hovers(rect) ? 0.50f : 0.0f;
        result.push_back({image, rect, {x, 0, 0.25f, 1}});
    }

    if (ShowsRoofPanel()) {
        for (int index = 0; index < 4; index++) {
            const CGRect rect = RoofPitchControl(index, canvas);
            const float x = IsRoofPitchSelected(index) ? 0.25f : hovers(rect) ? 0.50f : 0.0f;
            result.push_back({roofPitchButtons_[static_cast<std::size_t>(index)], rect, {x, 0, 0.25f, 1}});
        }
        for (int index = 0; index < static_cast<int>(roofShapeIcons_.size()); index++) {
            const CGRect rect = RoofShapeTile(index, canvas);
            const float x = IsRoofShapeChosen(index) ? 0.25f : hovers(rect) ? 0.50f : 0.0f;
            result.push_back({roofPatternTemplate_, rect, {x, 0, 0.25f, 1}});
            result.push_back({roofShapeIcons_[static_cast<std::size_t>(index)], {rect.MinX() + 4, rect.MinY() + 4, 36, 36}});
        }
        const CGRect rect = RoofTrimTile(canvas);
        result.push_back({roofPatternTemplate_, rect, {hovers(rect) ? 0.50f : 0.0f, 0, 0.25f, 1}});
        result.push_back({roofTrimIcons_[static_cast<std::size_t>(SelectedRoofTrimChoice())],
                          {rect.MinX() + 4, rect.MinY() + 4, 36, 36}});
    }

    const int capacity = VisibleCapacity(canvas);
    const auto arrows = [&](const auto& page) {
        for (const bool forward : {false, true}) {
            const bool enabled = forward ? page.NextOffset(capacity).has_value() : page.Offset > 0;
            const CGRect rect = ArrowRect(forward, canvas);
            const float x = !enabled ? 0.75f : hovers(rect) ? 0.50f : 0.0f;
            result.push_back({forward ? next_ : previous_, rect, {x, 0, 0.25f, 1}});
        }
    };
    const auto priceAt = [&](const CGRect& rect, int price) -> std::optional<UIPart> {
        const auto tip = PriceTooltip(price, budget && price > *budget);
        if (!tip.Texture) return std::nullopt;
        return UIPart{tip, {rect.MinX(), rect.MaxY() - tip.Size.Height, tip.Size.Width, tip.Size.Height}};
    };

    if (objectPage_) {
        std::optional<UIPart> hoveredPrice;
        const auto& page = *objectPage_;
        const int count = std::min(static_cast<int>(page.Items.size()), capacity);
        for (int index = 0; index < count; index++) {
            const auto i = static_cast<std::size_t>(index);
            const auto& item = page.Items[i];
            const CGRect rect = ItemThumbnail(index, canvas);
            const std::optional<std::uint32_t> target =
                ShowsRoofPanel() ? dormerWindow_ : (selectedObject ? selectedObject : selectedObjectGuid_);
            const bool chosen = target && item.Guid == *target;
            const bool hovered = hovers(rect);
            if (ShowsRoofPanel()) {
                const float x = chosen ? 0.25f : hovered ? 0.50f : 0.0f;
                result.push_back({roofPatternTemplate_, rect, {x, 0, 0.25f, 1}});
                result.push_back(FitThumbnail(IconAt(i, item.Icon, chosen || hovered),
                                              {rect.MinX() + 4, rect.MinY() + 4, 36, 36}));
            } else {
                result.push_back({frame_, rect, frameState(chosen ? 1.0f : hovered ? 2.0f : 0.0f)});
                result.push_back(FitThumbnail(IconAt(i, item.Icon, chosen || hovered), rect));
            }
            if (hovered && objectTool_ != OriginalBuildObjectTool::Hand)
                if (const auto price = priceAt(rect, item.Price)) hoveredPrice = price;
        }
        if (hoveredPrice) result.push_back(*hoveredPrice);
        arrows(page);
    }

    if (terrainMode_) {
        std::optional<UIPart> hoveredPrice;
        for (int index = 0; index < 4; index++) {
            const auto mode = TerrainModes[index].Mode;
            const CGRect slot = Layout::Thumbnail(index, canvas);
            const UIImage& icon = terrainModeIcons_[static_cast<std::size_t>(index)];
            const CGSize frameSize{icon.Size.Width / 4.0, icon.Size.Height};
            const CGRect rect{slot.MinX() + std::floor((slot.Width - frameSize.Width) / 2.0),
                              slot.MinY() + std::floor((slot.Height - frameSize.Height) / 2.0), frameSize.Width,
                              frameSize.Height};
            const bool chosen = mode == *terrainMode_, hovered = hovers(slot);
            result.push_back({icon, rect, {chosen ? 0.25f : hovered ? 0.50f : 0.0f, 0, 0.25f, 1}});
            if (hovered) {
                const auto info = strings_.TerrainCatalogItem(mode);
                if (const auto price = priceAt(slot, info.Price)) hoveredPrice = price;
            }
        }
        if (hoveredPrice) result.push_back(*hoveredPrice);
    }

    if (page_) {
        std::optional<UIPart> hoveredPrice;
        const auto& page = *page_;
        const int count = std::min(static_cast<int>(page.Items.size()), capacity);
        for (int index = 0; index < count; index++) {
            const auto i = static_cast<std::size_t>(index);
            const auto& item = page.Items[i];
            const CGRect rect = ItemThumbnail(index, canvas);
            const bool chosen = item.Guid ? (selectedObjectGuid_ ? selectedObjectGuid_ : selectedObject) == item.Guid
                                          : selected_ && item.Id == *selected_;
            const bool hovered = hovers(rect);
            if (ShowsRoofPanel()) {
                const float x = chosen ? 0.25f : hovered ? 0.50f : 0.0f;
                result.push_back({roofPatternTemplate_, rect, {x, 0, 0.25f, 1}});
                if (i < icons_.size() && icons_[i].Texture && icons_[i].Size.Width > 0 && icons_[i].Size.Height > 0) {
                    const UIImage& image = icons_[i];
                    const double w = std::min(36.0, image.Size.Width), h = std::min(36.0, image.Size.Height);
                    const double ox = 4.0 + std::floor((36.0 - w) / 2.0), oy = 4.0 + std::floor((36.0 - h) / 2.0);
                    result.push_back({image,
                                      {rect.MinX() + ox, rect.MinY() + oy, w, h},
                                      {0, 0, static_cast<float>(w / image.Size.Width),
                                       static_cast<float>(h / image.Size.Height)}});
                }
            } else if (kind_ == BuildCatalogPage::CatalogKind::Water && !item.Guid) {
                const UIImage& sheet = item.Id == 65535 ? poolToolIcon_ : waterToolIcon_;
                result.push_back({sheet, rect, {chosen ? 0.25f : hovered ? 0.50f : 0.0f, 0, 0.25f, 1}});
            } else {
                result.push_back({frame_, rect, frameState(chosen ? 1.0f : hovered ? 2.0f : 0.0f)});
                result.push_back(FitThumbnail(IconAt(i, item.Icon, chosen || hovered), rect));
            }
            if (hovered && !ShowsRoofPanel())
                if (const auto price = priceAt(rect, item.Price)) hoveredPrice = price;
        }
        if (hoveredPrice) result.push_back(*hoveredPrice);
        arrows(page);
    }
    return result;
}

}  // namespace SimsSDL
