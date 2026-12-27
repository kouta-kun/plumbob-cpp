#include "SimsSDL/UI/OriginalBuyOverlay.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>

#include "Base/File.hpp"
#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/Core/PlacementTooltip.hpp"
#include "SimsSimulation/CatalogPictures.hpp"

namespace SimsSDL {

namespace Layout = OriginalBuyLayout;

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

UIImage Thumbnail(const GameplayPanelState::Image& image, int width, int height, const Base::Bytes& rgba, bool alpha) {
    if (width <= 0 || height <= 0 || width > 512 || height > 512 || width % image.Columns != 0 ||
        height % image.Rows != 0)
        throw ContentError("Invalid catalog thumbnail dimensions");
    return CreateImage(width, height, rgba, !alpha, false, alpha);
}

// An empty image stands for one that is not there.
UIImage LoadThumbnail(const std::optional<GameplayPanelState::Image>& image, const std::string& root) {
    if (!image) return {};
    if (image->Columns <= 0 || image->Rows <= 0) throw ContentError("Invalid catalog thumbnail dimensions");
    if (auto made = SimsSimulation::CatalogPictures::Read(image->File))
    {
        auto ready = DecodeImage(std::move(made->Gs));
        const int width = static_cast<int>(ready.Size.Width), height = static_cast<int>(ready.Size.Height);
        if (width > 512 || height > 512 || width % image->Columns != 0 || height % image->Rows != 0)
            throw ContentError("Invalid catalog thumbnail dimensions");
        return ready;
    }
    const std::filesystem::path file(image->File);
    if (image->File.empty() || file.filename() != file)
        throw ContentError("Catalog thumbnail escapes scene directory or exceeds size limit");
    const auto path = (std::filesystem::path(root) / file).string();
    if (std::filesystem::file_size(path) > 4u * 1024 * 1024)
        throw ContentError("Catalog thumbnail escapes scene directory or exceeds size limit");
    const SimsBitmap bitmap(Base::ReadAllBytes(path));
    return Thumbnail(*image, bitmap.Width(), bitmap.Height(), bitmap.Rgba(), bitmap.HasAlpha());
}

double FrameWidth(const UIImage& image) { return image.Size.Width / 4.0; }

}  // namespace

UIImage LoadCatalogThumbnail(const std::optional<GameplayPanelState::Image>& image, const std::string& root) {
    return LoadThumbnail(image, root);
}

UIPart CatalogIcon(const UIImage& image, const std::optional<GameplayPanelState::Image>& iconSpec,
                   const UIImage& unknown, bool highlighted) {
    const bool known = static_cast<bool>(image.Texture);
    const int columns = std::max(1, !known ? 2 : iconSpec ? iconSpec->Columns : 1);
    const int rows = std::max(1, !known ? 1 : iconSpec ? iconSpec->Rows : 1);
    const UIImage& chosen = known ? image : unknown;
    const float column = columns > 1 && highlighted ? 1.0f : 0.0f;
    return {chosen,
            {0, 0, chosen.Size.Width / columns, chosen.Size.Height / rows},
            {column / static_cast<float>(columns), 0, 1.0f / static_cast<float>(columns),
             1.0f / static_cast<float>(rows)}};
}

UIPart FitThumbnail(const UIPart& icon, const CGRect& rect) {
    const CGSize size = icon.Rect.Size();
    if (size.Width <= 0 || size.Height <= 0) return {icon.Image, rect, icon.UV};
    const double scale = std::min(1.0, std::min(OriginalBuildLayout::ThumbnailInner / size.Width,
                                                OriginalBuildLayout::ThumbnailInner / size.Height));
    const double w = std::max(1.0, std::floor(size.Width * scale)), h = std::max(1.0, std::floor(size.Height * scale));
    return {icon.Image,
            {rect.X + std::floor((rect.Width - w) / 2.0), rect.Y + std::floor((rect.Height - h) / 2.0), w, h},
            icon.UV};
}

OriginalBuyOverlay::OriginalBuyOverlay(const GameContent& content, const SimsBitmapFont& font,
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

// The art is loaded when the overlay is first used: it is only drawn in buy mode.
void OriginalBuyOverlay::EnsureArt() const {
    if (!artLoaded_) const_cast<OriginalBuyOverlay*>(this)->LoadArt();
}

void OriginalBuyOverlay::LoadArt() {
    artLoaded_ = true;
    const GameContent& content = *content_;
    const auto load = [&](const std::string& path) {
        return DecodeImage(content.Read("UIGraphics/cpanel/" + path));
    };
    universal_ = DecodeTarga(content.Read("UIGraphics/cpanel/Backgrounds/UniversalBack.tga"));
    patch_ = load("Backgrounds/BuyPatch.bmp");

    for (std::size_t i = 0; i < 8; i++) {
        const std::string category(Layout::Categories[i]), room(Layout::RoomNames[i]);
        buttons_[i] = load("Catalog/BuyF" + category + ".bmp");
        roomButtons_[i] = load("Catalog/BuyR" + room + ".bmp");
        subSortButtons_[i] = load("Catalog/SubSortIcons/RoomSubsort/BuySubSortRoom" +
                                  std::string(Layout::RoomSubSortNames[i]) + ".bmp");
        backButtons_[i] = load("Catalog/BackButtons/BackR" + room + ".bmp");
        functionBackButtons_[i] = load("Catalog/BackButtons/BackF" + category + ".bmp");
    }
    const auto other = load("Catalog/SubSortIcons/BuySubSortOther.bmp");
    const auto all = load("Catalog/SubSortIcons/BuySubSortAll.bmp");
    constexpr std::array<const char*, 4> Sorts{"One", "Two", "Three", "Four"};
    for (std::size_t index = 0; index < 8; index++) {
        const std::string folder = index == 7 ? "Miscellaneous" : std::string(Layout::Categories[index]);
        auto& images = functionSubSortButtons_[index];
        for (std::size_t sort = 0; sort < Sorts.size(); sort++)
            images[sort] = load("Catalog/SubSortIcons/" + folder + "/BuySubSort" + Sorts[sort] + ".bmp");
        if (index == 7) {
            images[4] = load("Catalog/SubSortIcons/Miscellaneous/BuySubSortPets.bmp");
            images[5] = load("Catalog/SubSortIcons/Miscellaneous/BuySubSortMagic.bmp");
        } else {
            images[4] = images[0];
            images[5] = images[1];
        }
        images[6] = other;
        images[7] = all;
    }
    frame_ = load("Catalog/ThumbTemplate.bmp");
    unknown_ = load("CatalogUnknown.bmp");
    previous_ = load("Buttons/ScrollLeftBuy.bmp");
    next_ = load("Buttons/ScrollRight.bmp");
}

void OriginalBuyOverlay::ReleaseArt() {
    artLoaded_ = false;
    universal_ = patch_ = frame_ = unknown_ = previous_ = next_ = {};
    buttons_ = roomButtons_ = subSortButtons_ = backButtons_ = functionBackButtons_ = {};
    functionSubSortButtons_ = {};
    priceTips_.clear();
}

const BuyCatalogPage::Item* OriginalBuyOverlay::Item(std::uint32_t guid) const {
    if (page_)
        for (const auto& item : page_->Items)
            if (item.Guid == guid) return &item;
    return nullptr;
}

void OriginalBuyOverlay::ClearPage() {
    page_.reset();
    icons_.clear();
    previews_.clear();
}

void OriginalBuyOverlay::ToggleMode() {
    roomMode_ = !roomMode_;
    subSorting_ = false;
    functionSubSorting_ = false;
    category_ = roomMode_ ? -1 : Layout::EngineCategories[0];
    room_ = 0;
    ClearPage();
}

void OriginalBuyOverlay::ClearRoom(int room) {
    functionSubSorting_ = false;
    room_ = room;
    subSorting_ = true;
    subSort_ = 0;
    category_ = Layout::EngineCategories[0];
    ClearPage();
}

void OriginalBuyOverlay::ClearSubSort(int subSort) {
    subSort_ = subSort;
    category_ = Layout::EngineCategories[static_cast<std::size_t>(subSort)];
    ClearPage();
}

void OriginalBuyOverlay::LeaveSubSort() {
    subSorting_ = false;
    category_ = -1;
    ClearPage();
}

void OriginalBuyOverlay::ClearCategory(int category) {
    roomMode_ = false;
    subSorting_ = false;
    functionSubSorting_ = false;
    category_ = category;
    ClearPage();
}

void OriginalBuyOverlay::ClearFunctionCategory(int index) {
    roomMode_ = false;
    subSorting_ = false;
    functionSubSorting_ = true;
    functionCategory_ = index;
    category_ = Layout::EngineCategories[static_cast<std::size_t>(index)];
    functionSubsort_ = 7;
    ClearPage();
}

void OriginalBuyOverlay::ClearFunctionSubsort(int index) {
    functionSubsort_ = index;
    ClearPage();
}

void OriginalBuyOverlay::LeaveFunctionSubsort() {
    functionSubSorting_ = false;
    ClearPage();
}

void OriginalBuyOverlay::Update(BuyCatalogPage page, const std::string& root, bool buildObjects) {
    page.Validate(buildObjects);
    std::vector<UIImage> icons, previews;
    for (const auto& item : page.Items) {
        icons.push_back(LoadThumbnail(item.Icon, root));
        previews.push_back(LoadThumbnail(item.Preview, root));
    }
    category_ = page.Category;
    if (page.Room) room_ = *page.Room;
    if (page.Subsort) functionSubsort_ = *page.Subsort;
    page_ = std::move(page);
    icons_ = std::move(icons);
    previews_ = std::move(previews);
}

CGRect OriginalBuyOverlay::CategoryRect(int index, CGSize canvas) const {
    EnsureArt();
    const auto i = static_cast<std::size_t>(index);
    const UIImage& image = functionSubSorting_ ? functionSubSortButtons_[static_cast<std::size_t>(functionCategory_)][i]
                           : subSorting_       ? subSortButtons_[i]
                           : roomMode_         ? roomButtons_[i]
                                               : buttons_[i];
    const CGPoint position = functionSubSorting_ ? Layout::FunctionSubsortPositions[i]
                             : subSorting_       ? Layout::RoomSubSortPositions[i]
                             : roomMode_         ? Layout::RoomPositions[i]
                                                 : Layout::Positions[i];
    return {position.X, position.Y + canvas.Height - 150, FrameWidth(image), image.Size.Height};
}

CGRect OriginalBuyOverlay::BackRect(CGSize canvas) const {
    EnsureArt();
    const UIImage& image = functionSubSorting_ ? functionBackButtons_[static_cast<std::size_t>(functionCategory_)]
                                               : backButtons_[static_cast<std::size_t>(room_)];
    return {Layout::RoomBackPosition.X, Layout::RoomBackPosition.Y + canvas.Height - 150, FrameWidth(image),
            image.Size.Height};
}

CGRect OriginalBuyOverlay::ArrowRect(bool forward, CGSize canvas) const {
    EnsureArt();
    const UIImage& image = forward ? next_ : previous_;
    return Layout::Arrow(forward, {FrameWidth(image), image.Size.Height}, canvas);
}

bool OriginalBuyOverlay::SubSortEnabled(int index) const {
    if (!page_ || !page_->FunctionCounts || page_->FunctionCounts->size() != 8) return true;
    return (*page_->FunctionCounts)[static_cast<std::size_t>(
               Layout::EngineCategories[static_cast<std::size_t>(index)])] > 0;
}

bool OriginalBuyOverlay::FunctionSubsortVisible(int index) const {
    return (index >= 0 && index <= 3) || index >= 6 || functionCategory_ == 7;
}

bool OriginalBuyOverlay::FunctionSubsortEnabled(int index) const {
    if (!page_ || !page_->FunctionSubsortCounts || page_->FunctionSubsortCounts->size() != 8) return true;
    return (*page_->FunctionSubsortCounts)[static_cast<std::size_t>(index)] > 0;
}

const std::array<std::string_view, 8>& OriginalBuyOverlay::Names() const {
    return functionSubSorting_ ? Layout::FunctionSubsortNames
           : subSorting_       ? Layout::RoomSubSortNames
           : roomMode_         ? Layout::RoomNames
                               : Layout::Categories;
}

std::string OriginalBuyOverlay::ButtonTip(int index) const {
    const auto fallback = Names()[static_cast<std::size_t>(index)];
    return functionSubSorting_ ? strings_.CatalogFunctionSubsortTip(functionCategory_, index, fallback)
                               : strings_.CatalogCategoryTip(index, roomMode_ && !subSorting_, fallback);
}

std::optional<std::pair<std::string, CGRect>> OriginalBuyOverlay::ToolTipAt(CGPoint point, CGSize canvas) const {
    if (subSorting_ || functionSubSorting_) {
        const CGRect back = BackRect(canvas);
        if (Contains(back, point)) return std::pair{strings_.CatalogBackTip("Back"), back};
    }
    for (int index = 0; index < 8; index++) {
        if (functionSubSorting_ && !FunctionSubsortVisible(index)) continue;
        const CGRect rect = CategoryRect(index, canvas);
        if (!Contains(rect, point)) continue;
        if (functionSubSorting_ && !FunctionSubsortEnabled(index)) return std::nullopt;
        if (subSorting_ && !SubSortEnabled(index)) return std::nullopt;
        return std::pair{ButtonTip(index), rect};
    }
    if (page_) {
        const CGRect previous = ArrowRect(false, canvas);
        if (page_->Offset > 0 && Contains(previous, point))
            return std::pair{strings_.PeoplePageTip(0, "Previous catalog page"), previous};
        const CGRect next = ArrowRect(true, canvas);
        if (page_->NextOffset(Layout::Capacity(canvas)) && Contains(next, point))
            return std::pair{strings_.PeoplePageTip(1, "Next catalog page"), next};
    }
    return std::nullopt;
}

std::vector<std::pair<std::string, CGRect>> OriginalBuyOverlay::Controls(CGSize canvas) const {
    std::vector<std::pair<std::string, CGRect>> controls;
    for (int index = 0; index < 8; index++) {
        if (functionSubSorting_ && !FunctionSubsortVisible(index)) continue;
        const CGRect rect = CategoryRect(index, canvas);
        const std::string fallback(Names()[static_cast<std::size_t>(index)]);
        const auto tip = ButtonTip(index);
        controls.emplace_back(fallback, rect);
        if (tip != fallback) controls.emplace_back(tip, rect);
        controls.emplace_back("Buy: " + fallback, rect);
    }
    if (subSorting_ || functionSubSorting_) {
        const std::string fallback = functionSubSorting_ ? "Back to function categories" : "Back to rooms";
        const auto tip = strings_.CatalogBackTip(fallback);
        const CGRect rect = BackRect(canvas);
        controls.emplace_back(fallback, rect);
        if (tip != fallback) controls.emplace_back(tip, rect);
    }
    if (page_) {
        const int capacity = Layout::Capacity(canvas);
        const int count = std::min(static_cast<int>(page_->Items.size()), capacity);
        for (int index = 0; index < count; index++) {
            const auto& item = page_->Items[static_cast<std::size_t>(index)];
            controls.emplace_back(item.Name + " \xe2\x80\x94 \xc2\xa7" + std::to_string(item.Price),
                                  Layout::Thumbnail(index, canvas));
        }
        if (page_->Offset > 0) controls.emplace_back("Previous catalog page", ArrowRect(false, canvas));
        if (page_->NextOffset(capacity)) controls.emplace_back("Next catalog page", ArrowRect(true, canvas));
    }
    return controls;
}

std::optional<OriginalBuyOverlay::Action> OriginalBuyOverlay::ActionAt(CGPoint point, CGSize canvas) const {
    using Kind = Action::Kind;
    if ((subSorting_ || functionSubSorting_) && Contains(BackRect(canvas), point))
        return Action{functionSubSorting_ ? Kind::FunctionBack : Kind::Back};
    for (int index = 0; index < 8; index++) {
        if (!Contains(CategoryRect(index, canvas), point)) continue;
        if (functionSubSorting_) {
            if (FunctionSubsortVisible(index) && FunctionSubsortEnabled(index))
                return Action{Kind::FunctionSubsort, index};
            return std::nullopt;
        }
        if (subSorting_) {
            if (SubSortEnabled(index)) return Action{Kind::SubSort, index};
            return std::nullopt;
        }
        return Action{roomMode_ ? Kind::Room : Kind::FunctionCategory, index};
    }
    if (!page_) return std::nullopt;

    const int capacity = Layout::Capacity(canvas);
    if (page_->Offset > 0 && Contains(ArrowRect(false, canvas), point))
        return Action{Kind::Page, std::max(0, page_->Offset - capacity)};
    if (const auto next = page_->NextOffset(capacity); next && Contains(ArrowRect(true, canvas), point))
        return Action{Kind::Page, *next};
    const int count = std::min(static_cast<int>(page_->Items.size()), capacity);
    for (int index = 0; index < count; index++)
        if (Contains(Layout::Thumbnail(index, canvas), point))
            return Action{Kind::Select, index, page_->Items[static_cast<std::size_t>(index)].Guid};
    return std::nullopt;
}

std::optional<OriginalBuyOverlay::Popup> OriginalBuyOverlay::PopupAt(CGPoint point, CGSize canvas) const {
    EnsureArt();
    if (!page_) return std::nullopt;
    const int count = std::min(static_cast<int>(page_->Items.size()), Layout::Capacity(canvas));
    for (int index = 0; index < count; index++) {
        const CGRect rect = Layout::Thumbnail(index, canvas);
        if (!Contains(rect, point)) continue;
        const auto i = static_cast<std::size_t>(index);
        const auto& item = page_->Items[i];
        const UIImage preview = i < previews_.size() ? previews_[i] : UIImage{};
        const UIImage icon = i < icons_.size() ? icons_[i] : UIImage{};
        return Popup{{item.Name, item.Price, item.Description, item.Ratings.value_or(std::vector<std::string>{})},
                     CatalogIcon(preview.Texture ? preview : icon, preview.Texture ? item.Preview : item.Icon,
                                 unknown_),
                     rect.MidX()};
    }
    return std::nullopt;
}

UIImage OriginalBuyOverlay::PriceTooltip(int price, bool unaffordable) {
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

std::vector<UIPart> OriginalBuyOverlay::Parts(CGSize canvas, std::optional<int> budget,
                                              std::optional<std::uint32_t> selected) {
    EnsureArt();
    const double top = canvas.Height - 150;
    std::vector<UIPart> parts{{universal_, {0, top - 33, universal_.Size.Width, universal_.Size.Height}},
                              {patch_, {64, top - 33 + 35, patch_.Size.Width, patch_.Size.Height}}};
    const auto hovers = [this](const CGRect& rect) { return hoveredPoint_ && Contains(rect, *hoveredPoint_); };

    const auto& displayed = functionSubSorting_ ? functionSubSortButtons_[static_cast<std::size_t>(functionCategory_)]
                            : subSorting_       ? subSortButtons_
                            : roomMode_         ? roomButtons_
                                                : buttons_;
    for (int index = 0; index < 8; index++) {
        if (functionSubSorting_ && !FunctionSubsortVisible(index)) continue;
        const CGRect rect = CategoryRect(index, canvas);
        const float hover = hovers(rect) ? 0.50f : 0.0f;
        const float frame =
            functionSubSorting_ ? (!FunctionSubsortEnabled(index) ? 0.75f
                                   : index == functionSubsort_    ? 0.25f
                                                                  : hover)
            : subSorting_       ? (!SubSortEnabled(index) ? 0.75f : index == subSort_ ? 0.25f : hover)
            : (roomMode_ ? index == room_ && page_.has_value()
                         : Layout::EngineCategories[static_cast<std::size_t>(index)] == category_)
                ? 0.25f
                : hover;
        parts.push_back({displayed[static_cast<std::size_t>(index)], rect, {frame, 0, 0.25f, 1}});
    }

    if (subSorting_ || functionSubSorting_) {
        const UIImage& back = functionSubSorting_ ? functionBackButtons_[static_cast<std::size_t>(functionCategory_)]
                                                  : backButtons_[static_cast<std::size_t>(room_)];
        const CGRect rect = BackRect(canvas);
        parts.push_back({back, rect, {hovers(rect) ? 0.50f : 0.0f, 0, 0.25f, 1}});
    }

    if (!page_) return parts;
    std::optional<UIPart> hoveredPrice;
    const int capacity = Layout::Capacity(canvas);
    const int count = std::min(static_cast<int>(page_->Items.size()), capacity);
    for (int index = 0; index < count; index++) {
        const auto i = static_cast<std::size_t>(index);
        const auto& item = page_->Items[i];
        const CGRect rect = Layout::Thumbnail(index, canvas);
        const bool chosen = selected == item.Guid;
        const bool hovered = hovers(rect);
        const float state = chosen ? 1.0f : hovered ? 2.0f : 0.0f;
        parts.push_back({frame_, rect, {state / 4, 0, 0.25f, 1}});
        parts.push_back(FitThumbnail(
            CatalogIcon(i < icons_.size() ? icons_[i] : UIImage{}, item.Icon, unknown_, chosen || hovered), rect));

        if (hovered) {
            const auto tip = PriceTooltip(item.Price, budget && item.Price > *budget);
            if (tip.Texture)
                hoveredPrice = UIPart{tip, {rect.X, rect.Y + rect.Height - tip.Size.Height, tip.Size.Width,
                                            tip.Size.Height}};
        }
    }
    if (hoveredPrice) parts.push_back(*hoveredPrice);

    for (const bool forward : {false, true}) {
        const bool enabled = forward ? page_->NextOffset(capacity).has_value() : page_->Offset > 0;
        const CGRect rect = ArrowRect(forward, canvas);
        const float column = !enabled ? 0.75f : hovers(rect) ? 0.50f : 0.0f;
        parts.push_back({forward ? next_ : previous_, rect, {column, 0, 0.25f, 1}});
    }
    return parts;
}

}  // namespace SimsSDL
