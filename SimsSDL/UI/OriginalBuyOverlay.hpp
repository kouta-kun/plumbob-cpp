#pragma once

// OriginalBuyOverlay.cs: the catalog in place of the live panel. What is held is LiveController's BuySelection, not a
// member here, so Parts takes it and the methods that change the page do not cancel it. Plugin tabs and UpdateStatus
// (which nothing reads) are left out.
#include <array>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsSDL/Core/CatalogAndPlacementModels.hpp"
#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/UI/OriginalCatalogPopup.hpp"
#include "SimsSDL/UI/OriginalUIStrings.hpp"
#include "SimsSDL/UI/UIDraw.hpp"

namespace SimsSDL {

// OriginalBuildOverlay.Icon and .Fit, which the build catalog shares. An image without a texture stands for null.
UIPart CatalogIcon(const UIImage& image, const std::optional<GameplayPanelState::Image>& iconSpec,
                   const UIImage& unknown, bool highlighted = false);
// The thumbnail file beside the scene; an image without a texture if none is named. Throws ContentError.
UIImage LoadCatalogThumbnail(const std::optional<GameplayPanelState::Image>& image, const std::string& root);
UIPart FitThumbnail(const UIPart& icon, const CGRect& rect);

class OriginalBuyOverlay {
public:
    struct Action {
        enum class Kind { Category, FunctionCategory, FunctionSubsort, FunctionBack, Room, SubSort, Back, Page, Select };
        Kind What = Kind::Category;
        int Value = 0;  // the category, button index or offset
        std::uint32_t Guid = 0;
    };
    struct Popup {
        OriginalCatalogPopup::Item Item;
        UIPart Icon;
        double AnchorMidX = 0;
    };

    OriginalBuyOverlay(const GameContent& content, const SimsBitmapFont& font, const OriginalUIStrings& strings);

    const std::optional<BuyCatalogPage>& Page() const { return page_; }
    const BuyCatalogPage::Item* Item(std::uint32_t guid) const;
    int Category() const { return category_; }
    bool RoomMode() const { return roomMode_; }
    int Room() const { return room_; }
    bool SubSorting() const { return subSorting_; }
    bool FunctionSubSorting() const { return functionSubSorting_; }
    int FunctionSubsort() const { return functionSubsort_; }

    void ToggleMode();
    void ClearRoom(int room);
    void ClearSubSort(int subSort);
    void LeaveSubSort();
    void ClearCategory(int category);
    void ClearFunctionCategory(int index);
    void ClearFunctionSubsort(int index);
    void LeaveFunctionSubsort();
    // Forgets the panel's own art and price labels; it is read again when next drawn (no C# counterpart).
    void ReleaseArt();
    // Forgets the items.
    void ClearPage();
    // Throws if the page or one of its pictures is no good.
    void Update(BuyCatalogPage page, const std::string& root, bool buildObjects = false);

    std::optional<std::pair<std::string, CGRect>> ToolTipAt(CGPoint point, CGSize canvas) const;
    std::vector<std::pair<std::string, CGRect>> Controls(CGSize canvas) const;
    std::optional<Action> ActionAt(CGPoint point, CGSize canvas) const;
    void Hover(std::optional<CGPoint> point) { hoveredPoint_ = point; }
    std::optional<Popup> PopupAt(CGPoint point, CGSize canvas) const;
    std::vector<UIPart> Parts(CGSize canvas, std::optional<int> budget, std::optional<std::uint32_t> selected);

private:
    CGRect CategoryRect(int index, CGSize canvas) const;
    CGRect BackRect(CGSize canvas) const;
    CGRect ArrowRect(bool forward, CGSize canvas) const;
    bool SubSortEnabled(int index) const;
    bool FunctionSubsortVisible(int index) const;
    bool FunctionSubsortEnabled(int index) const;
    const std::array<std::string_view, 8>& Names() const;
    std::string ButtonTip(int index) const;
    UIImage PriceTooltip(int price, bool unaffordable);

    const SimsBitmapFont tooltipFont_;
    const OriginalUIStrings& strings_;
    const GameContent* content_;
    mutable bool artLoaded_ = false;
    void EnsureArt() const;
    void LoadArt();
    UIImage universal_, patch_, frame_, unknown_, previous_, next_;
    std::array<UIImage, 8> buttons_, roomButtons_, subSortButtons_, backButtons_, functionBackButtons_;
    std::array<std::array<UIImage, 8>, 8> functionSubSortButtons_;

    std::vector<UIImage> icons_, previews_;
    std::map<std::pair<int, bool>, UIImage> priceTips_;
    std::optional<CGPoint> hoveredPoint_;
    std::optional<BuyCatalogPage> page_;
    int category_ = 0, room_ = 0, subSort_ = 0, functionCategory_ = 0, functionSubsort_ = 7;
    bool roomMode_ = false, subSorting_ = false, functionSubSorting_ = false;
};

}  // namespace SimsSDL
