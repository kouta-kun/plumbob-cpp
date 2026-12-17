#pragma once

// OriginalBuildOverlay.cs: the build panel in place of the live one: the tool buttons, undo and redo, and the pages
// of floor patterns, wallpapers, walls and fences, and doors, windows and the other objects. What is held when an
// object is chosen is LiveController's BuySelection. Left out until the later blocks: terrain, water, roofs and
// foundations (their buttons are drawn as disabled), and the vector art.
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsSDL/Core/CatalogAndPlacementModels.hpp"
#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/UI/OriginalBuyOverlay.hpp"
#include "SimsSDL/UI/OriginalCatalogPopup.hpp"
#include "SimsSDL/UI/OriginalUIStrings.hpp"
#include "SimsSDL/UI/UIDraw.hpp"

namespace SimsSDL {

class OriginalBuildOverlay {
public:
    struct Action {
        enum class Kind { Page, Select, Kind, ObjectTool, SelectObject, History };
        Kind What = Kind::Page;
        int Offset = 0;                                                       // Page
        std::uint16_t Id = 0;                                                 // Select
        BuildCatalogPage::CatalogKind Catalog = BuildCatalogPage::CatalogKind::Floor;  // Kind
        OriginalBuildObjectTool Tool = OriginalBuildObjectTool::Hand;         // ObjectTool
        std::uint32_t Guid = 0;                                               // SelectObject
        bool Undo = false;                                                    // History
    };
    struct Popup {
        OriginalCatalogPopup::Item Item;
        UIPart Icon;
        double AnchorMidX = 0;
    };

    OriginalBuildOverlay(const GameContent& content, const SimsBitmapFont& font, const OriginalUIStrings& strings);

    const std::optional<OriginalBuildObjectTool>& ObjectTool() const { return objectTool_; }
    BuildCatalogPage::CatalogKind Kind() const { return kind_; }
    const std::optional<BuildCatalogPage>& Page() const { return page_; }
    const std::optional<BuyCatalogPage>& ObjectPage() const { return objectPage_; }
    const std::optional<std::uint16_t>& Selected() const { return selected_; }
    const std::optional<std::uint32_t>& SelectedObjectGUID() const { return selectedObjectGuid_; }
    // The chosen pattern's item; none for an object.
    const BuildCatalogPage::Item* SelectedItem() const;

    void Hover(std::optional<CGPoint> point) { hoveredPoint_ = point; }
    void ClearHover() { hoveredPoint_.reset(); }
    // Forgets the items.
    void Clear();
    void ChangeKind(BuildCatalogPage::CatalogKind kind);
    void ChangeObjectTool(OriginalBuildObjectTool tool);
    void CancelSelection();
    void Choose(std::uint16_t id);
    void ChooseObject(std::uint32_t guid);
    // Throw if the page or one of its pictures is no good.
    void Update(BuildCatalogPage page, const std::string& root);
    void UpdateObjects(BuyCatalogPage page, const std::string& root);

    int VisibleCapacity(CGSize canvas) const { return OriginalBuildLayout::Capacity(canvas); }
    std::optional<std::pair<std::string, CGRect>> ToolTipAt(CGPoint point, CGSize canvas, bool canUndo,
                                                            bool canRedo) const;
    std::vector<std::pair<std::string, CGRect>> Controls(CGSize canvas) const;
    std::optional<Action> ActionAt(CGPoint point, CGSize canvas) const;
    std::optional<Popup> PopupAt(CGPoint point, CGSize canvas) const;
    std::vector<UIPart> Parts(CGSize canvas, std::optional<int> budget, std::optional<std::uint32_t> selectedObject,
                              bool canUndo, bool canRedo);

private:
    CGRect ToolRect(int index, CGSize canvas) const;
    CGRect ArrowRect(bool forward, CGSize canvas) const;
    UIPart IconAt(std::size_t index, const std::optional<GameplayPanelState::Image>& spec, bool highlighted) const;
    UIImage PriceTooltip(int price, bool unaffordable);
    // The tools that work so far: the others are drawn disabled.
    static bool Enabled(int index);

    const SimsBitmapFont tooltipFont_;
    const OriginalUIStrings& strings_;
    UIImage universal_, patch_, frame_, unknown_, previous_, next_;
    std::vector<UIImage> buttons_;
    std::array<UIImage, 2> history_;

    std::vector<UIImage> icons_, previews_;
    std::map<std::pair<int, bool>, UIImage> priceTips_;
    std::optional<CGPoint> hoveredPoint_;
    std::optional<OriginalBuildObjectTool> objectTool_;
    std::optional<BuyCatalogPage> objectPage_;
    BuildCatalogPage::CatalogKind kind_ = BuildCatalogPage::CatalogKind::Floor;
    std::optional<BuildCatalogPage> page_;
    std::optional<std::uint16_t> selected_;
    std::optional<std::uint32_t> selectedObjectGuid_;
};

}  // namespace SimsSDL
