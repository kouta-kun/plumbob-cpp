#include "SimsSDL/UI/OriginalBuildOverlay.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits>

#include "SimsSDL/Core/PlacementTooltip.hpp"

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

bool OriginalBuildOverlay::Enabled(int index) {
    // Terrain (0), water (1), roofs (10) and foundations wait for block 14.
    return index != 0 && index != 1 && index != 10;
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
      strings_(strings) {
    const auto load = [&](const std::string& path) {
        const SimsBitmap bitmap(content.Read("UIGraphics/cpanel/" + path));
        return CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), true);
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
    kind_ = kind;
}

void OriginalBuildOverlay::ChangeObjectTool(OriginalBuildObjectTool tool) {
    Clear();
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
    objectPage_.reset();
    page_ = std::move(page);
    icons_ = std::move(icons);
    previews_ = std::move(previews);

    if (selected_ && !SelectedItem()) selected_.reset();
    if (selectedObjectGuid_ &&
        std::none_of(page_->Items.begin(), page_->Items.end(),
                     [&](const auto& item) { return item.Guid == selectedObjectGuid_; }))
        selectedObjectGuid_.reset();
    if (kind_ == BuildCatalogPage::CatalogKind::WallStyle && !selected_ && !selectedObjectGuid_)
        for (const auto& item : page_->Items)
            if (!item.Guid && item.Id == 1) {
                selected_ = item.Id;
                break;
            }
}

void OriginalBuildOverlay::UpdateObjects(BuyCatalogPage page, const std::string& root) {
    page.Validate(true);
    const auto tool = (page.Category >= 8 && page.Category <= 12)
                          ? OriginalBuildObjectToolExtensions::CatalogTool(page.Category)
                          : std::nullopt;
    if (!tool) throw ContentError("Unknown build object category");
    std::vector<UIImage> icons, previews;
    for (const auto& item : page.Items) {
        icons.push_back(LoadCatalogThumbnail(item.Icon, root));
        previews.push_back(LoadCatalogThumbnail(item.Preview, root));
    }
    Clear();
    objectTool_ = tool;
    objectPage_ = std::move(page);
    icons_ = std::move(icons);
    previews_ = std::move(previews);
}

CGRect OriginalBuildOverlay::ToolRect(int index, CGSize canvas) const {
    const auto i = static_cast<std::size_t>(index);
    return CGRect{Layout::Positions[i].X, Layout::Positions[i].Y, buttons_[i].Size.Width / 4.0, buttons_[i].Size.Height}
        .OffsetBy(0, canvas.Height - 100);
}

CGRect OriginalBuildOverlay::ArrowRect(bool forward, CGSize canvas) const {
    const UIImage& image = forward ? next_ : previous_;
    return Layout::Arrow(forward, {image.Size.Width / 4.0, image.Size.Height}, canvas);
}

UIPart OriginalBuildOverlay::IconAt(std::size_t index, const std::optional<GameplayPanelState::Image>& spec,
                                    bool highlighted) const {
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

std::optional<std::pair<std::string, CGRect>> OriginalBuildOverlay::ToolTipAt(CGPoint point, CGSize canvas,
                                                                              bool canUndo, bool canRedo) const {
    const auto nonEmpty = [](const std::string& text, const CGRect& rect) -> std::optional<std::pair<std::string, CGRect>> {
        if (text.find_first_not_of(" \t\r\n") == std::string::npos) return std::nullopt;
        return std::pair{text, rect};
    };
    const std::pair<int, const char*> fixedTools[] = {{0, "Terrain"},          {1, "Water"},   {7, "Floor patterns"},
                                                      {3, "Wallpaper patterns"}, {2, "Walls and fences"}, {10, "Roof"}};
    for (const auto& [index, fallback] : fixedTools)
        if (const CGRect rect = ToolRect(index, canvas); Contains(rect, point))
            return nonEmpty(strings_.BuildToolTip(index, fallback), rect);
    for (const auto tool : OriginalBuildObjectToolExtensions::AllCases) {
        const int index = OriginalBuildObjectToolExtensions::ButtonIndex(tool);
        if (const CGRect rect = ToolRect(index, canvas); Contains(rect, point))
            return nonEmpty(strings_.BuildToolTip(index, OriginalBuildObjectToolExtensions::Label(tool)), rect);
    }

    const CGRect undo = Layout::HistoryControl(0, canvas, history_[0].Size);
    if (canUndo && Contains(undo, point)) return nonEmpty(strings_.BuildToolTip(12, "Undo Last"), undo);
    const CGRect redo = Layout::HistoryControl(1, canvas, history_[1].Size);
    if (canRedo && Contains(redo, point)) return nonEmpty(strings_.BuildToolTip(13, "Redo Last"), redo);

    const int capacity = VisibleCapacity(canvas);
    const int offset = objectPage_ ? objectPage_->Offset : page_ ? page_->Offset : 0;
    const auto next = objectPage_ ? objectPage_->NextOffset(capacity) : page_ ? page_->NextOffset(capacity) : std::nullopt;
    const CGRect previous = ArrowRect(false, canvas);
    if (offset > 0 && Contains(previous, point)) return nonEmpty(strings_.BuildToolTip(14, "Previous Page"), previous);
    const CGRect forward = ArrowRect(true, canvas);
    if (next && Contains(forward, point)) return nonEmpty(strings_.BuildToolTip(15, "Next Page"), forward);
    return std::nullopt;
}

std::vector<std::pair<std::string, CGRect>> OriginalBuildOverlay::Controls(CGSize canvas) const {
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
    result.emplace_back("Undo construction", Layout::HistoryControl(0, canvas, history_[0].Size));
    result.emplace_back("Redo construction", Layout::HistoryControl(1, canvas, history_[1].Size));

    const int capacity = VisibleCapacity(canvas);
    const auto items = [&](const auto& page) {
        const int count = std::min(static_cast<int>(page.Items.size()), capacity);
        for (int i = 0; i < count; i++) {
            const auto& item = page.Items[static_cast<std::size_t>(i)];
            result.emplace_back(item.Name + " \xe2\x80\x94 \xc2\xa7" + std::to_string(item.Price),
                                Layout::Thumbnail(i, canvas));
        }
        if (page.Offset > 0) result.emplace_back("Previous build catalog page", ArrowRect(false, canvas));
        if (page.NextOffset(capacity)) result.emplace_back("Next build catalog page", ArrowRect(true, canvas));
    };
    if (objectPage_)
        items(*objectPage_);
    else if (page_)
        items(*page_);
    return result;
}

std::optional<OriginalBuildOverlay::Action> OriginalBuildOverlay::ActionAt(CGPoint point, CGSize canvas) const {
    using Kind = Action::Kind;
    for (const auto tool : OriginalBuildObjectToolExtensions::AllCases)
        if (Contains(ToolRect(OriginalBuildObjectToolExtensions::ButtonIndex(tool), canvas), point)) {
            Action action;
            action.What = Kind::ObjectTool;
            action.Tool = tool;
            return action;
        }
    const std::pair<int, BuildCatalogPage::CatalogKind> kinds[] = {
        {WallTool, BuildCatalogPage::CatalogKind::WallStyle},
        {FloorTool, BuildCatalogPage::CatalogKind::Floor},
        {WallpaperTool, BuildCatalogPage::CatalogKind::Wall}};
    for (const auto& [index, catalog] : kinds)
        if (Contains(ToolRect(index, canvas), point)) {
            Action action;
            action.What = Kind::Kind;
            action.Catalog = catalog;
            return action;
        }
    for (int index = 0; index < 2; index++)
        if (Contains(Layout::HistoryControl(index, canvas, history_[static_cast<std::size_t>(index)].Size), point)) {
            Action action;
            action.What = Kind::History;
            action.Undo = index == 0;
            return action;
        }
    // The buttons that wait for block 14 take the press and do nothing.
    for (int index : {0, 1, 10})
        if (Contains(ToolRect(index, canvas), point)) return std::nullopt;

    const int capacity = VisibleCapacity(canvas);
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
            if (!Contains(Layout::Thumbnail(i, canvas), point)) continue;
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
    const int capacity = VisibleCapacity(canvas);
    const auto find = [&](const auto& page, bool floorPatterns) -> std::optional<Popup> {
        const int count = std::min(static_cast<int>(page.Items.size()), capacity);
        for (int i = 0; i < count; i++) {
            const CGRect rect = Layout::Thumbnail(i, canvas);
            if (!Contains(rect, point)) continue;
            const auto index = static_cast<std::size_t>(i);
            const auto& item = page.Items[index];
            const UIImage preview = index < previews_.size() ? previews_[index] : UIImage{};
            const UIImage icon = index < icons_.size() ? icons_[index] : UIImage{};
            std::vector<std::string> ratings;
            if constexpr (requires { item.Ratings; }) ratings = item.Ratings.value_or(std::vector<std::string>{});
            bool floorPattern = floorPatterns;
            if constexpr (!std::is_same_v<std::decay_t<decltype(item)>, BuyCatalogPage::Item>)
                floorPattern = floorPattern && !item.Guid;
            else
                floorPattern = false;
            OriginalCatalogPopup::Item card{item.Name, item.Price, item.Description, std::move(ratings), floorPattern};
            return Popup{std::move(card),
                         CatalogIcon(preview.Texture ? preview : icon, preview.Texture ? item.Preview : item.Icon,
                                     unknown_),
                         rect.MidX()};
        }
        return std::nullopt;
    };
    if (objectPage_) return find(*objectPage_, false);
    if (page_) return find(*page_, kind_ == BuildCatalogPage::CatalogKind::Floor);
    return std::nullopt;
}

std::vector<UIPart> OriginalBuildOverlay::Parts(CGSize canvas, std::optional<int> budget,
                                                std::optional<std::uint32_t> selectedObject, bool canUndo,
                                                bool canRedo) {
    const double top = canvas.Height - 183;
    std::vector<UIPart> result{{universal_, {0, top, universal_.Size.Width, universal_.Size.Height}},
                               {patch_, {113, top + 51, patch_.Size.Width, patch_.Size.Height}}};
    const auto hovers = [this](const CGRect& rect) { return hoveredPoint_ && Contains(rect, *hoveredPoint_); };

    int selectedTool = FloorTool;
    if (objectTool_) {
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
        const float x = !Enabled(index) ? 0.75f : index == selectedTool ? 0.25f : hovers(rect) ? 0.50f : 0.0f;
        result.push_back({buttons_[static_cast<std::size_t>(index)], rect, {x, 0, 0.25f, 1}});
    }
    for (int index = 0; index < 2; index++) {
        const UIImage& image = history_[static_cast<std::size_t>(index)];
        const bool enabled = index == 0 ? canUndo : canRedo;
        const CGRect rect = Layout::HistoryControl(index, canvas, image.Size);
        const float x = !enabled ? 0.75f : hovers(rect) ? 0.50f : 0.0f;
        result.push_back({image, rect, {x, 0, 0.25f, 1}});
    }

    const int capacity = VisibleCapacity(canvas);
    const auto listed = [&](const auto& page) {
        std::optional<UIPart> hoveredPrice;
        const int count = std::min(static_cast<int>(page.Items.size()), capacity);
        for (int index = 0; index < count; index++) {
            const auto i = static_cast<std::size_t>(index);
            const auto& item = page.Items[i];
            const CGRect rect = Layout::Thumbnail(index, canvas);
            bool chosen;
            if constexpr (std::is_same_v<std::decay_t<decltype(item)>, BuyCatalogPage::Item>)
                chosen = (selectedObjectGuid_ ? selectedObjectGuid_ : selectedObject) == item.Guid;
            else
                chosen = item.Guid ? (selectedObjectGuid_ ? selectedObjectGuid_ : selectedObject) == item.Guid
                                   : selected_ && item.Id == *selected_;
            const bool hovered = hovers(rect);
            const float state = chosen ? 1.0f : hovered ? 2.0f : 0.0f;
            result.push_back({frame_, rect, {state / 4, 0, 0.25f, 1}});
            result.push_back(FitThumbnail(IconAt(i, item.Icon, chosen || hovered), rect));
            if (hovered && objectTool_ != OriginalBuildObjectTool::Hand) {
                const auto tip = PriceTooltip(item.Price, budget && item.Price > *budget);
                if (tip.Texture)
                    hoveredPrice = UIPart{tip, {rect.X, rect.Y + rect.Height - tip.Size.Height, tip.Size.Width,
                                                tip.Size.Height}};
            }
        }
        if (hoveredPrice) result.push_back(*hoveredPrice);
        for (const bool forward : {false, true}) {
            const bool enabled = forward ? page.NextOffset(capacity).has_value() : page.Offset > 0;
            const CGRect rect = ArrowRect(forward, canvas);
            const float x = !enabled ? 0.75f : hovers(rect) ? 0.50f : 0.0f;
            result.push_back({forward ? next_ : previous_, rect, {x, 0, 0.25f, 1}});
        }
    };
    if (objectPage_) listed(*objectPage_);
    if (page_) listed(*page_);
    return result;
}

}  // namespace SimsSDL
