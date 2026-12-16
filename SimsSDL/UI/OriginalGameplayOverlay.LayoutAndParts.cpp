// OriginalGameplayOverlay.LayoutAndParts.cs.
#include <algorithm>
#include <cmath>

#include "Base/Text.hpp"
#include "SimsSDL/Core/PlacementTooltip.hpp"
#include "SimsSDL/LiveUI.hpp"
#include "SimsSDL/UI/OriginalGameplayOverlay.hpp"

namespace SimsSDL {

namespace {

namespace Layout = OriginalGameplayLayout;

CGRect Offset(CGRect rect, double top) { return rect.OffsetBy(0, top); }

UIImage Sheet(const UIImage& image, int columns, int rows) {
    return {image.Texture, {image.Size.Width / columns, image.Size.Height / rows}};
}

bool HasVisibleTooltipText(const std::string& text) { return text.find_first_not_of(" \t\r\n") != std::string::npos; }

UIPart Grown(UIPart part, double progress) {
    if (progress >= 1.0 || part.Rect.Height <= 0.0) return part;
    part.Rect.Y += (1.0 - progress) * 2.0;
    part.Opacity *= static_cast<float>(std::clamp(progress, 0.0, 1.0));
    return part;
}

int LabelWidth(const std::array<UIImage, 5>& images) {
    int max = 0;
    for (const auto& image : images) max = std::max(max, static_cast<int>(image.Size.Width));
    return max;
}

}  // namespace

std::vector<UIPart> OriginalGameplayOverlay::Parts(CGSize canvas, bool panelMinimized) {
    Prepare(canvas);
    const double top = canvas.Height - 150.0;

    std::optional<CGPoint> panelHover;
    if (HoveredPanelPoint) {
        const CGPoint raw = *HoveredPanelPoint;
        if (raw.Y >= 0 && raw.Y < 150)
            panelHover = raw;
        else if (canvas.Height > 150 && raw.Y >= top && raw.Y < canvas.Height)
            panelHover = CGPoint{raw.X, raw.Y - top};
    }
    // The images that have a lit frame for the pointer.
    const auto lights = [this](const std::shared_ptr<UITexture>& texture) {
        const auto is = [&](const UIImage& image) { return image.Texture == texture; };
        return is(people_) || is(salaryButton_) || is(performanceButton_) || is(jobFriendSmiley_) ||
               is(fameFriendSmiley_) || is(jobIcons_) || std::any_of(scrollArrows_.begin(), scrollArrows_.end(), is) ||
               std::any_of(buttons_.begin(), buttons_.end(), is) ||
               std::any_of(relationshipFilters_.begin(), relationshipFilters_.end(), is) ||
               std::any_of(inventorySorts_.begin(), inventorySorts_.end(), is);
    };

    std::vector<UIPart> parts;
    if (!state_) parts.push_back({universal_, {0, top - 33, 220, 183}});
    for (const auto& source : body_) {
        if (panelMinimized && source.Rect.X >= 220.0) continue;
        UIPart part = source;
        if (panelHover && lights(part.Image.Texture) && std::abs(part.UV.X) < 0.001f &&
            std::abs(part.UV.Z - 0.25f) < 0.001f && part.Rect.Contains(*panelHover))
            part.UV.X = 0.50f;
        part.Rect = Offset(part.Rect, top);
        parts.push_back(std::move(part));
    }

    if (!panelMinimized && currentSubpanel_ == Subpanel::Needs && state_ && state_->Selected())
        AppendNeeds(top, static_cast<std::uint64_t>(std::max(0.0, ui_.CurrentUptime()) * 1000.0), parts);

    for (int index = 0; index < ShownActions(canvas.Width); index++) {
        const auto& [action, icon] = queued_[static_cast<std::size_t>(index)];
        const CGRect rect = CurrentActionRect(index);
        if (icon.Texture && action.Icon) {
            const auto columns = static_cast<float>(action.Icon->Columns), rows = static_cast<float>(action.Icon->Rows);
            const auto face = Sheet(icon, action.Icon->Columns, action.Icon->Rows);
            const double w = face.Size.Width, h = face.Size.Height, scale = std::min({1.0, 45 / w, 45 / h});
            const bool portrait = action.Icon->Columns == 3 || action.Icon->Rows == 3 ||
                                  (action.Icon->Columns == 4 && action.Icon->Rows == 3) ||
                                  (std::lround(w) == 35 && std::lround(h) == 41);
            if (portrait)
                parts.push_back({people_, rect, {0, 0, 0.25f, 1}});
            else if (w * scale < 45 || h * scale < 45)
                parts.push_back({thumbTemplate_, rect, {0, 0, 0.25f, 1}});
            // 1x3 portrait sheets keep the neutral face in row 1.
            const float row = action.Icon->Columns == 1 && action.Icon->Rows == 3 ? 1.0f : 0.0f;
            parts.push_back({icon,
                             {rect.MidX() - w * scale / 2.0, rect.MidY() - h * scale / 2.0, w * scale, h * scale},
                             {0, row / rows, 1 / columns, 1 / rows}});
        } else {
            parts.push_back({catalogUnknown_, rect, {0, 0, 0.5f, 1}});
        }
        parts.push_back({iconFrame_, rect, {action.Active ? 0.5f : 0.0f, 0, 0.5f, 1}});
        if (action.CancelRequested) parts.push_back({cancel_, rect});
    }

    if (!panelMinimized) AppendPopup(canvas, parts);
    return parts;
}

// The popup over the panel, at the end of the C#'s Parts.
void OriginalGameplayOverlay::AppendPopup(CGSize canvas, std::vector<UIPart>& parts) const {
    const bool open = motivePopupIndex_ || personalityPopupTrait_ || zodiacPopupActive_ || relationshipPopupId_ ||
                      skillPopupIndex_ || housePopupIndex_ || careerSummaryPopupIndex_;
    if (!open || !personalityPopupTitle_) return;
    const auto& popupTitle = *personalityPopupTitle_;
    const auto& bodyFont = LivePopupBodyFont();
    const int height = std::max(PersonalityPopup::MinimumHeight,
                                24 + ui_.Font.LineHeight() +
                                    bodyFont.LineHeight() * static_cast<int>(personalityPopupLines_.size()));
    const double bottomOffset = relationshipPopupId_ ? 150.0 : 100.0;
    const double fallbackMidX = std::min(canvas.Width - PersonalityPopup::Width / 2.0 - 8.0, 620.0);
    const double popupX = OriginalUIScalingLayout::LivePopupOriginX(livePopupAnchorMidX_.value_or(fallbackMidX),
                                                                    canvas.Width, PersonalityPopup::Width);
    const CGRect rect{popupX, canvas.Height - bottomOffset - height, static_cast<double>(PersonalityPopup::Width),
                      static_cast<double>(height)};

    constexpr double edge = 12.0;
    const std::array<double, 4> xs{rect.X, rect.X + edge, rect.X + rect.Width - edge, rect.X + rect.Width};
    const std::array<double, 4> ys{rect.Y, rect.Y + edge, rect.Y + rect.Height - edge, rect.Y + rect.Height};
    constexpr std::array<float, 4> uv{0.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f};
    for (std::size_t row = 0; row < 3; row++)
        for (std::size_t column = 0; column < 3; column++)
            parts.push_back({livePopupBackground_,
                             {xs[column], ys[row], xs[column + 1] - xs[column], ys[row + 1] - ys[row]},
                             {uv[column], uv[row], uv[column + 1] - uv[column], uv[row + 1] - uv[row]}});

    if (personalityPopupPortrait_) {
        const auto& [portrait, reference] = *personalityPopupPortrait_;
        const CGRect frameRect{std::floor(rect.X + (168.0 - 45.0) / 2.0), std::floor(rect.MidY() - 22.5), 45, 45};
        parts.push_back({people_, frameRect, {0, 0, 0.25f, 1}});
        const auto faceSize = Sheet(portrait, reference.Columns, reference.Rows).Size;
        const auto* selected = state_ ? state_->Selected() : nullptr;
        const int mood = selected ? selected->Mood : 0;
        const int expression = reference.Columns >= 3 ? (mood > 30 ? 1 : mood < -30 ? 2 : 0) : 0;
        parts.push_back({portrait,
                         {std::floor(frameRect.MidX() - faceSize.Width / 2.0),
                          std::floor(frameRect.MidY() - faceSize.Height / 2.0), faceSize.Width, faceSize.Height},
                         {static_cast<float>(expression) / static_cast<float>(reference.Columns), 0,
                          1.0f / static_cast<float>(reference.Columns), 1.0f / static_cast<float>(reference.Rows)}});
    }

    const double textX = rect.X + (personalityPopupPortrait_ ? PersonalityPopup::TextLeft : 15);
    const double bodyStartY = rect.Y + 12.0 + ui_.Font.LineHeight();
    parts.push_back({popupTitle, {textX, rect.Y + 12.0, popupTitle.Size.Width, popupTitle.Size.Height}});
    for (std::size_t index = 0; index < personalityPopupLines_.size(); index++) {
        const auto& line = personalityPopupLines_[index];
        parts.push_back({line, {textX, bodyStartY + static_cast<double>(index) * bodyFont.LineHeight(),
                                line.Size.Width, line.Size.Height}});
    }
}

UIImage OriginalGameplayOverlay::TooltipImage(const std::string& text) {
    if (const auto found = tooltips_.find(text); found != tooltips_.end()) return found->second;
    try {
        return tooltips_.emplace(text, CreateImage(PlacementTooltip::RasterizeHiDpi(text, careerFont_))).first->second;
    } catch (const std::exception&) {
        return {};
    }
}

std::vector<UIPart> OriginalGameplayOverlay::TooltipParts(CGSize canvas) {
    const auto identity = CurrentTooltipIdentity();
    if (suppressedTooltipIdentity_) {
        if (identity == suppressedTooltipIdentity_) return {};
        suppressedTooltipIdentity_.reset();
    }

    const double top = canvas.Height - 150.0;
    const double now = ui_.CurrentUptime();
    const bool quickTips = ui_.QuickTips;
    const auto show = [&](const std::string& text, CGPoint anchor,
                          std::optional<double>& startedAt) -> std::vector<UIPart> {
        const auto progress = PlacementTooltip::Progress(startedAt, quickTips, now);
        if (!progress) return {};
        const auto tooltip = TooltipImage(text);
        if (!tooltip.Texture) return {};
        return {Grown({tooltip, PlacementTooltip::Rect(tooltip.Size, anchor, canvas)}, *progress)};
    };

    const auto* selected = state_ ? state_->Selected() : nullptr;
    if (hoveredInventoryTile_ && selected && selected->Inventory) {
        const int invIndex = *hoveredInventoryTile_;
        const auto items = Layout::InventoryItems(*selected->Inventory, inventorySort_);
        const int capacity = Layout::InventoryCapacity(grid_.Width);
        const int itemIndex = inventoryPage_ * capacity + invIndex;
        if (itemIndex < 0 || itemIndex >= static_cast<int>(items.size()) || invIndex >= capacity) return {};
        const auto& item = *items[static_cast<std::size_t>(itemIndex)];
        const std::string itemTitle = item.Name ? *item.Name : "Unknown Item (" + std::to_string(item.Guid) + ")";
        const std::string itemDesc = item.Description.value_or("");
        std::string text;
        if (HasVisibleTooltipText(itemTitle) && HasVisibleTooltipText(itemDesc))
            text = itemTitle + "\n" + itemDesc;
        else if (HasVisibleTooltipText(itemTitle))
            text = itemTitle;
        else if (HasVisibleTooltipText(itemDesc))
            text = itemDesc;
        else
            return {};
        const CGRect tile = Offset(InventoryTileRect(invIndex), top);
        return show(text, {tile.MidX(), tile.Y - 1.0}, inventoryHoverStartedAt_);
    }

    if (hoveredPeopleTip_ && HasVisibleTooltipText(hoveredPeopleTip_->Text))
        return show(hoveredPeopleTip_->Text, {hoveredPeopleTip_->Rect.MidX(), hoveredPeopleTip_->Rect.Y - 1.0},
                    tipStartedAt_);

    if (hoveredPerson_ && HasVisibleTooltipText(hoveredPerson_->Name))
        return show(hoveredPerson_->Name, {hoveredPerson_->Rect.MidX(), hoveredPerson_->Rect.Y - 1.0},
                    personHoverStartedAt_);

    if (panelTip_) {
        const auto text = ui_.Strings.PanelTip(panelTip_->first, "");
        if (!HasVisibleTooltipText(text)) return {};
        return show(text, {panelTip_->second.MidX(), panelTip_->second.Y - 1.0}, tipStartedAt_);
    }
    return {};
}

std::vector<OriginalGameplayOverlay::Control> OriginalGameplayOverlay::Controls(CGSize canvas, bool panelMinimized) {
    Prepare(canvas);
    std::vector<Control> queueControls;
    for (int index = 0; index < ShownActions(canvas.Width); index++) {
        const auto& action = queued_[static_cast<std::size_t>(index)].Action;
        if (!action.CancelRequested && action.Cancellable)
            queueControls.emplace_back("Cancel " + action.Name.value_or("action"), CurrentActionRect(index));
    }
    if (panelMinimized) return queueControls;

    const double top = canvas.Height - 150.0;
    std::vector<Control> controls;
    const auto add = [&](std::string label, CGRect rect) {
        controls.emplace_back(std::move(label), Offset(rect, top));
    };

    if (state_) {
        const auto household = state_->Household();
        const int count = std::min<int>(Layout::MaxHouseholdPortraits, static_cast<int>(household.size()));
        for (int offset = 0; offset < count; offset++) {
            const auto& sim = *household[static_cast<std::size_t>(offset)];
            add("Select " + sim.Name, Layout::Portrait(offset));
            if (sim.InternalName && !sim.InternalName->empty() &&
                !Base::EqualsOrdinalIgnoreCase(*sim.InternalName, sim.Name))
                add("Select " + *sim.InternalName, Layout::Portrait(offset));
        }
    }
    controls.insert(controls.end(), queueControls.begin(), queueControls.end());

    std::vector<Subpanel> supported;
    for (const auto panel : MainTabSubpanels)
        if (Supports(panel, State())) supported.push_back(panel);
    const auto* selected = state_ ? state_->Selected() : nullptr;
    for (const auto panel : supported)
        add(ui_.Strings.PeoplePanelTip(ButtonIndex(panel), selected, Label(panel)), ButtonRect(ButtonIndex(panel)));
    for (const auto panel : supported) add(std::string("Show ") + Label(panel), ButtonRect(ButtonIndex(panel)));

    if (currentSubpanel_ == Subpanel::Career && Supports(Subpanel::ReportCard, State()))
        add(ui_.Strings.ReportCardLabel(),
            Layout::GetCareerSubpanelLayout(grid_.Width, asianInventoryLayout_).ReportCardRect);

    if (currentSubpanel_ == Subpanel::Career && selected && selected->Career) {
        const auto layout = Layout::GetCareerSubpanelLayout(grid_.Width, asianInventoryLayout_);
        add("Job summary", layout.JobSummaryRect);
        add("Salary summary", layout.SalaryRect);
        add("Performance summary", layout.PerformanceRect);
        if (selected->Career->FriendsNeeded()) add("Friends needed summary", layout.FriendsRect);
        for (std::size_t i = 0; i < Layout::Skills.size() && i < layout.Skills.size(); i++)
            add("Skill " + std::string(Layout::Skills[i]), layout.Skills[i].Label);
    } else if (currentSubpanel_ == Subpanel::House) {
        const auto layout = Layout::GetHouseSubpanelLayout(grid_.Width, asianInventoryLayout_);
        constexpr std::array<const char*, 5> scores{"Size", "Furnishings", "Yard", "Upkeep", "Layout"};
        for (std::size_t i = 0; i < scores.size() && i < layout.ScoreBars.size(); i++)
            add(std::string("House ") + scores[i], layout.ScoreBars[i]);
        constexpr std::array<const char*, 4> info{"Sq. Ft.", "Bedrooms", "Bathrooms", "Lot"};
        for (std::size_t i = 0; i < info.size() && i < layout.InfoRects.size(); i++)
            add(std::string("House ") + info[i], layout.InfoRects[i]);
    } else if (currentSubpanel_ == Subpanel::Fame) {
        const auto layout = Layout::GetFameSubpanelLayout(grid_.Width, asianInventoryLayout_);
        add("Fame level", layout.StarBar);
        add("Fame friends", layout.FriendsRect);
        for (std::size_t i = 0; i < Layout::Skills.size() && i < layout.Skills.size(); i++)
            add("Skill " + std::string(Layout::Skills[i]), layout.Skills[i].Label);
    } else if (currentSubpanel_ == Subpanel::PetSkills) {
        const auto layout = Layout::PetSkillsSubpanelLayout(grid_.Width);
        for (std::size_t i = 0; i < Layout::PetSkills.size() && i < layout.Skills.size(); i++)
            add("Pet skill " + std::string(Layout::PetSkills[i]), layout.Skills[i].Label);
    } else if (currentSubpanel_ == Subpanel::Personality && selected && selected->Personality) {
        const bool pet = (selected->Gender.value_or(0) & 6) != 0;
        const auto layout = Layout::PersonalitySubpanelLayout(
            grid_.Width, LabelWidth(pet ? petTraitLabels_ : traitLabels_), asianInventoryLayout_);
        for (std::size_t i = 0; i < Layout::Traits.size() && i < layout.TraitRects.size(); i++)
            add("Trait " + std::string(Layout::Traits[i]), layout.TraitRects[i]);
    }

    const auto arrows = [&](const std::string& what, CGRect previous, bool hasPrevious, CGRect next, bool hasNext) {
        if (hasPrevious) {
            const auto label = "Previous " + what + " page";
            add(ui_.Strings.PeoplePageTip(0, label), previous);
            add(label, previous);
        }
        if (hasNext) {
            const auto label = "Next " + what + " page";
            add(ui_.Strings.PeoplePageTip(1, label), next);
            add(label, next);
        }
    };

    if (currentSubpanel_ == Subpanel::Relationships) {
        constexpr std::array<const char*, 4> names{"family", "friends", "famous", "all"};
        for (int i = 0; i < 4; i++)
            add(ui_.Strings.RelationshipFilterTip(i, ""), Layout::RelationshipFilterRect(i));
        for (int i = 0; i < 4; i++)
            add(std::string("Filter ") + names[static_cast<std::size_t>(i)] + " relationships",
                Layout::RelationshipFilterRect(i));
        static const std::vector<GameplayPanelState::Relationship> none;
        const auto relationships = Layout::Relationships(
            selected && selected->Relationships ? *selected->Relationships : none, relationshipFilter_);
        const int capacity = grid_.RelationshipCapacity;
        const int total = static_cast<int>(relationships.size());
        for (int slot = 0; slot < capacity && relationshipPage_ * capacity + slot < total; slot++)
            add(relationships[static_cast<std::size_t>(relationshipPage_ * capacity + slot)]->Name,
                RelationshipSlotRect(slot));
        arrows("relationships", grid_.RelationshipArrow(false), relationshipPage_ > 0, grid_.RelationshipArrow(true),
               (relationshipPage_ + 1) * capacity < total);
    } else if (currentSubpanel_ == Subpanel::Inventory && selected && selected->Inventory) {
        constexpr std::array<const char*, 3> names{"magic", "other", "gift"};
        constexpr std::array<int, 3> tips{1, 2, 0};
        const auto label = [&](std::size_t i) { return std::string("Show ") + names[i] + " inventory"; };
        for (std::size_t i = 0; i < 3; i++)
            add(ui_.Strings.InventorySortTip(tips[i], label(i)), InventorySortRect(static_cast<int>(i)));
        for (std::size_t i = 0; i < 3; i++) add(label(i), InventorySortRect(static_cast<int>(i)));
        const auto items = Layout::InventoryItems(*selected->Inventory, inventorySort_);
        const int capacity = Layout::InventoryCapacity(grid_.Width);
        const int total = static_cast<int>(items.size());
        for (int slot = 0; slot < capacity && inventoryPage_ * capacity + slot < total; slot++) {
            const auto& item = *items[static_cast<std::size_t>(inventoryPage_ * capacity + slot)];
            add(item.Name.value_or("Item") + " x" + std::to_string(item.Count), InventoryTileRect(slot));
        }
        arrows("inventory", InventoryArrowRect(false), inventoryPage_ > 0, InventoryArrowRect(true),
               (inventoryPage_ + 1) * capacity < total);
    } else if (currentSubpanel_ == Subpanel::Interests && selected && selected->Career) {
        const auto indices = Layout::InterestIndices(selected->Career->Age);
        const int capacity = grid_.InterestCapacity();
        const int total = static_cast<int>(indices.size());
        for (int slot = 0; slot < capacity && interestPage_ * capacity + slot < total; slot++) {
            const int interest = indices[static_cast<std::size_t>(interestPage_ * capacity + slot)];
            add(ui_.Strings.InterestTip(interest, Layout::Interests[static_cast<std::size_t>(interest)]),
                grid_.Interest(slot));
        }
        arrows("interests", grid_.InterestArrow(false), interestPage_ > 0, grid_.InterestArrow(true),
               (interestPage_ + 1) * capacity < total);
    }
    return controls;
}

std::optional<int> OriginalGameplayOverlay::Selection(CGPoint point, CGSize canvas) const {
    if (!state_) return std::nullopt;
    const double top = canvas.Height - 150.0;
    const auto household = state_->Household();
    const int count = std::min<int>(Layout::MaxHouseholdPortraits, static_cast<int>(household.size()));
    for (int i = 0; i < count; i++)
        if (Offset(Layout::Portrait(i), top).Contains(point)) return household[static_cast<std::size_t>(i)]->Id;
    return std::nullopt;
}

void OriginalGameplayOverlay::UpdatePersonHover(CGPoint point, CGSize canvas) {
    if (state_) {
        const double top = canvas.Height - 150.0;
        const auto household = state_->Household();
        const int count = std::min<int>(Layout::MaxHouseholdPortraits, static_cast<int>(household.size()));
        for (int i = 0; i < count; i++) {
            const CGRect rect = Offset(Layout::Portrait(i), top);
            if (!rect.Contains(point)) continue;
            const auto& sim = *household[static_cast<std::size_t>(i)];
            SetHoveredPerson(Person{sim.Id, sim.TooltipName.value_or(sim.Name), rect});
            return;
        }
    }
    SetHoveredPerson(std::nullopt);
}

int OriginalGameplayOverlay::ShownActions(double width) const {
    return std::min(static_cast<int>(queued_.size()), std::max(0, static_cast<int>((width - 32) / 50)));
}

// The fly animation of the C# is left out.
CGRect OriginalGameplayOverlay::CurrentActionRect(int index) const { return Layout::Action(index); }

void OriginalGameplayOverlay::MarkActionCancelRequested(const std::string& token) {
    for (auto& queued : queued_)
        if (queued.Action.Token == token) queued.Action.CancelRequested = true;
}

std::optional<int> OriginalGameplayOverlay::HoveredActionIndex(CGPoint point, CGSize canvas) const {
    for (int i = 0; i < ShownActions(canvas.Width); i++)
        if (CurrentActionRect(i).Contains(point)) return i;
    return std::nullopt;
}

std::optional<std::string> OriginalGameplayOverlay::Cancellation(CGPoint point, CGSize canvas) const {
    for (int i = 0; i < ShownActions(canvas.Width); i++) {
        const auto& action = queued_[static_cast<std::size_t>(i)].Action;
        if (!action.CancelRequested && action.Cancellable && CurrentActionRect(i).Contains(point)) return action.Token;
    }
    return std::nullopt;
}

bool OriginalGameplayOverlay::HasUncancellableAction(CGPoint point, CGSize canvas) const {
    for (int i = 0; i < ShownActions(canvas.Width); i++) {
        const auto& action = queued_[static_cast<std::size_t>(i)].Action;
        if (!action.CancelRequested && !action.Cancellable && CurrentActionRect(i).Contains(point)) return true;
    }
    return false;
}

bool OriginalGameplayOverlay::ContainsPanel(CGPoint point, CGSize canvas, bool panelMinimized) {
    if (CGRect{0, canvas.Height - 183, 220, 183}.Contains(point)) return true;
    if (panelMinimized) return false;
    return (point.Y >= canvas.Height - 100 && point.X >= 0 && point.X <= canvas.Width) ||
           CGRect{220, canvas.Height - 150, 193, 150}.Contains(point);
}

std::optional<std::string> OriginalGameplayOverlay::CurrentTooltipIdentity() const {
    if (hoveredInventoryTile_)
        return "inv:" + std::to_string(static_cast<int>(inventorySort_)) + ":" + std::to_string(inventoryPage_) + ":" +
               std::to_string(*hoveredInventoryTile_);
    if (hoveredPeopleTip_ && HasVisibleTooltipText(hoveredPeopleTip_->Text))
        return "people:" + hoveredPeopleTip_->Text + ":" + std::to_string(std::lround(hoveredPeopleTip_->Rect.X)) +
               ":" + std::to_string(std::lround(hoveredPeopleTip_->Rect.Y));
    if (hoveredPerson_ && HasVisibleTooltipText(hoveredPerson_->Name))
        return "person:" + std::to_string(hoveredPerson_->Id);
    if (panelTip_ && HasVisibleTooltipText(ui_.Strings.PanelTip(panelTip_->first, "")))
        return "panel:" + std::to_string(panelTip_->first);
    return std::nullopt;
}

CGRect OriginalGameplayOverlay::ButtonRect(int index) const {
    constexpr std::array<CGPoint, 7> positions{CGPoint{421, 81}, {489, 54}, {489, 85}, {489, 116},
                                               {457, 85},        {457, 54}, Layout::InventoryButton};
    const auto i = static_cast<std::size_t>(index);
    return {positions[i].X, positions[i].Y, buttons_[i].Size.Width / 4.0, buttons_[i].Size.Height};
}

CGRect OriginalGameplayOverlay::RelationshipSlotRect(int index) const { return Layout::Relationship(index); }
CGRect OriginalGameplayOverlay::InventorySortRect(int index) const {
    return Layout::InventorySortButton(index, asianInventoryLayout_);
}
CGRect OriginalGameplayOverlay::InventoryTileRect(int index) const {
    return Layout::InventoryTile(index, asianInventoryLayout_);
}
CGRect OriginalGameplayOverlay::InventoryArrowRect(bool next) const {
    return Layout::InventoryArrow(next, grid_.Width, asianInventoryLayout_);
}

}  // namespace SimsSDL
