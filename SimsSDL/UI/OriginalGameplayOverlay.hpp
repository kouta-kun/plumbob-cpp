#pragma once

// The control panel (OriginalGameplayOverlay in the C#) and the universal control buttons on it. The members are in
// one .cpp per C# file. Panel rectangles are from the top of the panel, 150 logical units above the bottom of the
// canvas; the rectangles taken and returned by public members are on the logical canvas.
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "SimsSDL/Core/DialogAndPersonalityModels.hpp"
#include "SimsSDL/Core/GameplayPanel.hpp"
#include "SimsSDL/Core/OriginalGameplayLayout.hpp"
#include "SimsSDL/UI/UIOverlay.hpp"

namespace SimsSDL {

class LiveUI;

class OriginalGameplayOverlay : public UIOverlay {
public:
    enum class Subpanel {
        Needs,
        Relationships,
        House,
        Personality,
        Career,
        Fame,
        PetSkills,
        Interests,
        Inventory,
        ReportCard,
    };
    using Control = std::pair<std::string, CGRect>;
    struct TipAnchor {
        std::string Text;
        CGRect Rect;
    };
    struct Person {
        int Id = 0;
        std::string Name;
        CGRect Rect;
    };

    static constexpr CGRect FundsRect{118, 123, 62, 14};
    static constexpr std::array<Subpanel, 9> MainTabSubpanels{
        Subpanel::Needs,  Subpanel::Relationships, Subpanel::House,     Subpanel::Personality, Subpanel::Career,
        Subpanel::Fame,   Subpanel::PetSkills,     Subpanel::Interests, Subpanel::Inventory};
    // OriginalGameplayOverlaySubpanelExtensions.
    static int ButtonIndex(Subpanel subpanel);
    static const char* Label(Subpanel subpanel);

    explicit OriginalGameplayOverlay(LiveUI& ui);

    // root is the directory of the images the state names.
    void Update(GameplayPanelState next, const std::string& root);
    void Choose(Subpanel panel);
    std::optional<int> NeedIndexAtPanelPoint(CGPoint panel, CGSize canvas);
    void ClearHoverPopups();
    static bool Supports(Subpanel panel, const GameplayPanelState* state);
    CGRect FamilyFriendsRect(int count) const;
    // A universal control button on the logical canvas.
    CGRect ControlRect(std::size_t index, CGSize canvas) const;

    // LayoutAndParts
    std::vector<UIPart> Parts(CGSize canvas, bool panelMinimized = false);
    std::vector<UIPart> TooltipParts(CGSize canvas);
    // For buy and build mode: the back of the universal controls, and the clock, friends and funds on it.
    UIPart UniversalBackPart(CGSize canvas) const;
    std::vector<UIPart> UniversalStatusParts(CGSize canvas) const;
    std::vector<Control> Controls(CGSize canvas, bool panelMinimized = false);
    std::optional<int> Selection(CGPoint point, CGSize canvas) const;
    void UpdatePersonHover(CGPoint point, CGSize canvas);
    CGRect CurrentActionRect(int index) const;
    void MarkActionCancelRequested(const std::string& token);
    std::optional<int> HoveredActionIndex(CGPoint point, CGSize canvas) const;
    std::optional<std::string> Cancellation(CGPoint point, CGSize canvas) const;
    bool HasUncancellableAction(CGPoint point, CGSize canvas) const;
    static bool ContainsPanel(CGPoint point, CGSize canvas, bool panelMinimized = false);

    // ClicksAndTooltips
    bool ClickCareerSummary(CGPoint point, CGSize canvas);
    bool ClickHouseHint(CGPoint point, CGSize canvas);
    bool ClickPersonality(CGPoint point, CGSize canvas);
    std::optional<Subpanel> SubpanelAt(CGPoint point, CGSize canvas);
    void ChooseInterestPage(int page);
    void ChooseRelationshipFilter(OriginalGameplayLayout::RelationshipFilter filter);
    void ChooseRelationshipPage(int page);
    bool RelationshipControl(CGPoint point, CGSize canvas);
    bool ClickSkill(CGPoint point, CGSize canvas);
    bool ClickPetSkill(CGPoint point, CGSize canvas);
    bool ClickFameSkill(CGPoint point, CGSize canvas);
    bool ClickRelationship(CGPoint point, CGSize canvas);
    void ChooseInventorySort(OriginalGameplayLayout::InventorySort sort);
    bool InventoryControl(CGPoint point, CGSize canvas);
    bool HoverInventory(CGPoint point, CGSize canvas);
    void ClearInventoryHover();
    void DismissTooltips();
    std::optional<TipAnchor> PeopleTooltip(CGPoint point, CGSize canvas, bool panelMinimized = false);
    bool PageInterests(CGPoint point, CGSize canvas);
    void Prepare(CGSize canvas);

    Subpanel CurrentSubpanel() const { return currentSubpanel_; }
    std::optional<int> RelationshipPopupId() const { return relationshipPopupId_; }
    const GameplayPanelState* State() const { return state_ ? &*state_ : nullptr; }
    // Set by the pointer handling.
    std::optional<CGPoint> HoveredPanelPoint;
    void SetHoveredNeed(std::optional<int> need);
    void SetHoveredPerson(std::optional<Person> person);
    void SetHoveredPeopleTip(std::optional<TipAnchor> tip);
    bool HasHoveredPeopleTip() const { return hoveredPeopleTip_.has_value(); }
    // An index into the game's panel tips, and what it is about.
    void SetPanelTip(std::optional<std::pair<int, CGRect>> tip);

    void Draw(const UIFrame& frame, std::vector<UIDraw>& draws) override;
    bool Covers(const UIFrame& frame, CGPoint point) const override;
    bool Press(const UIFrame& frame, CGPoint point) override;
    double BottomInset() const override { return 150; }

private:
    static constexpr int MotiveCount = static_cast<int>(OriginalGameplayLayout::Motives.size());
    using Trackers = std::array<OriginalGameplayLayout::MotiveRateTracker, MotiveCount>;
    struct Queued {
        GameplayPanelState::Action Action;
        UIImage Icon;
    };
    // Made again only when their look changes, so that they are not uploaded every frame.
    template <std::size_t N>
    struct Cached {
        std::array<std::uint32_t, N> Key{};
        UIImage Image;
    };
    using TextKey = std::tuple<const SimsBitmapFont*, std::uint32_t, std::string>;

    UIImage Bitmap(const std::string& asset, bool blue = false) const;
    UIImage Text(const std::string& value, const SimsBitmapFont& font, std::uint8_t r = 255, std::uint8_t g = 255,
                 std::uint8_t b = 255);
    UIImage RelationshipBar(int value, int height);
    // Empty if it cannot be loaded.
    UIImage Resource(const GameplayPanelState::Image& reference, const std::string& root,
                     std::map<std::string, UIImage>& used);
    void UpdateMotiveTracking(const GameplayPanelState& next, std::uint64_t nowMs);
    void AppendNeeds(double top, std::uint64_t nowMs, std::vector<UIPart>& parts);
    void AppendHouseParts(const GameplayPanelState::HousePanel& values, std::vector<UIPart>& parts);
    void AppendSubpanel(const GameplayPanelState& next, const GameplayPanelState::Sim& selected,
                        const std::string& root, std::map<std::string, UIImage>& used, std::vector<UIPart>& parts);
    void AppendPopup(CGSize canvas, std::vector<UIPart>& parts) const;
    void AppendBack(const UIFrame& frame, std::vector<UIDraw>& draws) const;
    void AppendControls(const UIFrame& frame, std::vector<UIDraw>& draws) const;
    std::array<std::optional<std::string>, 4> HouseInfo(const GameplayPanelState::HousePanel& values) const;
    int ShownActions(double width) const;

    void SetLivePopup(const std::string& title, const std::string& description,
                      std::optional<std::pair<UIImage, GameplayPanelState::Image>> portrait = std::nullopt);
    void UpdateMotivePopup();
    void ClearLivePopupState();
    void UpdateRelationshipPopup(const GameplayPanelState::Relationship& target);
    // True if the popup `current` was open, which a second click closes; otherwise the state is cleared for it.
    template <class Index>
    bool ToggleOff(const Index& current, int clicked);
    UIImage TooltipImage(const std::string& text);
    std::optional<std::string> CurrentTooltipIdentity() const;
    const SimsBitmapFont& LivePopupBodyFont() const;

    CGRect ButtonRect(int index) const;
    CGRect RelationshipSlotRect(int index) const;
    CGRect InventorySortRect(int index) const;
    CGRect InventoryTileRect(int index) const;
    CGRect InventoryArrowRect(bool next) const;

    LiveUI& ui_;
    const SimsBitmapFont careerFont_, clockFont_, zodiacFont_;
    const bool asianInventoryLayout_;
    UIImage universal_, patch_, gadget_, people_, unknown_, iconFrame_, thumbTemplate_, catalogUnknown_, cancel_,
        greenBars_, redBars_, divider_;
    UIImage personalityBackground_, personalityBars_, houseBarsOff_, livePopupBackground_, skillBars_, skillBarsOff_,
        skillHighlight_, jobIcons_, fanJobIcons_, salaryButton_, performanceButton_, jobFriendSmiley_, fameBars_,
        fameBarsOff_, fameFriendSmiley_, interestBars_, interestBackground_, relationshipUnknown_,
        missingInventoryIcon_;
    std::array<UIImage, 7> buttons_;
    std::array<UIImage, 2> scrollArrows_;
    std::array<UIImage, 3> relationshipIcons_, inventorySorts_;
    std::array<UIImage, 4> relationshipFilters_;
    std::array<UIImage, OriginalGameplayLayout::Interests.size()> interestIcons_;
    std::array<UIImage, MotiveCount> labels_, petLabels_;
    std::array<UIImage, OriginalGameplayLayout::Traits.size()> traitLabels_, petTraitLabels_;
    std::array<UIImage, OriginalGameplayLayout::Skills.size()> skillLabels_;
    std::array<UIImage, OriginalGameplayLayout::PetSkills.size()> dogSkillLabels_, catSkillLabels_;
    UIImage needsTitle_;
    std::vector<std::shared_ptr<UITexture>> controls_;
    std::shared_ptr<UITexture> back_, backPatch_;

    Subpanel currentSubpanel_ = Subpanel::Needs;
    OriginalGameplayLayout::PanelGrid grid_{800};
    int inventoryPage_ = 0, relationshipPage_ = 0, interestPage_ = 0;
    OriginalGameplayLayout::InventorySort inventorySort_ = OriginalGameplayLayout::InventorySort::Gift;
    OriginalGameplayLayout::RelationshipFilter relationshipFilter_ = OriginalGameplayLayout::RelationshipFilter::All;

    std::optional<GameplayPanelState> state_;
    std::vector<UIPart> body_;  // from the top of the panel
    std::vector<UIPart> status_;  // the part of body_ that buy and build mode keep
    std::vector<Queued> queued_;
    std::map<std::string, UIImage> resources_;
    std::string root_;
    // The texts of the last Update and those of the one before, so that unchanged ones keep their textures.
    std::map<TextKey, UIImage> texts_, oldTexts_;
    std::map<std::pair<int, int>, UIImage> relationshipBars_;

    // The popup over the panel. At most one of these says what it is about.
    std::optional<double> livePopupAnchorMidX_;
    std::optional<int> personalityPopupTrait_, housePopupIndex_, careerSummaryPopupIndex_, motivePopupIndex_,
        skillPopupIndex_, relationshipPopupId_;
    std::optional<std::string> relationshipPopupText_;
    bool zodiacPopupActive_ = false;
    std::optional<UIImage> personalityPopupTitle_;
    std::vector<UIImage> personalityPopupLines_;
    std::optional<std::pair<UIImage, GameplayPanelState::Image>> personalityPopupPortrait_;

    // Tooltips and what the pointer is on.
    std::optional<int> hoveredInventoryTile_, hoveredNeed_;
    std::optional<double> inventoryHoverStartedAt_, tipStartedAt_, personHoverStartedAt_;
    std::optional<std::pair<int, CGRect>> panelTip_;
    std::optional<TipAnchor> hoveredPeopleTip_;
    std::optional<Person> hoveredPerson_;
    std::optional<std::string> suppressedTooltipIdentity_;
    std::map<std::string, UIImage> tooltips_;

    std::array<Cached<3>, MotiveCount> barImages_;
    std::array<Cached<6>, MotiveCount> arrowImages_;
    std::array<OriginalGameplayLayout::MotiveBarState, MotiveCount> bars_;
    std::array<OriginalGameplayLayout::MotiveArrowsState, MotiveCount> arrows_;
    std::map<int, Trackers> trackers_;
    std::map<int, std::array<int, MotiveCount>> lastMotives_;
    std::optional<int> lastMinute_, trackedSelected_;
};

}  // namespace SimsSDL
