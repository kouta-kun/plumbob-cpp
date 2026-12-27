#pragma once

// OriginalBuildOverlay.cs: the build panel in place of the live one: the tool buttons, undo and redo, and the pages
// of floor patterns, wallpapers, walls and fences, and doors, windows and the other objects. What is held when an
// object is chosen is LiveController's BuySelection. The roof and foundation tools draw their own small pictures
// (RoofShapeIconArt); the vector art of the HD interface is left out.
#include <array>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsSDL/Core/CatalogAndPlacementModels.hpp"
#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/Core/TerrainBrushRequest.hpp"
#include "SimsSDL/UI/OriginalBuyOverlay.hpp"
#include "SimsSDL/UI/OriginalCatalogPopup.hpp"
#include "SimsSDL/UI/OriginalUIStrings.hpp"
#include "SimsSDL/UI/UIDraw.hpp"

namespace SimsSDL {

class OriginalBuildOverlay {
public:
    struct Action {
        enum class Kind { Page, Select, Kind, ObjectTool, SelectObject, History, Terrain, TerrainMode, RoofPitch,
                          RoofAuto, RoofTrim, RoofDraw, FoundationHeight, FoundationMode };
        Kind What = Kind::Page;
        int Offset = 0;                                                       // Page
        std::uint16_t Id = 0;                                                 // Select
        BuildCatalogPage::CatalogKind Catalog = BuildCatalogPage::CatalogKind::Floor;  // Kind
        OriginalBuildObjectTool Tool = OriginalBuildObjectTool::Hand;         // ObjectTool
        std::uint32_t Guid = 0;                                               // SelectObject
        bool Undo = false;                                                    // History
        TerrainBrushMode Mode = TerrainBrushMode::Raise;                      // TerrainMode
        float Pitch = 0;                                                      // RoofPitch
        int Index = 0;  // RoofAuto: the style; RoofTrim: the choice; RoofDraw: the shape; Foundation*: the index
    };
    struct Popup {
        OriginalCatalogPopup::Item Item;
        UIPart Icon;
        double AnchorMidX = 0;
    };

    OriginalBuildOverlay(const GameContent& content, const SimsBitmapFont& font, const OriginalUIStrings& strings);

    // What the roof and foundation tools have chosen (LiveController changes them).
    float SelectedRoofPitch = 0.66f;
    int SelectedRoofAuto = 0;
    std::optional<std::pair<float, std::optional<int>>> SelectedRoofPiece;  // pitch and trim of the piece picked
    int SelectedRoofTrim = static_cast<int>(SimsEngine::World::LotRoofPlan::DefaultTrim);
    int SelectedRoofTrimColor = 0;
    int RoofDrawShape = 0;
    int FoundationHeightIndex = 1;
    int FoundationModeIndex = 0;
    bool FoundationSteps() const { return FoundationModeIndex == 1; }
    bool FoundationHouse() const { return FoundationModeIndex == 2; }
    bool FoundationBasement() const { return FoundationModeIndex == 3; }
    int FoundationHeight() const;
    const std::optional<TerrainBrushMode>& TerrainMode() const { return terrainMode_; }
    void ChangeTerrainMode(TerrainBrushMode mode);
    // The page of windows a dormer takes, in place of the roof patterns.
    void UpdateDormerWindows(BuyCatalogPage page, const std::string& root);
    std::optional<std::uint32_t> DormerWindow() const { return ShowsRoofPanel() ? dormerWindow_ : std::nullopt; }
    void ChooseDormerWindow(std::uint32_t guid) {
        dormerWindow_ = dormerWindow_ == guid ? std::nullopt : std::optional<std::uint32_t>(guid);
    }
    int SelectedRoofTrimChoice() const;
    bool ShowsRoofPanel() const {
        return !objectTool_ && !terrainMode_ && kind_ == BuildCatalogPage::CatalogKind::Roof;
    }
    bool ShowsFoundationPanel() const {
        return !objectTool_ && !terrainMode_ && kind_ == BuildCatalogPage::CatalogKind::Foundation;
    }
    static int RoofColumns(CGSize canvas);
    static int RoofCapacity(CGSize canvas) { return RoofColumns(canvas) * 2; }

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
    // Forgets the panel's own art and price labels; it is read again when next drawn (no C# counterpart).
    void ReleaseArt();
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

    int VisibleCapacity(CGSize canvas) const;
    CGRect ItemThumbnail(int index, CGSize canvas) const;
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
    CGRect FoundationToolRect(CGSize canvas) const;
    CGRect RoofPitchControl(int index, CGSize canvas) const;
    bool IsRoofPitchSelected(int index) const;
    bool IsRoofShapeChosen(int index) const;
    bool FoundationHeightless() const { return FoundationSteps() || FoundationBasement(); }
    std::string RoofPitchTip(int index) const;
    std::vector<std::pair<std::string, CGRect>> ToolControls(CGSize canvas) const;
    UIPart ThumbnailPart(const UIImage& image, const CGRect& rect) const { return {image, rect}; }
    std::pair<std::vector<UIImage>, std::vector<UIImage>> LoadObjectThumbnails(const BuyCatalogPage& page,
                                                                               const std::string& root) const;

    const SimsBitmapFont tooltipFont_;
    const OriginalUIStrings& strings_;
    const GameContent* content_;
    mutable bool artLoaded_ = false;
    void EnsureArt() const;
    void LoadArt();
    UIImage universal_, patch_, frame_, unknown_, previous_, next_;
    std::vector<UIImage> buttons_;
    std::array<UIImage, 2> history_;

    std::array<UIImage, 4> terrainModeIcons_, terrainModePreviews_;
    UIImage poolToolIcon_, waterToolIcon_, poolPopupPreview_, waterPopupPreview_;
    std::array<UIImage, 4> roofPitchButtons_;
    UIImage roofPatternTemplate_, roofPitchPreview_, roofPatternFallbackPreview_;
    std::vector<UIImage> roofShapeIcons_, roofShapePreviews_, foundationIcons_, foundationPreviews_;
    UIImage foundationTool_;
    std::vector<std::array<UIImage, 4>> foundationHeightButtons_;
    std::vector<UIImage> foundationHeightPreviews_;
    std::array<UIImage, 3> roofTrimIcons_, roofTrimPreviews_;
    std::optional<TerrainBrushMode> terrainMode_;
    std::optional<std::uint32_t> dormerWindow_;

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
