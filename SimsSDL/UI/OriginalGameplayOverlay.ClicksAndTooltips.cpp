// OriginalGameplayOverlay.ClicksAndTooltips.cs.
#include <algorithm>
#include <cstdio>

#include "SimsSDL/LiveUI.hpp"
#include "SimsSDL/UI/OriginalGameplayOverlay.hpp"

namespace SimsSDL {

namespace {

namespace Layout = OriginalGameplayLayout;

CGRect Offset(CGRect rect, double top) { return rect.OffsetBy(0, top); }

CGRect RectUnion(CGRect a, CGRect b) {
    const double minX = std::min(a.X, b.X), minY = std::min(a.Y, b.Y);
    const double maxX = std::max(a.X + a.Width, b.X + b.Width);
    const double maxY = std::max(a.Y + a.Height, b.Y + b.Height);
    return {minX, minY, maxX - minX, maxY - minY};
}

}  // namespace

template <class Index>
bool OriginalGameplayOverlay::ToggleOff(const Index& current, int clicked) {
    const bool wasOpen = current == clicked;
    ClearLivePopupState();
    return wasOpen;
}

const SimsBitmapFont& OriginalGameplayOverlay::LivePopupBodyFont() const {
    return asianInventoryLayout_ ? ui_.Font : clockFont_;
}

void OriginalGameplayOverlay::SetLivePopup(const std::string& title, const std::string& description,
                                           std::optional<std::pair<UIImage, GameplayPanelState::Image>> portrait) {
    constexpr std::uint8_t R = 195, G = 205, B = 205;
    const int leftInset = portrait ? PersonalityPopup::TextLeft : 15;
    const int wrapWidth = std::max(120, PersonalityPopup::TextRight - leftInset);
    const auto& bodyFont = LivePopupBodyFont();
    personalityPopupTitle_ = Text(title, ui_.Font, R, G, B);
    personalityPopupLines_.clear();
    for (const auto& line : bodyFont.WrappedLines(description, wrapWidth))
        personalityPopupLines_.push_back(Text(line, bodyFont, R, G, B));
    personalityPopupPortrait_ = std::move(portrait);
}

void OriginalGameplayOverlay::UpdateMotivePopup() {
    const auto* selected = state_ ? state_->Selected() : nullptr;
    const bool pet = selected && (selected->Gender.value_or(0) & 6) != 0;
    std::optional<std::string> description;
    if (currentSubpanel_ == Subpanel::Needs && hoveredNeed_)
        description = ui_.Strings.MotiveHelp(*hoveredNeed_, pet);
    if (!description) {
        if (!motivePopupIndex_) return;
        motivePopupIndex_.reset();
        livePopupAnchorMidX_.reset();
        personalityPopupTitle_.reset();
        personalityPopupLines_.clear();
        personalityPopupPortrait_.reset();
        return;
    }

    const int index = *hoveredNeed_;
    const auto title = ui_.Strings.MotiveLabel(index, pet, Layout::Motives[static_cast<std::size_t>(index)]);
    ClearLivePopupState();
    motivePopupIndex_ = index;
    livePopupAnchorMidX_ = Layout::NeedRect(index, grid_.Width).MidX();
    SetLivePopup(title, *description);
}

void OriginalGameplayOverlay::ClearLivePopupState() {
    motivePopupIndex_.reset();
    personalityPopupTrait_.reset();
    zodiacPopupActive_ = false;
    skillPopupIndex_.reset();
    housePopupIndex_.reset();
    relationshipPopupId_.reset();
    relationshipPopupText_.reset();
    careerSummaryPopupIndex_.reset();
    livePopupAnchorMidX_.reset();
    personalityPopupTitle_.reset();
    personalityPopupLines_.clear();
    personalityPopupPortrait_.reset();
}

void OriginalGameplayOverlay::UpdateRelationshipPopup(const GameplayPanelState::Relationship& target) {
    const auto popup = ui_.Strings.RelationshipPopup(
        target,
        [](const GameplayPanelState::Relationship& relationship, int stored) {
            return Layout::Zodiac(relationship.Personality.value_or(GameplayPanelState::Values32{}), stored);
        },
        Layout::Signs);
    if (!popup) {
        relationshipPopupId_.reset();
        return;
    }
    const std::string key = popup->Title + '\0' + popup->Description;
    if (relationshipPopupText_ == key) return;
    SetLivePopup(popup->Title, popup->Description);
    relationshipPopupText_ = key;
}

bool OriginalGameplayOverlay::ClickCareerSummary(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (currentSubpanel_ != Subpanel::Career || !selected || !selected->Career) return false;
    const auto& career = *selected->Career;

    const double top = canvas.Height - 150.0;
    const auto layout = Layout::GetCareerSubpanelLayout(grid_.Width, asianInventoryLayout_);
    const auto open = [&](int index, CGRect rect, const OriginalUIStrings::TitledText& text) {
        if (ToggleOff(careerSummaryPopupIndex_, index)) return true;
        careerSummaryPopupIndex_ = index;
        livePopupAnchorMidX_ = rect.MidX();
        SetLivePopup(text.Title, text.Description);
        return true;
    };

    const CGRect report = Offset(layout.ReportCardRect, top);
    if (career.IsSchool() && career.ReportCardGrade && report.Contains(point))
        if (const auto text = ui_.Strings.ReportCardPopup()) return open(4, report, *text);

    const std::array<CGRect, 4> targets{Offset(layout.JobSummaryRect, top), Offset(layout.SalaryRect, top),
                                        Offset(layout.PerformanceRect, top), Offset(layout.FriendsRect, top)};
    const int count = career.FriendsNeeded() ? 4 : 3;
    for (int i = 0; i < count; i++) {
        const CGRect rect = targets[static_cast<std::size_t>(i)];
        if (!rect.Contains(point)) continue;
        const auto text = ui_.Strings.CareerSummaryPopup(i, career);
        return text && open(i, rect, *text);
    }
    return false;
}

bool OriginalGameplayOverlay::ClickHouseHint(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    if (currentSubpanel_ != Subpanel::House || !state_ || !state_->House) return false;
    const auto& values = *state_->House;

    const double top = canvas.Height - 150.0;
    const auto layout = Layout::GetHouseSubpanelLayout(grid_.Width, asianInventoryLayout_);
    constexpr std::array<const char*, 5> names{"Size", "Furnishings", "Yard", "Upkeep", "Layout"};
    std::vector<std::pair<int, CGRect>> targets;
    for (std::size_t i = 0; i < names.size(); i++) {
        const auto label = Text(ui_.Strings.HouseLabel(static_cast<int>(i) + 1, names[i]), careerFont_);
        const CGRect labelRect{layout.ScoreLabelRightXs[i] - label.Size.Width, layout.ScoreLabelYs[i],
                               label.Size.Width, label.Size.Height};
        targets.emplace_back(static_cast<int>(i),
                             RectUnion(Offset(labelRect, top), Offset(layout.ScoreBars[i], top)));
    }
    const auto details = HouseInfo(values);
    for (std::size_t i = 0; i < details.size(); i++) {
        if (!details[i]) continue;
        const auto label = Text(*details[i], careerFont_);
        const CGRect info = layout.InfoRects[i];
        targets.emplace_back(static_cast<int>(i) + 5,
                             Offset({info.X, info.Y, std::max(info.Width, label.Size.Width),
                                     std::max(15.0, label.Size.Height)},
                                    top));
    }

    for (const auto& [index, rect] : targets) {
        if (!rect.Contains(point)) continue;
        const auto hint = ui_.Strings.HouseHint(index);
        if (!hint) return false;
        if (!ToggleOff(housePopupIndex_, index)) {
            housePopupIndex_ = index;
            livePopupAnchorMidX_ = rect.MidX();
            SetLivePopup(hint->Title, hint->Description);
        }
        return true;
    }
    return false;
}

bool OriginalGameplayOverlay::ClickPersonality(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (currentSubpanel_ != Subpanel::Personality || !selected || !selected->Personality) return false;
    const auto& traits = *selected->Personality;

    const double top = canvas.Height - 150.0;
    const bool pet = (selected->Gender.value_or(0) & 6) != 0;
    int labelWidth = 0;
    for (const auto& label : pet ? petTraitLabels_ : traitLabels_)
        labelWidth = std::max(labelWidth, static_cast<int>(label.Size.Width));
    const auto layout = Layout::PersonalitySubpanelLayout(grid_.Width, labelWidth, asianInventoryLayout_);
    const auto bay = Layout::CenteredBay(grid_.Width);

    if (!pet && selected->Zodiac) {
        const int zodiac = Layout::Zodiac(traits, *selected->Zodiac);
        const int sign = zodiac - 1;
        if (sign >= 0 && sign < static_cast<int>(Layout::Signs.size())) {
            const auto name = ui_.Strings.Sign(sign, Layout::Signs[static_cast<std::size_t>(sign)]);
            const double maxWidth = std::max(50.0, bay.Bay.MaxX - layout.ZodiacOrigin.X - 4.0);
            const auto& font = layout.UsesBottomAlignedZodiac || zodiacFont_.TextWidth(name) <= maxWidth ? zodiacFont_
                                                                                                         : ui_.Font;
            const auto image = Text(name, font);
            const double y = layout.UsesBottomAlignedZodiac ? layout.ZodiacOrigin.Y - image.Size.Height
                                                            : layout.ZodiacOrigin.Y;
            const CGRect rect = Offset({layout.ZodiacOrigin.X, y, image.Size.Width, image.Size.Height}, top);
            if (rect.Contains(point)) {
                if (const auto text = ui_.Strings.ZodiacPopup(zodiac)) {
                    const bool wasActive = zodiacPopupActive_;
                    ClearLivePopupState();
                    if (!wasActive) {
                        zodiacPopupActive_ = true;
                        livePopupAnchorMidX_ = rect.MidX();
                        SetLivePopup(text->Title, text->Description);
                    }
                    return true;
                }
            }
        }
    }

    int hit = -1;
    for (std::size_t i = 0; i < Layout::Traits.size() && i < layout.TraitRects.size(); i++) {
        if (!Offset(layout.TraitRects[i], top).Contains(point)) continue;
        hit = static_cast<int>(i);
        break;
    }
    if (hit < 0) return false;
    const auto value = traits.find(Layout::Traits[static_cast<std::size_t>(hit)]);
    if (value == traits.end()) return false;
    const auto text = ui_.Strings.PersonalityPopup(hit, value->second, pet);
    if (!text) return false;

    const auto nextTrait = PersonalityPopup::Selection(personalityPopupTrait_, hit);
    ClearLivePopupState();
    personalityPopupTrait_ = nextTrait;
    if (personalityPopupTrait_) {
        livePopupAnchorMidX_ = layout.TraitRects[static_cast<std::size_t>(hit)].MidX();
        std::optional<std::pair<UIImage, GameplayPanelState::Image>> portrait;
        if (selected->Portrait)
            if (const auto found = resources_.find(selected->Portrait->File); found != resources_.end())
                portrait.emplace(found->second, *selected->Portrait);
        SetLivePopup(text->Name, text->Description, std::move(portrait));
    }
    return true;
}

std::optional<OriginalGameplayOverlay::Subpanel> OriginalGameplayOverlay::SubpanelAt(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    const CGRect report = Layout::GetCareerSubpanelLayout(grid_.Width, asianInventoryLayout_).ReportCardRect;
    if (currentSubpanel_ == Subpanel::Career && Offset(report, canvas.Height - 150.0).Contains(point) &&
        Supports(Subpanel::ReportCard, State()))
        return Subpanel::ReportCard;
    for (const auto panel : MainTabSubpanels)
        if (Supports(panel, State()) && Offset(ButtonRect(ButtonIndex(panel)), canvas.Height - 150.0).Contains(point))
            return panel;
    return std::nullopt;
}

void OriginalGameplayOverlay::ChooseInterestPage(int page) {
    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (currentSubpanel_ != Subpanel::Interests || !selected || !selected->Career)
        throw ContentError("Invalid interest page");
    const int count = static_cast<int>(Layout::InterestIndices(selected->Career->Age).size());
    if (page < 0 || page >= grid_.PageCount(count, grid_.InterestCapacity()))
        throw ContentError("Invalid interest page");
    interestPage_ = page;
    Update(*state_, std::string(root_));
}

void OriginalGameplayOverlay::ChooseRelationshipFilter(Layout::RelationshipFilter filter) {
    if (currentSubpanel_ != Subpanel::Relationships || !state_)
        throw ContentError("Relationships panel is unavailable");
    relationshipFilter_ = filter;
    relationshipPage_ = 0;
    Update(*state_, std::string(root_));
}

void OriginalGameplayOverlay::ChooseRelationshipPage(int page) {
    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (currentSubpanel_ != Subpanel::Relationships || !selected || !selected->Relationships)
        throw ContentError("Invalid relationship page");
    const int count =
        static_cast<int>(Layout::Relationships(*selected->Relationships, relationshipFilter_).size());
    if (page < 0 || page >= grid_.PageCount(count, grid_.RelationshipCapacity))
        throw ContentError("Invalid relationship page");
    relationshipPage_ = page;
    Update(*state_, std::string(root_));
}

bool OriginalGameplayOverlay::RelationshipControl(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (currentSubpanel_ != Subpanel::Relationships || !selected || !selected->Relationships) return false;

    const double top = canvas.Height - 150.0;
    for (int i = 0; i < 4; i++) {
        if (!Offset(Layout::RelationshipFilterRect(i), top).Contains(point)) continue;
        ChooseRelationshipFilter(static_cast<Layout::RelationshipFilter>(i));
        return true;
    }
    for (const bool next : {false, true}) {
        if (!Offset(grid_.RelationshipArrow(next), top).Contains(point)) continue;
        const int page = relationshipPage_ + (next ? 1 : -1);
        const int count = static_cast<int>(
            Layout::Relationships(*state_->Selected()->Relationships, relationshipFilter_).size());
        if (page >= 0 && page * grid_.RelationshipCapacity < count) ChooseRelationshipPage(page);
        return true;
    }
    return false;
}

bool OriginalGameplayOverlay::ClickSkill(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    const double top = canvas.Height - 150.0;
    const auto layout = Layout::GetCareerSubpanelLayout(grid_.Width, asianInventoryLayout_);
    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (currentSubpanel_ != Subpanel::Career || !selected || !selected->Skills || !selected->Career) return false;

    int hit = -1;
    for (std::size_t i = 0; i < Layout::Skills.size() && i < layout.Skills.size(); i++) {
        if (!Offset(layout.Skills[i].HitRect(), top).Contains(point)) continue;
        hit = static_cast<int>(i);
        break;
    }
    if (hit < 0) return false;
    const auto text = ui_.Strings.SkillPopup(hit);
    if (!text) return false;
    if (ToggleOff(skillPopupIndex_, hit)) return true;
    skillPopupIndex_ = hit;
    livePopupAnchorMidX_ = layout.Skills[static_cast<std::size_t>(hit)].HitRect().MidX();
    SetLivePopup(text->Title, text->Description);
    return true;
}

bool OriginalGameplayOverlay::ClickPetSkill(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    const double top = canvas.Height - 150.0;
    const auto layout = Layout::PetSkillsSubpanelLayout(grid_.Width);
    const auto* selected = state_ ? state_->Selected() : nullptr;
    const bool cat = selected && (selected->Gender.value_or(0) & 4) != 0;
    if (currentSubpanel_ != Subpanel::PetSkills || !selected || !selected->PetSkills) return false;

    int hit = -1;
    for (std::size_t i = 0; i < Layout::PetSkills.size() && i < layout.Skills.size(); i++) {
        if (!Offset(layout.Skills[i].HitRect(), top).Contains(point)) continue;
        hit = static_cast<int>(i);
        break;
    }
    if (hit < 0) return false;
    const auto text = ui_.Strings.PetSkillPopup(hit, cat);
    if (!text) return false;
    if (ToggleOff(skillPopupIndex_, hit)) return true;
    skillPopupIndex_ = hit;
    livePopupAnchorMidX_ = layout.Skills[static_cast<std::size_t>(hit)].HitRect().MidX();
    SetLivePopup(text->Title, text->Description);
    return true;
}

bool OriginalGameplayOverlay::ClickFameSkill(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (currentSubpanel_ != Subpanel::Fame || !selected || !selected->Fame) return false;

    const double top = canvas.Height - 150.0;
    const auto layout = Layout::GetFameSubpanelLayout(grid_.Width, asianInventoryLayout_);
    const auto open = [&](int index, CGRect rect, const OriginalUIStrings::TitledText& text) {
        if (ToggleOff(careerSummaryPopupIndex_, index)) return true;
        careerSummaryPopupIndex_ = index;
        livePopupAnchorMidX_ = rect.MidX();
        SetLivePopup(text.Title, text.Description);
        return true;
    };
    const int level = selected->Fame->Level;
    for (const CGRect& target : {Offset(layout.TitleRect, top), Offset(layout.StarBar, top)})
        if (target.Contains(point))
            if (const auto text = ui_.Strings.FameLevelPopup(level)) return open(0, target, *text);

    const CGRect friends = Offset(layout.FriendsRect, top);
    for (const CGRect& target :
         {friends, CGRect{friends.X, friends.Y - 2.0, std::max(100.0, friends.Width), 22.0}})
        if (target.Contains(point))
            if (const auto text = ui_.Strings.FameFriendsPopup()) return open(1, target, *text);

    int hit = -1;
    for (std::size_t i = 0; i < Layout::Skills.size() && i < layout.Skills.size(); i++) {
        if (!Offset(layout.Skills[i].HitRect(), top).Contains(point)) continue;
        hit = static_cast<int>(i);
        break;
    }
    if (hit < 0) return false;
    const auto text = ui_.Strings.SkillPopup(hit);
    if (!text) return false;
    if (ToggleOff(skillPopupIndex_, hit)) return true;
    skillPopupIndex_ = hit;
    livePopupAnchorMidX_ = layout.Skills[static_cast<std::size_t>(hit)].HitRect().MidX();
    SetLivePopup(text->Title, text->Description);
    return true;
}

bool OriginalGameplayOverlay::ClickRelationship(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (currentSubpanel_ != Subpanel::Relationships || !selected || !selected->Relationships) return false;

    const int capacity = grid_.RelationshipCapacity;
    const double top = canvas.Height - 150.0;
    const auto relationships = Layout::Relationships(*selected->Relationships, relationshipFilter_);
    const int total = static_cast<int>(relationships.size());
    for (int slot = 0; slot < capacity && relationshipPage_ * capacity + slot < total; slot++) {
        if (!Offset(RelationshipSlotRect(slot), top).Contains(point)) continue;
        const auto& target = *relationships[static_cast<std::size_t>(relationshipPage_ * capacity + slot)];
        const bool readable = ui_.Strings
                                  .RelationshipPopup(
                                      target, [](const GameplayPanelState::Relationship&, int) { return 1; },
                                      Layout::Signs)
                                  .has_value();
        if (!readable) return false;
        const bool wasOpen = relationshipPopupId_ == target.NeighborId;
        ClearLivePopupState();
        if (!wasOpen) {
            relationshipPopupId_ = target.NeighborId;
            livePopupAnchorMidX_ = RelationshipSlotRect(slot).MidX();
            UpdateRelationshipPopup(target);
        }
        return true;
    }
    return false;
}

void OriginalGameplayOverlay::ChooseInventorySort(Layout::InventorySort sort) {
    if (currentSubpanel_ != Subpanel::Inventory || !state_) throw ContentError("Inventory panel is unavailable");
    inventorySort_ = sort;
    inventoryPage_ = 0;
    hoveredInventoryTile_.reset();
    inventoryHoverStartedAt_.reset();
    Update(*state_, std::string(root_));
}

bool OriginalGameplayOverlay::InventoryControl(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (currentSubpanel_ != Subpanel::Inventory || !selected || !selected->Inventory) return false;

    const double top = canvas.Height - 150.0;
    for (int i = 0; i < 3; i++) {
        if (!Offset(InventorySortRect(i), top).Contains(point)) continue;
        ChooseInventorySort(static_cast<Layout::InventorySort>(i));
        return true;
    }
    const int capacity = Layout::InventoryCapacity(grid_.Width);
    for (const bool next : {false, true}) {
        if (!Offset(InventoryArrowRect(next), top).Contains(point)) continue;
        const int page = inventoryPage_ + (next ? 1 : -1);
        const int count =
            static_cast<int>(Layout::InventoryItems(*state_->Selected()->Inventory, inventorySort_).size());
        if (page >= 0 && page * capacity < count) {
            inventoryPage_ = page;
            hoveredInventoryTile_.reset();
            inventoryHoverStartedAt_.reset();
            Update(*state_, std::string(root_));
        }
        return true;
    }
    return false;
}

bool OriginalGameplayOverlay::HoverInventory(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    std::optional<int> nextTile;
    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (currentSubpanel_ == Subpanel::Inventory && selected && selected->Inventory) {
        const int total = static_cast<int>(Layout::InventoryItems(*selected->Inventory, inventorySort_).size());
        const int capacity = Layout::InventoryCapacity(grid_.Width);
        const double top = canvas.Height - 150.0;
        const int visible = std::min(capacity, std::max(0, total - inventoryPage_ * capacity));
        for (int slot = 0; slot < visible; slot++) {
            if (!Offset(InventoryTileRect(slot), top).Contains(point)) continue;
            nextTile = slot;
            break;
        }
    }
    if (nextTile != hoveredInventoryTile_) {
        hoveredInventoryTile_ = nextTile;
        inventoryHoverStartedAt_.reset();
    }
    return nextTile.has_value();
}

void OriginalGameplayOverlay::ClearInventoryHover() {
    hoveredInventoryTile_.reset();
    inventoryHoverStartedAt_.reset();
    hoveredPerson_.reset();
    hoveredPeopleTip_.reset();
    HoveredPanelPoint.reset();
    panelTip_.reset();
    hoveredNeed_.reset();
    suppressedTooltipIdentity_.reset();
}

void OriginalGameplayOverlay::DismissTooltips() {
    suppressedTooltipIdentity_ = CurrentTooltipIdentity();
    inventoryHoverStartedAt_.reset();
    tipStartedAt_.reset();
    personHoverStartedAt_.reset();
}

void OriginalGameplayOverlay::SetHoveredNeed(std::optional<int> need) {
    if (hoveredNeed_ == need) return;
    hoveredNeed_ = need;
    tipStartedAt_.reset();
    UpdateMotivePopup();
}

void OriginalGameplayOverlay::SetHoveredPerson(std::optional<Person> person) {
    const bool same = hoveredPerson_ && person && hoveredPerson_->Id == person->Id &&
                      hoveredPerson_->Name == person->Name;
    if (!same) personHoverStartedAt_.reset();
    hoveredPerson_ = std::move(person);
}

void OriginalGameplayOverlay::SetHoveredPeopleTip(std::optional<TipAnchor> tip) {
    const bool same = hoveredPeopleTip_.has_value() == tip.has_value() && (!tip || hoveredPeopleTip_->Text == tip->Text);
    if (!same) tipStartedAt_.reset();
    hoveredPeopleTip_ = std::move(tip);
}

void OriginalGameplayOverlay::SetPanelTip(std::optional<std::pair<int, CGRect>> tip) {
    const bool same = panelTip_.has_value() == tip.has_value() && (!tip || panelTip_->first == tip->first);
    if (!same) tipStartedAt_.reset();
    panelTip_ = tip;
}

std::optional<OriginalGameplayOverlay::TipAnchor> OriginalGameplayOverlay::PeopleTooltip(CGPoint point, CGSize canvas,
                                                                                         bool panelMinimized) {
    Prepare(canvas);
    std::optional<TipAnchor> result;
    // True when the pointer is on `rect`; a text with nothing to see gives no tooltip.
    const auto at = [&](CGRect rect, const std::string& text) {
        if (!rect.Contains(point)) return false;
        if (text.find_first_not_of(" \t\r\n") != std::string::npos) result = TipAnchor{text, rect};
        return true;
    };

    for (int i = 0; i < ShownActions(canvas.Width); i++) {
        const auto& name = queued_[static_cast<std::size_t>(i)].Action.Name;
        if (name && at(CurrentActionRect(i), *name) && result) return result;
    }
    if (panelMinimized) return std::nullopt;

    const double top = canvas.Height - 150.0;
    for (const bool positive : {true, false}) {
        const CGRect rect = Offset(Layout::MoodRatingSegment(positive), top);
        if (rect.Contains(point)) {
            at(rect, ui_.Strings.PeopleRatingTip(15, "Mood"));
            return result;
        }
    }
    const auto* selected = state_ ? state_->Selected() : nullptr;
    for (const auto panel : MainTabSubpanels) {
        if (!Supports(panel, State())) continue;
        const CGRect rect = Offset(ButtonRect(ButtonIndex(panel)), top);
        if (rect.Contains(point)) {
            at(rect, ui_.Strings.PeoplePanelTip(ButtonIndex(panel), selected, Label(panel)));
            return result;
        }
    }

    const auto arrows = [&](CGRect previous, bool hasPrevious, CGRect next, bool hasNext) {
        const CGRect left = Offset(previous, top), right = Offset(next, top);
        if (hasPrevious && left.Contains(point))
            at(left, ui_.Strings.PeoplePageTip(0, "Previous"));
        else if (hasNext && right.Contains(point))
            at(right, ui_.Strings.PeoplePageTip(1, "Next"));
    };

    if (currentSubpanel_ == Subpanel::Relationships) {
        for (int i = 0; i < 4; i++) {
            const CGRect rect = Offset(Layout::RelationshipFilterRect(i), top);
            if (rect.Contains(point)) {
                at(rect, ui_.Strings.RelationshipFilterTip(i, ""));
                return result;
            }
        }
        static const std::vector<GameplayPanelState::Relationship> none;
        const auto relationships = Layout::Relationships(
            selected && selected->Relationships ? *selected->Relationships : none, relationshipFilter_);
        const int capacity = grid_.RelationshipCapacity;
        const int total = static_cast<int>(relationships.size());
        for (int slot = 0; slot < capacity && relationshipPage_ * capacity + slot < total; slot++) {
            const auto& name = relationships[static_cast<std::size_t>(relationshipPage_ * capacity + slot)]->Name;
            if (at(Offset(RelationshipSlotRect(slot), top), name) && result) return result;
        }
        arrows(grid_.RelationshipArrow(false), relationshipPage_ > 0, grid_.RelationshipArrow(true),
               (relationshipPage_ + 1) * capacity < total);
    } else if (currentSubpanel_ == Subpanel::Interests && selected && selected->Career) {
        const auto indices = Layout::InterestIndices(selected->Career->Age);
        const int capacity = grid_.InterestCapacity();
        const int total = static_cast<int>(indices.size());
        for (int slot = 0; slot < capacity && interestPage_ * capacity + slot < total; slot++) {
            const int interest = indices[static_cast<std::size_t>(interestPage_ * capacity + slot)];
            const CGRect rect = Offset(grid_.Interest(slot), top);
            if (rect.Contains(point)) {
                at(rect, ui_.Strings.InterestTip(interest, Layout::Interests[static_cast<std::size_t>(interest)]));
                return result;
            }
        }
        arrows(grid_.InterestArrow(false), interestPage_ > 0, grid_.InterestArrow(true),
               (interestPage_ + 1) * capacity < total);
    } else if (currentSubpanel_ == Subpanel::Inventory && selected && selected->Inventory) {
        constexpr std::array<int, 3> tips{1, 2, 0};
        for (int i = 0; i < 3; i++) {
            const CGRect rect = Offset(InventorySortRect(i), top);
            if (rect.Contains(point)) {
                at(rect, ui_.Strings.InventorySortTip(tips[static_cast<std::size_t>(i)], ""));
                return result;
            }
        }
        const int total = static_cast<int>(Layout::InventoryItems(*selected->Inventory, inventorySort_).size());
        const int capacity = Layout::InventoryCapacity(grid_.Width);
        arrows(InventoryArrowRect(false), inventoryPage_ > 0, InventoryArrowRect(true),
               (inventoryPage_ + 1) * capacity < total);
    }
    return result;
}

bool OriginalGameplayOverlay::PageInterests(CGPoint point, CGSize canvas) {
    Prepare(canvas);
    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (currentSubpanel_ != Subpanel::Interests || !selected || !selected->Career) return false;

    const double top = canvas.Height - 150.0;
    for (const bool next : {false, true}) {
        if (!Offset(grid_.InterestArrow(next), top).Contains(point)) continue;
        const int page = interestPage_ + (next ? 1 : -1);
        const int count = static_cast<int>(Layout::InterestIndices(state_->Selected()->Career->Age).size());
        if (page >= 0 && page * grid_.InterestCapacity() < count) ChooseInterestPage(page);
        return true;
    }
    return false;
}

void OriginalGameplayOverlay::Prepare(CGSize canvas) {
    const Layout::PanelGrid next(canvas.Width);
    if (next == grid_) return;
    const auto previous = grid_;
    grid_ = next;
    if (!state_) return;

    static const std::vector<GameplayPanelState::Relationship> none;
    const auto* selected = state_->Selected();
    const int relationships = static_cast<int>(
        Layout::Relationships(selected && selected->Relationships ? *selected->Relationships : none,
                              relationshipFilter_)
            .size());
    relationshipPage_ = next.ResizedPage(relationshipPage_, previous.RelationshipCapacity, next.RelationshipCapacity,
                                         relationships);
    const int interests = selected && selected->Career
                              ? static_cast<int>(Layout::InterestIndices(selected->Career->Age).size())
                              : 0;
    interestPage_ = next.ResizedPage(interestPage_, previous.InterestCapacity(), next.InterestCapacity(), interests);
    try {
        Update(*state_, std::string(root_));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Control panel: %s\n", error.what());
    }
}

bool OriginalGameplayOverlay::Press(const UIFrame& frame, CGPoint point) {
    const CGPoint local = frame.Local(point);
    const CGSize canvas = frame.Logical();
    if (ui_.BuyMode || ui_.BuildMode || ui_.OptionsMode) {
        for (std::size_t i = 0; i < controls_.size(); i++) {
            if (!ControlRect(i, canvas).Contains(local)) continue;
            if (ui_.ControlChosen) ui_.ControlChosen(OriginalUniversalControl::All[i].Kind);
            return false;
        }
        if (ui_.ModePanelPressed) ui_.ModePanelPressed(local, canvas);
        return false;
    }
    const bool options = ui_.OptionsMode, live = !options && !ui_.PanelMinimized;

    if (live && ui_.SimChosen)
        if (const auto sim = Selection(local, canvas)) {
            ui_.SimChosen(*sim);
            return false;
        }
    if (!options && ui_.CancelChosen)
        if (const auto token = Cancellation(local, canvas)) {
            MarkActionCancelRequested(*token);  // until the server says so itself
            ui_.CancelChosen(*token);
            return false;
        }
    if (!options && HasUncancellableAction(local, canvas)) return false;
    for (std::size_t i = 0; i < controls_.size(); i++) {
        const auto& control = OriginalUniversalControl::All[i];
        if (!ControlRect(i, canvas).Contains(local)) continue;
        if (ui_.ControlChosen) ui_.ControlChosen(control.Kind);
        return false;
    }
    if (!live) return false;

    if (PageInterests(local, canvas) || RelationshipControl(local, canvas)) return false;
    if (ClickRelationship(local, canvas)) {
        if (relationshipPopupId_ && ui_.RelationshipPopupOpened) ui_.RelationshipPopupOpened(*relationshipPopupId_);
        return false;
    }
    if (ClickCareerSummary(local, canvas) || InventoryControl(local, canvas) || ClickSkill(local, canvas) ||
        ClickFameSkill(local, canvas) || ClickPetSkill(local, canvas) || ClickHouseHint(local, canvas) ||
        ClickPersonality(local, canvas))
        return false;
    if (const auto panel = SubpanelAt(local, canvas)) Choose(*panel);
    return false;
}

}  // namespace SimsSDL
