#include "SimsSDL/UI/OriginalGameplayOverlay.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "Base/File.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "SimsSDL/LiveUI.hpp"

namespace SimsSDL {

namespace {

namespace Layout = OriginalGameplayLayout;

// The corners of catalog frames are not part of the picture.
Base::Bytes MaskIconFrameCorners(Base::Bytes pixels, int width, int height, int columns, int rows) {
    const int cellWidth = width / std::max(1, columns), cellHeight = height / std::max(1, rows);
    const bool people = cellWidth == 35 && cellHeight == 41;
    if (!people && (cellWidth != 45 || cellHeight != 45)) return pixels;
    for (int y = 0; y < height; y++) {
        const int cy = y % cellHeight, dy = std::min(cy, cellHeight - 1 - cy);
        for (int x = 0; x < width; x++) {
            const int cx = x % cellWidth, dx = std::min(cx, cellWidth - 1 - cx);
            if (people ? dx == 0 && dy == 0 : dy < 3 && dy + dx < 3) {
                const auto offset = static_cast<std::size_t>(y * width + x) * 4;
                std::fill_n(pixels.begin() + static_cast<std::ptrdiff_t>(offset), 4, 0);
            }
        }
    }
    return pixels;
}

std::string Grouped(int value) {
    std::string digits = std::to_string(std::llabs(static_cast<long long>(value)));
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3)
        digits.insert(static_cast<std::size_t>(at), 1, ',');
    return (value < 0 ? "-" : "") + digits;
}

UIImage SolidBar(int width, int height, int fill, Layout::Rgb green, Layout::Rgb red) {
    Base::Bytes pixels(static_cast<std::size_t>(width * height * 4));
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            auto color = x < fill ? green : red;
            if (width - fill > 1 && x == fill - 1) color = {};
            const auto offset = static_cast<std::size_t>(y * width + x) * 4;
            pixels[offset] = color.X;
            pixels[offset + 1] = color.Y;
            pixels[offset + 2] = color.Z;
            pixels[offset + 3] = 255;
        }
    }
    return CreateImage(width, height, pixels);
}

std::array<int, 8> MotiveVector(const GameplayPanelState::Sim& sim) {
    std::array<int, 8> values{};
    for (std::size_t i = 0; i < values.size(); i++) {
        const auto found = sim.Motives.find(Layout::Motives[i]);
        values[i] = found == sim.Motives.end() ? 0 : std::clamp(found->second, -100, 100);
    }
    return values;
}

UIImage Sheet(const UIImage& image, int columns, int rows) {
    return {image.Texture, {image.Size.Width / columns, image.Size.Height / rows}};
}

void ReplaceAll(std::string& text, std::string_view from, const std::string& to) {
    for (auto at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
        text.replace(at, from.size(), to);
}

}  // namespace

int OriginalGameplayOverlay::ButtonIndex(Subpanel subpanel) {
    switch (subpanel) {
        case Subpanel::Relationships: return 1;
        case Subpanel::House: return 3;
        case Subpanel::Personality: return 4;
        case Subpanel::Career:
        case Subpanel::Fame:
        case Subpanel::PetSkills:
        case Subpanel::ReportCard: return 2;
        case Subpanel::Interests: return 5;
        case Subpanel::Inventory: return 6;
        default: return 0;
    }
}

const char* OriginalGameplayOverlay::Label(Subpanel subpanel) {
    switch (subpanel) {
        case Subpanel::Needs: return "Needs";
        case Subpanel::Relationships: return "Relationships";
        case Subpanel::House: return "House";
        case Subpanel::Personality: return "Personality";
        case Subpanel::Career: return "Career";
        case Subpanel::Fame: return "Fame";
        case Subpanel::PetSkills: return "Pet Skills";
        case Subpanel::Interests: return "Interests";
        case Subpanel::Inventory: return "Inventory";
        case Subpanel::ReportCard: return "Report Card";
    }
    return "";
}

UIImage OriginalGameplayOverlay::Bitmap(const std::string& asset, bool blue) const {
    const SimsBitmap bitmap(ui_.Content.Read("UIGraphics/" + asset));
    return CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), true, blue);
}

UIImage OriginalGameplayOverlay::Text(const std::string& value, const SimsBitmapFont& font, std::uint8_t r,
                                      std::uint8_t g, std::uint8_t b) {
    const TextKey key{&font, std::uint32_t{r} << 16 | std::uint32_t{g} << 8 | b, value};
    if (const auto found = texts_.find(key); found != texts_.end()) return found->second;
    const auto old = oldTexts_.find(key);
    return texts_.emplace(key, old != oldTexts_.end() ? old->second : CreateImage(font.RasterizeHiDpi(value, r, g, b, 0)))
        .first->second;
}

OriginalGameplayOverlay::OriginalGameplayOverlay(LiveUI& ui)
    : ui_(ui),
      careerFont_(ui.Content.Read("UIGraphics/Fonts/variablesans_07.ffn")),
      clockFont_(ui.Content.Read("UIGraphics/Fonts/variablesans_08.ffn")),
      zodiacFont_(ui.Content.Read("UIGraphics/Fonts/variablesans_12.ffn")),
      asianInventoryLayout_(Layout::UsesAsianInventoryLayout(ui.Content.Language().Code)) {
    const SimsTarga base(ui.Content.Read("UIGraphics/cpanel/Backgrounds/UniversalBack.tga"));
    universal_ = CreateImage(base.Width(), base.Height(), base.Rgba());
    patch_ = Bitmap("cpanel/Backgrounds/LivePatch.bmp");
    gadget_ = Bitmap("cpanel/Backgrounds/LiveGadget.bmp");
    people_ = Bitmap("cpanel/People/PeopleTemplate.bmp");
    unknown_ = Bitmap("cpanel/Buttons/UnknownFace.bmp");
    iconFrame_ = Bitmap("cpanel/Buttons/IconFrame.bmp", true);
    const auto masked = [this](const std::string& asset, int columns) {
        const SimsBitmap bitmap(ui_.Content.Read("UIGraphics/cpanel/" + asset));
        return CreateImage(bitmap.Width(), bitmap.Height(),
                           MaskIconFrameCorners(bitmap.Rgba(), bitmap.Width(), bitmap.Height(), columns, 1), true);
    };
    thumbTemplate_ = masked("Catalog/ThumbTemplate.bmp", 4);
    catalogUnknown_ = masked("CatalogUnknown.bmp", 2);
    cancel_ = Bitmap("Other/QueueCancel.bmp");
    greenBars_ = Bitmap("cpanel/Greenbars.bmp");
    redBars_ = Bitmap("cpanel/Redbars.bmp");
    divider_ = CreateImage(2, 1, Base::Bytes{0, 0, 42, 255, 74, 90, 148, 255});
    try {
        divider_ = Bitmap("cpanel/Backgrounds/OptionsToothpkVert.bmp");
    } catch (const std::exception&) {
    }
    const std::array<const char*, 7> buttons{"Mood", "Relationship", "Job", "House", "Personality", "Interest", "Gift"};
    for (std::size_t i = 0; i < buttons.size(); i++)
        buttons_[i] = Bitmap(std::string("cpanel/Buttons/") + buttons[i] + ".bmp");
    for (std::size_t i = 0; i < labels_.size(); i++) {
        const int index = static_cast<int>(i);
        labels_[i] = Text(ui.Strings.MotiveLabel(index, false, Layout::Motives[i]), clockFont_);
        petLabels_[i] = Text(ui.Strings.MotiveLabel(index, true, Layout::Motives[i]), clockFont_);
    }
    needsTitle_ = Text(ui.Strings.NeedsTitle(), ui.Font);

    const auto panel = [this](const std::string& asset) { return Bitmap("cpanel/" + asset); };
    personalityBackground_ = panel("Backgrounds/PersBkg.bmp");
    personalityBars_ = panel("HouseSubBars.bmp");
    houseBarsOff_ = panel("Backgrounds/HouseSubBarsOff.BMP");
    livePopupBackground_ = panel("Backgrounds/PopupInfoTiles.bmp");
    skillBars_ = panel("JobSubBars.bmp");
    skillBarsOff_ = panel("Backgrounds/JobSubBarsOff.bmp");
    skillHighlight_ = CreateImage(1, 1, Base::Bytes{0xc3, 0xcd, 0xcd, 0xff});
    jobIcons_ = panel("Buttons/JobIconMultiButton.BMP");
    try {
        const SimsBitmap fan(ui.Content.Read("ExpansionPack8/seasons-career-icons.bmp"));
        const auto image = CreateImage(fan.Width(), fan.Height(), fan.Rgba(), true);
        const double row = jobIcons_.Size.Height / 22.0;
        if (image.Size.Width == jobIcons_.Size.Width && image.Size.Height >= row &&
            std::fmod(image.Size.Height, row) == 0)
            fanJobIcons_ = image;
    } catch (const std::exception&) {
    }
    salaryButton_ = panel("Buttons/SalaryButton.bmp");
    performanceButton_ = panel("Buttons/PerformanceButton.bmp");
    jobFriendSmiley_ = panel("Buttons/JobFriendSmiley.bmp");
    fameBars_ = panel("FameSubBars.bmp");
    fameBarsOff_ = panel("Backgrounds/FameSubBarsOff.bmp");
    fameFriendSmiley_ = panel("Buttons/FameFriendSmiley.bmp");
    for (std::size_t i = 0; i < interestIcons_.size(); i++)
        interestIcons_[i] = panel("Buttons/Interest" + std::string(Layout::Interests[i]) + ".bmp");
    interestBars_ = panel("InterestBars.bmp");
    interestBackground_ = panel("Backgrounds/InterestBarsBackground.bmp");
    scrollArrows_ = {panel("Buttons/ScrollLeft.bmp"), panel("Buttons/ScrollRight.bmp")};
    relationshipUnknown_ = panel("People/UnknownRel.bmp");
    relationshipIcons_ = {panel("Buttons/Smiley.bmp"), panel("Buttons/Heart.bmp"), panel("Buttons/HeartDeep.bmp")};
    inventorySorts_ = {panel("Buttons/InventoryMagicSort.bmp"), panel("Buttons/InventoryOtherSort.bmp"),
                       panel("Buttons/InventoryGiftSort.bmp")};
    relationshipFilters_ = {panel("Buttons/RelFamilySort.bmp"), panel("Buttons/RelFriendSort.bmp"),
                            panel("Buttons/RelStarSort.bmp"), panel("Buttons/RelAllSort.bmp")};
    missingInventoryIcon_ = panel("Catalog/BackButtons/BackCTwo.bmp");

    for (std::size_t i = 0; i < traitLabels_.size(); i++) {
        const int index = static_cast<int>(i);
        traitLabels_[i] = Text(ui.Strings.PersonalityTraitLabel(index, false, Layout::Traits[i]), clockFont_);
        petTraitLabels_[i] =
            Text(ui.Strings.PersonalityTraitLabel(index, true, i == 4 ? "Friendly" : Layout::Traits[i]), clockFont_);
    }
    for (std::size_t i = 0; i < skillLabels_.size(); i++)
        skillLabels_[i] = Text(ui.Strings.CareerSkill(Layout::Skills[i]), careerFont_);
    constexpr std::array<const char*, 3> DogFallbacks{"House Breaking", "Obedience", "Tricks"};
    constexpr std::array<const char*, 3> CatFallbacks{"Hunting", "Obedience", "Tricks"};
    for (std::size_t i = 0; i < dogSkillLabels_.size(); i++) {
        const int index = static_cast<int>(i);
        dogSkillLabels_[i] = Text(ui.Strings.PetSkillTitle(index, false, DogFallbacks[i]), careerFont_);
        catSkillLabels_[i] = Text(ui.Strings.PetSkillTitle(index, true, CatFallbacks[i]), careerFont_);
    }
    back_ = ui.LoadTexture("UIGraphics/cpanel/Backgrounds/PanelBack.bmp");
    backPatch_ = ui.LoadTexture("UIGraphics/cpanel/Backgrounds/BackPatch.bmp");
    for (const auto& control : OriginalUniversalControl::All)
        controls_.push_back(ui.LoadTexture("UIGraphics/cpanel/Buttons/" + std::string(control.Asset), true));
}

UIImage OriginalGameplayOverlay::Resource(const GameplayPanelState::Image& reference, const std::string& root,
                                          std::map<std::string, UIImage>& used) {
    if (const auto found = used.find(reference.File); found != used.end()) return found->second;
    if (const auto found = resources_.find(reference.File); found != resources_.end() && root == root_)
        return used.emplace(reference.File, found->second).first->second;
    try {
        const std::filesystem::path file(reference.File);
        if (file.filename() != file) throw ContentError("Gameplay image escapes resource directory");
        const auto path = (std::filesystem::path(root) / file).string();
        if (std::filesystem::file_size(path) > 4u * 1024 * 1024) throw ContentError("Gameplay image is too large");
        const SimsBitmap bitmap(Base::ReadAllBytes(path));
        const int width = bitmap.Width(), height = bitmap.Height();
        if (width > 512 || height > 512 || reference.Columns <= 0 || reference.Rows <= 0 ||
            width % reference.Columns != 0 || height % reference.Rows != 0)
            throw ContentError("Invalid gameplay image dimensions");
        const bool alpha = bitmap.HasAlpha();
        const auto image = CreateImage(
            width, height,
            alpha ? bitmap.Rgba()
                  : MaskIconFrameCorners(bitmap.Rgba(), width, height, reference.Columns, reference.Rows),
            !alpha, false, alpha);
        return used.emplace(reference.File, image).first->second;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s: %s\n", reference.File.c_str(), error.what());
        return {};
    }
}

void OriginalGameplayOverlay::Update(GameplayPanelState next, const std::string& root) {
    next.Validate();
    if (!state_ || state_->SelectedSim != next.SelectedSim) ClearLivePopupState();
    if (!Supports(currentSubpanel_, &next)) currentSubpanel_ = Subpanel::Needs;

    const auto nowMs = static_cast<std::uint64_t>(std::max(0.0, ui_.CurrentUptime()) * 1000.0);
    UpdateMotiveTracking(next, nowMs);
    std::map<std::string, UIImage> used;
    oldTexts_ = std::move(texts_);
    texts_.clear();

    std::vector<UIPart> parts{{universal_, {0, -33, 220, 183}},
                              {patch_, {7, -3, patch_.Size.Width, patch_.Size.Height}},
                              {gadget_, {413, 50, 108, 100}}};

    const auto* selected = next.Selected();
    const bool pet = selected && (selected->Gender.value_or(0) & 6) != 0;
    for (int index = 0; index < static_cast<int>(buttons_.size()); index++) {
        if ((pet || !selected) && index >= 5) continue;
        const bool enabled = std::any_of(MainTabSubpanels.begin(), MainTabSubpanels.end(), [&](Subpanel panel) {
            return ButtonIndex(panel) == index && Supports(panel, &next);
        });
        const float column = !enabled ? 0.75f : index == ButtonIndex(currentSubpanel_) ? 0.25f : 0.0f;
        parts.push_back({buttons_[static_cast<std::size_t>(index)], ButtonRect(index), {column, 0, 0.25f, 1}});
    }

    const auto household = next.Household();
    const int count = std::min<int>(Layout::MaxHouseholdPortraits, static_cast<int>(household.size()));
    for (int i = 0; i < count; i++) {
        const auto& sim = *household[static_cast<std::size_t>(i)];
        const CGRect rect = Layout::Portrait(i);
        parts.push_back({people_, rect, {sim.Id == next.SelectedSim ? 0.25f : 0.0f, 0, 0.25f, 1}});
        const auto image = sim.Portrait ? Resource(*sim.Portrait, root, used) : UIImage{};
        if (image.Texture) {
            const auto face = Sheet(image, sim.Portrait->Columns, sim.Portrait->Rows);
            parts.push_back({image,
                             {rect.X + rect.Width / 2 - face.Size.Width / 2,
                              rect.Y + rect.Height / 2 - face.Size.Height / 2, face.Size.Width, face.Size.Height},
                             {0, 0, 1.0f / static_cast<float>(sim.Portrait->Columns),
                              1.0f / static_cast<float>(sim.Portrait->Rows)}});
        } else {
            parts.push_back({unknown_, rect, {0, 0, 0.25f, 1.0f / 3.0f}});
        }
    }

    if (selected || (currentSubpanel_ == Subpanel::House && next.House)) {
        const auto bay = Layout::CenteredBay(grid_.Width);
        for (const auto& x : {bay.DividerLeftX, bay.DividerRightX})
            if (x) parts.push_back({divider_, {*x, 55, 2, 89}});
    }
    if (selected) {
        const int mood = std::clamp(static_cast<int>((selected->Mood + 100) * 0.05472637f - 5.0f), -5, 5);
        constexpr double BarHeight = 25;
        const auto green = [&](double y, double height, double from) {
            parts.push_back({greenBars_, {425, y, 27, height},
                             {0, static_cast<float>(from / BarHeight), 1, static_cast<float>(height / BarHeight)}});
        };
        const auto red = [&](double height) {
            parts.push_back({redBars_, {425, 123, 27, height}, {0, 0, 1, static_cast<float>(height / BarHeight)}});
        };
        if (mood > 0) {
            const double off = (5 - mood) * 5.0;
            green(53 + off, BarHeight - off, off);
        } else if (mood < 0) {
            red(-mood * 5.0);
        } else {
            green(76, 2, BarHeight - 2);
            red(2);
        }
        AppendSubpanel(next, *selected, root, used, parts);
    } else if (currentSubpanel_ == Subpanel::House && next.House) {
        AppendHouseParts(*next.House, parts);
    }

    const auto statusStart = parts.size();
    const int hour = next.Hours % 12 == 0 ? 12 : next.Hours % 12;
    const std::string minutes = (next.Minutes < 10 ? "0" : "") + std::to_string(next.Minutes);
    const auto clock = Text(std::to_string(hour) + ":" + minutes + " " +
                                ui_.Strings.PanelTip(next.Hours < 12 ? 21 : 22, next.Hours < 12 ? "AM" : "PM"),
                            clockFont_, 0x29, 0xe6, 0x5e);
    parts.push_back({clock, {123 - clock.Size.Width / 2, 85, clock.Size.Width, clock.Size.Height}});
    if (next.FamilyFriends) {
        const auto friends = Text(std::to_string(*next.FamilyFriends), clockFont_, 0x29, 0xe6, 0x5e);
        parts.push_back({friends, {80, 132.5, friends.Size.Width, friends.Size.Height}});
    }
    if (next.Budget) {
        const auto money = Text("\xc2\xa7" + Grouped(*next.Budget), ui_.Font, 0x29, 0xe6, 0x5e);
        parts.push_back({money, {178 - money.Size.Width, 125, money.Size.Width, money.Size.Height}});
    }

    status_.assign(parts.begin() + static_cast<std::ptrdiff_t>(statusStart), parts.end());

    std::vector<Queued> queued;
    if (selected) {
        for (const auto& action : selected->Actions) {
            if (!action.Visible) continue;
            queued.push_back({action, action.Icon ? Resource(*action.Icon, root, used) : UIImage{}});
        }
    }
    body_ = std::move(parts);
    queued_ = std::move(queued);
    resources_ = std::move(used);
    root_ = root;
    state_ = std::move(next);
    oldTexts_.clear();

    if (relationshipPopupId_) {
        const auto* sim = state_->Selected();
        const GameplayPanelState::Relationship* target = nullptr;
        if (sim && sim->Relationships)
            for (const auto& relationship : *sim->Relationships)
                if (relationship.NeighborId == *relationshipPopupId_) {
                    target = &relationship;
                    break;
                }
        if (target)
            UpdateRelationshipPopup(*target);
        else
            relationshipPopupId_.reset();
    }
}

void OriginalGameplayOverlay::Choose(Subpanel panel) {
    if (!state_ || !Supports(panel, &*state_)) return;
    if (panel != currentSubpanel_) {
        personalityPopupTrait_.reset();
        zodiacPopupActive_ = false;
        relationshipPopupId_.reset();
        skillPopupIndex_.reset();
        housePopupIndex_.reset();
        careerSummaryPopupIndex_.reset();
        livePopupAnchorMidX_.reset();
        if (motivePopupIndex_) {
            motivePopupIndex_.reset();
            personalityPopupTitle_.reset();
            personalityPopupLines_.clear();
            personalityPopupPortrait_.reset();
        }
    }
    currentSubpanel_ = panel;
    hoveredInventoryTile_.reset();
    inventoryHoverStartedAt_.reset();
    Update(*state_, std::string(root_));
}

std::optional<int> OriginalGameplayOverlay::NeedIndexAtPanelPoint(CGPoint panel, CGSize canvas) {
    Prepare(canvas);
    if (currentSubpanel_ != Subpanel::Needs || !state_ || !state_->Selected()) return std::nullopt;
    for (int i = 0; i < 8; i++)
        if (Layout::NeedRect(i, grid_.Width).Contains(panel)) return i;
    return std::nullopt;
}

void OriginalGameplayOverlay::ClearHoverPopups() {
    ClearLivePopupState();
    ClearInventoryHover();
}

bool OriginalGameplayOverlay::Supports(Subpanel panel, const GameplayPanelState* state) {
    if (!state) return false;
    if (panel == Subpanel::House) return state->House.has_value();
    const auto* selected = state->Selected();
    if (!selected) return false;
    const bool pet = (selected->Gender.value_or(0) & 6) != 0;
    switch (panel) {
        case Subpanel::Needs: return true;
        case Subpanel::Relationships: return selected->Relationships.has_value();
        case Subpanel::Personality: return selected->Personality.has_value();
        case Subpanel::Career: return selected->HasHumanCareer() && !selected->Fame;
        case Subpanel::PetSkills: return selected->HasPetSkills();
        case Subpanel::Fame: return selected->Fame.has_value();
        case Subpanel::Interests: return selected->HasHumanInterests() && !pet;
        case Subpanel::Inventory: return selected->Inventory.has_value() && !pet;
        case Subpanel::ReportCard:
            return selected->Career && selected->Career->IsSchool() && selected->Career->ReportCardGrade;
        default: return false;
    }
}

CGRect OriginalGameplayOverlay::FamilyFriendsRect(int count) const {
    return Layout::FamilyFriendsButton(FundsRect, clockFont_.LineHeight(), clockFont_.TextWidth(std::to_string(count)));
}

UIImage OriginalGameplayOverlay::RelationshipBar(int value, int height) {
    auto& image = relationshipBars_[{std::clamp(value, -100, 100), height}];
    if (!image.Texture) {
        const auto colors = Layout::BarColors(value);
        image = SolidBar(40, height, Layout::RelationshipWidth(value), colors.Green, colors.Red);
    }
    return image;
}

// The part of the C#'s Update for the Sim's subpanel.
void OriginalGameplayOverlay::AppendSubpanel(const GameplayPanelState& next, const GameplayPanelState::Sim& selected,
                                             const std::string& root, std::map<std::string, UIImage>& used,
                                             std::vector<UIPart>& parts) {
    const auto place = [&](const UIImage& image, double x, double y) {
        parts.push_back({image, {x, y, image.Size.Width, image.Size.Height}});
    };
    // A bar of `width` of the 40 units of `image`.
    const auto fill = [&](const UIImage& image, CGRect track, double width) {
        if (width > 0.0)
            parts.push_back({image, {track.X, track.Y, width, track.Height},
                             {0, 0, static_cast<float>(width) / 40.0f, 1}});
    };
    const auto arrows = [&](bool previous, CGRect previousRect, bool following, CGRect followingRect) {
        if (previous) parts.push_back({scrollArrows_[0], previousRect, {0, 0, 0.25f, 1}});
        if (following) parts.push_back({scrollArrows_[1], followingRect, {0, 0, 0.25f, 1}});
    };
    const auto rightAligned = [&](const UIImage& label, CGRect slot) {
        place(label, slot.X + slot.Width - label.Size.Width, slot.Y);
    };
    const auto marker = [&](CGRect bar, double at) {
        parts.push_back({skillHighlight_, {bar.X + at - 1.0, bar.Y, skillHighlight_.Size.Width, bar.Height}});
        parts.push_back({skillHighlight_, {bar.X - 16.0, bar.Y + bar.Height - 1.0, at + 16.0, 1.0}});
    };
    const auto bay = Layout::CenteredBay(grid_.Width);
    const bool pet = (selected.Gender.value_or(0) & 6) != 0;

    if (currentSubpanel_ == Subpanel::Needs) {
        const auto& labels = pet ? petLabels_ : labels_;
        const CGPoint title = Layout::NeedsHeaderOrigin(grid_.Width, asianInventoryLayout_);
        place(needsTitle_, title.X, title.Y);
        for (std::size_t i = 0; i < labels.size(); i++) {
            const CGRect need = Layout::NeedRect(static_cast<int>(i), grid_.Width);
            place(labels[i], need.X + need.Width / 2.0 - labels[i].Size.Width / 2.0,
                  need.Y + (10 - clockFont_.LineHeight()) / 2.0);
        }
    } else if (currentSubpanel_ == Subpanel::House && next.House) {
        AppendHouseParts(*next.House, parts);
    } else if (currentSubpanel_ == Subpanel::Relationships && selected.Relationships) {
        const CGPoint at = Layout::InventoryTitle(asianInventoryLayout_);
        place(Text(ui_.Strings.RelationshipsTitle(), careerFont_), at.X, at.Y);
        const auto relationships = Layout::Relationships(*selected.Relationships, relationshipFilter_);
        const int capacity = grid_.RelationshipCapacity;
        const int total = static_cast<int>(relationships.size());
        relationshipPage_ = std::min(relationshipPage_, grid_.PageCount(total, capacity) - 1);

        for (int i = 0; i < 4; i++)
            parts.push_back({relationshipFilters_[static_cast<std::size_t>(i)], Layout::RelationshipFilterRect(i),
                             {i == static_cast<int>(relationshipFilter_) ? 0.25f : 0.0f, 0, 0.25f, 1}});

        for (int slot = 0; slot < capacity && relationshipPage_ * capacity + slot < total; slot++) {
            const auto& relationship = *relationships[static_cast<std::size_t>(relationshipPage_ * capacity + slot)];
            const CGRect rect = RelationshipSlotRect(slot);
            auto image = relationship.Portrait ? Resource(*relationship.Portrait, root, used) : UIImage{};
            if (!image.Texture) image = relationshipUnknown_;
            const int columns = relationship.Portrait ? relationship.Portrait->Columns : 5;
            const CGSize face = Sheet(image, columns, 1).Size;
            const int expression = std::min(columns - 1, Layout::RelationshipExpression(relationship.Lifetime()));
            parts.push_back(
                {image,
                 {rect.X + rect.Width / 2.0 - face.Width / 2.0, rect.Y, face.Width, face.Height},
                 {static_cast<float>(expression) / static_cast<float>(columns), 0,
                  1.0f / static_cast<float>(columns), 1}});

            place(Text(std::to_string(std::clamp(relationship.Daily(), -100, 100)), careerFont_), rect.X,
                  rect.Y + face.Height - 2.0);
            const double barY = rect.Y + face.Height - 2.0 + careerFont_.LineHeight();
            parts.push_back({RelationshipBar(relationship.Daily(), 2), {rect.X + 2.0, barY, 40, 2}});
            parts.push_back({RelationshipBar(relationship.Lifetime(), 4), {rect.X + 2.0, barY + 4.0, 40, 4}});
            const double valueY = barY + 10.0;
            place(Text(std::to_string(std::clamp(relationship.Lifetime(), -100, 100)), careerFont_), rect.X + 2.0,
                  valueY);

            const double iconY = valueY - 2.0 + careerFont_.LineHeight();
            if (relationship.Friend()) parts.push_back({relationshipIcons_[0], {rect.X + 2.0, iconY, 9, 9}});
            if (relationship.Love() || relationship.Crush())
                parts.push_back(
                    {relationshipIcons_[relationship.Love() ? 2 : 1], {rect.X + 14.0, iconY, 9, 9}});
        }
        arrows(relationshipPage_ > 0, grid_.RelationshipArrow(false), (relationshipPage_ + 1) * capacity < total,
               grid_.RelationshipArrow(true));
    } else if (currentSubpanel_ == Subpanel::Inventory && selected.Inventory) {
        const auto items = Layout::InventoryItems(*selected.Inventory, inventorySort_);
        const int capacity = Layout::InventoryCapacity(grid_.Width);
        const int total = static_cast<int>(items.size());
        inventoryPage_ = std::min(inventoryPage_, grid_.PageCount(total, capacity) - 1);
        const CGPoint at = Layout::InventoryTitle(asianInventoryLayout_);
        place(Text(ui_.Strings.InventoryTitle(), careerFont_), at.X, at.Y);

        for (int i = 0; i < 3; i++)
            parts.push_back({inventorySorts_[static_cast<std::size_t>(i)], InventorySortRect(i),
                             {i == static_cast<int>(inventorySort_) ? 0.25f : 0.0f, 0, 0.25f, 1}});

        for (int slot = 0; slot < capacity && inventoryPage_ * capacity + slot < total; slot++) {
            const auto& item = *items[static_cast<std::size_t>(inventoryPage_ * capacity + slot)];
            const CGRect tile = InventoryTileRect(slot);
            const auto icon = item.Icon ? Resource(*item.Icon, root, used) : UIImage{};
            const CGSize size = icon.Texture ? Sheet(icon, item.Icon->Columns, item.Icon->Rows).Size
                                             : Sheet(missingInventoryIcon_, 2, 1).Size;
            const CGRect rect{tile.X + std::floor((tile.Width - size.Width) / 2.0), tile.Y, size.Width, size.Height};
            if (icon.Texture)
                parts.push_back({icon, rect,
                                 {0, 0, 1.0f / static_cast<float>(item.Icon->Columns),
                                  1.0f / static_cast<float>(item.Icon->Rows)}});
            else
                parts.push_back({missingInventoryIcon_, rect, {0, 0, 0.5f, 1}});
            const auto count = Text(std::to_string(item.Count), careerFont_);
            place(count, tile.X + std::floor((tile.Width - count.Size.Width) / 2.0), tile.Y + size.Height + 3.0);
        }
        arrows(inventoryPage_ > 0, InventoryArrowRect(false), (inventoryPage_ + 1) * capacity < total,
               InventoryArrowRect(true));
    } else if (currentSubpanel_ == Subpanel::Personality && selected.Personality) {
        const auto& traits = *selected.Personality;
        const auto& labels = pet ? petTraitLabels_ : traitLabels_;
        int labelWidth = 0;
        for (const auto& label : labels) labelWidth = std::max(labelWidth, static_cast<int>(label.Size.Width));
        const auto layout = Layout::PersonalitySubpanelLayout(grid_.Width, labelWidth, asianInventoryLayout_);
        place(Text(ui_.Strings.PersonalityTitle(), ui_.Font), layout.HeaderX,
              Layout::InventoryTitle(asianInventoryLayout_).Y);

        const double lw = labelWidth;
        for (std::size_t i = 0; i < labels.size() && i < layout.TraitRects.size(); i++) {
            const auto& label = labels[i];
            const CGRect rect = layout.TraitRects[i];
            const double barX = rect.X + lw + 6.0;
            const double barY = rect.Y + std::max(0, (clockFont_.LineHeight() - 14) / 2);
            place(label, rect.X + lw + 3.0 - label.Size.Width,
                  rect.Y + std::max(0, (14 - clockFont_.LineHeight()) / 2));
            parts.push_back({personalityBackground_, {barX, barY, 40, 14}});
            const auto found = traits.find(Layout::Traits[i]);
            const double width = Layout::PersonalityWidth(found == traits.end() ? 0 : found->second);
            fill(personalityBars_, {barX, barY - 1.0, 40, 16.0}, width);
        }

        if (!pet && selected.Zodiac) {
            const int sign = Layout::Zodiac(traits, *selected.Zodiac) - 1;
            if (sign >= 0 && sign < static_cast<int>(Layout::Signs.size())) {
                const auto name = ui_.Strings.Sign(sign, Layout::Signs[static_cast<std::size_t>(sign)]);
                const double maxWidth = std::max(50.0, bay.Bay.MaxX - layout.ZodiacOrigin.X - 4.0);
                const auto& font = layout.UsesBottomAlignedZodiac || zodiacFont_.TextWidth(name) <= maxWidth
                                       ? zodiacFont_
                                       : ui_.Font;
                const auto image = Text(name, font);
                place(image, layout.ZodiacOrigin.X,
                      layout.UsesBottomAlignedZodiac ? layout.ZodiacOrigin.Y - image.Size.Height
                                                     : layout.ZodiacOrigin.Y);
            }
        }
    } else if (currentSubpanel_ == Subpanel::Interests && selected.Interests && selected.Career) {
        const auto indices = Layout::InterestIndices(selected.Career->Age);
        const int capacity = grid_.InterestCapacity();
        const int total = static_cast<int>(indices.size());
        interestPage_ = std::min(interestPage_, grid_.PageCount(total, capacity) - 1);
        place(Text(ui_.Strings.InterestsTitle(), careerFont_), 525, 50);

        for (int slot = 0; slot < capacity && interestPage_ * capacity + slot < total; slot++) {
            const int index = indices[static_cast<std::size_t>(interestPage_ * capacity + slot)];
            const CGRect rect = grid_.Interest(slot);
            const auto& icon = interestIcons_[static_cast<std::size_t>(index)];
            place(icon, rect.X, rect.Y);
            const CGRect bar{rect.X + icon.Size.Width + 5.0, rect.Y + 5.0, 40.0, 16.0};
            parts.push_back({interestBackground_, bar});
            const auto& values = *selected.Interests;
            const int value = index < static_cast<int>(values.size()) ? values[static_cast<std::size_t>(index)] : 0;
            fill(interestBars_, bar, Layout::PersonalityWidth(value));
        }
        arrows(interestPage_ > 0, grid_.InterestArrow(false), (interestPage_ + 1) * capacity < total,
               grid_.InterestArrow(true));
    } else if (currentSubpanel_ == Subpanel::PetSkills && selected.PetSkills) {
        const auto layout = Layout::PetSkillsSubpanelLayout(grid_.Width);
        place(Text(ui_.Strings.PetSkillsTitle(), careerFont_), layout.HeaderOrigin.X, layout.HeaderOrigin.Y);
        const bool cat = (selected.Gender.value_or(0) & 4) != 0;
        const auto& labels = cat ? catSkillLabels_ : dogSkillLabels_;
        for (std::size_t i = 0; i < labels.size() && i < layout.Skills.size(); i++) {
            rightAligned(labels[i], layout.Skills[i].Label);
            const CGRect bar = layout.Skills[i].Bar;
            parts.push_back({skillBarsOff_, bar});
            const auto found = selected.PetSkills->find(Layout::PetSkills[i]);
            fill(skillBars_, bar,
                 Layout::PetSkillWidth(found == selected.PetSkills->end() ? 0 : found->second));
        }
    } else if (currentSubpanel_ == Subpanel::Career && selected.Skills && selected.Career) {
        const auto& career = *selected.Career;
        const auto layout = Layout::GetCareerSubpanelLayout(grid_.Width, asianInventoryLayout_);
        for (std::size_t i = 0; i < skillLabels_.size() && i < layout.Skills.size(); i++) {
            rightAligned(skillLabels_[i], layout.Skills[i].Label);
            const CGRect bar = layout.Skills[i].Bar;
            parts.push_back({skillBarsOff_, bar});
            const auto found = selected.Skills->find(Layout::Skills[i]);
            const int value = found == selected.Skills->end() ? 0 : found->second;
            fill(skillBars_, bar, Layout::PersonalityWidth(value));
            if (const auto required = Layout::RequiredSkillWidth(static_cast<int>(i), value, career))
                marker(bar, *required);
        }

        const double x = layout.JobIconOrigin.X;
        const double summaryWidth = layout.JobSummaryRect.Width;
        const int row = career.HasJob() && !career.IsSchool() ? std::max(0, career.Type) : 0;
        const double iconHeight = jobIcons_.Size.Height / 22.0, iconWidth = jobIcons_.Size.Width / 4.0;
        const CGRect iconRect{x, layout.JobIconOrigin.Y, iconWidth, iconHeight};
        const int fanRows = fanJobIcons_.Texture ? static_cast<int>(fanJobIcons_.Size.Height / iconHeight) : 0;
        if (row >= 22 && row - 22 < fanRows)
            parts.push_back({fanJobIcons_, iconRect,
                             {0, static_cast<float>(row - 22) / static_cast<float>(fanRows), 0.25f,
                              1.0f / static_cast<float>(fanRows)}});
        else
            parts.push_back({jobIcons_, iconRect,
                             {0, static_cast<float>(std::min(21, row)) / 22.0f, 0.25f, 1.0f / 22.0f}});

        place(Text(ui_.Strings.CareerJobLabel(), careerFont_), layout.HeaderOrigin.X, layout.HeaderOrigin.Y);

        std::string title;
        if (!career.HasJob())
            title = ui_.Strings.CareerUnemployed();
        else if (career.Title && !career.Title->empty())
            title = *career.Title;
        else if (career.IsSchool())
            title = ui_.Strings.CareerSchool();
        const auto lines = careerFont_.WrappedLines(title, std::max(40, static_cast<int>(summaryWidth)));
        const int titleTop = 54 + static_cast<int>(iconHeight);
        const int maxLines =
            std::max(1, (45 - static_cast<int>(iconHeight)) / std::max(1, careerFont_.LineHeight()));
        for (int i = 0; i < std::min(maxLines, static_cast<int>(lines.size())); i++)
            place(Text(lines[static_cast<std::size_t>(i)], careerFont_), x, titleTop + i * careerFont_.LineHeight());

        // A button with its caption, cut off at the width of the column.
        const auto summary = [&](const UIImage& button, double buttonY, double textY, const std::string& value) {
            const double w = button.Size.Width / 4.0, h = button.Size.Height;
            parts.push_back({button, {x, buttonY, w, h}, {0, 0, 0.25f, 1}});
            const auto image = Text(value, careerFont_);
            const double width = std::min(std::max(1.0, summaryWidth - (w + 3.0)), image.Size.Width);
            parts.push_back({image, {x + w + 3.0, textY, width, image.Size.Height},
                             {0, 0, static_cast<float>(width / std::max(1.0, image.Size.Width)), 1}});
        };
        summary(salaryButton_, layout.SalaryRect.Y + std::floor((15.0 - salaryButton_.Size.Height) / 2.0),
                layout.SalaryRect.Y,
                career.HasJob() && !career.IsSchool() ? "\xc2\xa7" + std::to_string(career.Salary.value_or(0))
                                                      : ui_.Strings.CareerUnavailable(false));
        summary(performanceButton_, layout.PerformanceRect.Y, layout.PerformanceRect.Y,
                career.HasJob() && career.PerformanceLabel ? *career.PerformanceLabel
                                                           : ui_.Strings.CareerUnavailable(true));

        if (const auto needed = career.FriendsNeeded()) {
            const auto friends = Text(ui_.Strings.CareerNeedFriends(*needed), careerFont_);
            place(friends, x, layout.FriendsRect.Y);
            parts.push_back({jobFriendSmiley_,
                             {x + friends.Size.Width + 3.0, layout.FriendsRect.Y + 2.0,
                              jobFriendSmiley_.Size.Width / 4.0, jobFriendSmiley_.Size.Height},
                             {0, 0, 0.25f, 1}});
        }
        if (career.IsSchool() && career.ReportCardGrade)
            place(Text(ui_.Strings.ReportCardLabel(), careerFont_), layout.ReportCardRect.X, layout.ReportCardRect.Y);
    } else if (currentSubpanel_ == Subpanel::ReportCard && selected.Career && selected.Career->IsSchool() &&
               selected.Career->ReportCardGrade) {
        const auto title = Text(ui_.Strings.ReportCardLabel(), careerFont_);
        const auto grade = Text(*selected.Career->ReportCardGrade, zodiacFont_);
        place(title, bay.Bay.MinX + (bay.IsFramed() ? 24.0 : 5.0), asianInventoryLayout_ ? 55 : 50);
        place(grade, bay.Bay.MinX + std::floor((bay.Bay.Width() - grade.Size.Width) / 2.0),
              50.0 + std::floor((100.0 - grade.Size.Height) / 2.0));
    } else if (currentSubpanel_ == Subpanel::Fame && selected.Fame) {
        const auto& fame = *selected.Fame;
        const auto layout = Layout::GetFameSubpanelLayout(grid_.Width, asianInventoryLayout_);
        place(Text(ui_.Strings.FameHeader(), careerFont_), layout.HeaderOrigin.X, layout.HeaderOrigin.Y);
        const CGRect track = layout.StarBar;
        parts.push_back({fameBarsOff_, track});
        const double fameWidth = std::clamp(fame.Level, 0, 10) * 8.0;
        if (fameWidth > 0.0)
            parts.push_back({fameBars_, {track.X, track.Y, fameWidth, track.Height},
                             {0, 0, static_cast<float>(fameWidth / 80.0), 1}});

        const auto title = Text(fame.Title, careerFont_);
        parts.push_back({title, {layout.TitleRect.X, layout.TitleRect.Y,
                                 std::min(layout.TitleRect.Width, title.Size.Width), title.Size.Height}});

        for (std::size_t i = 0; i < skillLabels_.size() && i < layout.Skills.size(); i++) {
            rightAligned(skillLabels_[i], layout.Skills[i].Label);
            const CGRect bar = layout.Skills[i].Bar;
            parts.push_back({skillBarsOff_, bar});
            fill(skillBars_, bar, Layout::PersonalityWidth(i < fame.Skills.size() ? fame.Skills[i] : 0));
            const int requirement = i < fame.SkillRequirements.size() ? fame.SkillRequirements[i] : 0;
            if (requirement > 0) marker(bar, requirement * 4.0);
        }

        const CGRect friends = layout.FriendsRect;
        const double w = fameFriendSmiley_.Size.Width / 4.0;
        parts.push_back({fameFriendSmiley_, {friends.X, friends.Y, w, fameFriendSmiley_.Size.Height}, {0, 0, 0.25f, 1}});
        const int half = fame.FriendStarPower;
        const std::string power =
            (half < 0 ? "-" : "") + std::to_string(std::abs(half) / 2) + (half % 2 != 0 ? ".5" : ".0");
        place(Text(fame.FriendStarPower < fame.FriendsNeeded * 2
                       ? ui_.Strings.FameNeedFriends(power, fame.FriendsNeeded)
                       : power,
                   careerFont_),
              friends.X + w + 3.0, friends.Y);
    }
}

void OriginalGameplayOverlay::AppendHouseParts(const GameplayPanelState::HousePanel& values,
                                               std::vector<UIPart>& parts) {
    const auto layout = Layout::GetHouseSubpanelLayout(grid_.Width, asianInventoryLayout_);
    const auto place = [&](const UIImage& image, double x, double y) {
        parts.push_back({image, {x, y, image.Size.Width, image.Size.Height}});
    };
    place(Text(ui_.Strings.HouseLabel(0, "House"), careerFont_), layout.HeaderOrigin.X, layout.HeaderOrigin.Y);

    const std::array<std::optional<int>, 5> scores{values.SizeScore, values.FurnishingsScore, values.YardScore,
                                                   values.UpkeepScore, values.LayoutScore};
    constexpr std::array<const char*, 5> fallbacks{"Size", "Furnishings", "Yard", "Upkeep", "Layout"};
    for (std::size_t i = 0; i < scores.size(); i++) {
        const auto label = Text(ui_.Strings.HouseLabel(static_cast<int>(i) + 1, fallbacks[i]), careerFont_);
        place(label, layout.ScoreLabelRightXs[i] - label.Size.Width, layout.ScoreLabelYs[i]);
        const CGRect bar = layout.ScoreBars[i];
        parts.push_back({houseBarsOff_, bar});
        if (!scores[i]) continue;
        const int width = std::clamp(*scores[i] / 10, 0, 10) * 4;
        if (width > 0)
            parts.push_back({personalityBars_, {bar.X, bar.Y, static_cast<double>(width), bar.Height},
                             {0, 0, static_cast<float>(width) / 40.0f, 1}});
    }

    const auto texts = HouseInfo(values);
    for (std::size_t i = 0; i < texts.size(); i++)
        if (texts[i]) place(Text(*texts[i], careerFont_), layout.InfoRects[i].X, layout.InfoRects[i].Y);
}

// Square feet, bedrooms, bathrooms and lot size, as they are written.
std::array<std::optional<std::string>, 4> OriginalGameplayOverlay::HouseInfo(
    const GameplayPanelState::HousePanel& values) const {
    std::array<std::optional<std::string>, 4> result;
    const std::array<std::optional<int>, 3> counts{values.SquareFeet, values.Bedrooms, values.Bathrooms};
    constexpr std::array<const char*, 3> fallbacks{"Sq. Ft.: %d", "Bedrooms: %d", "Bathrooms: %d"};
    for (std::size_t i = 0; i < counts.size(); i++) {
        if (!counts[i]) continue;
        std::string text = ui_.Strings.HouseLabel(static_cast<int>(i) + 6, fallbacks[i]);
        ReplaceAll(text, "%d", std::to_string(*counts[i]));
        result[i] = std::move(text);
    }
    if (values.LotSize) {
        constexpr std::array<const char*, 3> sizes{"Small", "Medium", "Large"};
        const int lot = *values.LotSize;
        const auto name =
            ui_.Strings.HouseLotSize(lot, lot >= 0 && lot < 3 ? sizes[static_cast<std::size_t>(lot)] : "Large");
        std::string text = ui_.Strings.HouseLabel(9, "Lot: %@");
        ReplaceAll(text, "%s", name);
        ReplaceAll(text, "%@", name);
        result[3] = std::move(text);
    }
    return result;
}

void OriginalGameplayOverlay::UpdateMotiveTracking(const GameplayPanelState& next, std::uint64_t nowMs) {
    const auto household = next.Household();
    const int minute = next.Hours * 60 + next.Minutes;
    const bool clockReset = lastMinute_ && (minute - *lastMinute_ + 1440) % 1440 > 60;
    const bool otherHousehold =
        !trackers_.empty() && std::none_of(household.begin(), household.end(),
                                           [&](const auto* sim) { return trackers_.count(sim->Id) > 0; });
    if (household.empty() || otherHousehold || clockReset) {
        trackers_.clear();
        lastMotives_.clear();
        lastMinute_.reset();
        trackedSelected_.reset();
        for (auto& arrow : arrows_) arrow.Reset(false, nowMs);
        bars_ = {};
    }
    for (auto it = trackers_.begin(); it != trackers_.end();) {
        const bool here = std::any_of(household.begin(), household.end(),
                                      [&](const auto* sim) { return sim->Id == it->first; });
        if (here) {
            ++it;
        } else {
            lastMotives_.erase(it->first);
            it = trackers_.erase(it);
        }
    }

    const int elapsed = lastMinute_ ? (minute - *lastMinute_ + 1440) % 1440 : 0;
    const bool sampled = !household.empty() && (!lastMinute_ || elapsed > 0);
    const int steps = std::min(elapsed, 10);
    for (const auto* sim : household) {
        const auto current = MotiveVector(*sim);
        const auto found = trackers_.find(sim->Id);
        if (found == trackers_.end()) {
            auto& trackers = trackers_[sim->Id];
            for (std::size_t i = 0; i < trackers.size(); i++) trackers[i].Record(current[i]);
        } else if (sampled) {
            const auto previous = lastMotives_.count(sim->Id) ? lastMotives_[sim->Id] : current;
            for (int step = 1; step <= steps; step++) {
                for (std::size_t i = 0; i < current.size(); i++) {
                    const float between = static_cast<float>(previous[i]) +
                                          static_cast<float>(current[i] - previous[i]) *
                                              (static_cast<float>(step) / static_cast<float>(steps));
                    found->second[i].Record(step == steps ? current[i]
                                                          : Layout::MotiveRateTracker::RoundHalfAwayFromZero(between));
                }
            }
        } else {
            continue;
        }
        lastMotives_[sim->Id] = current;
    }
    if (sampled) lastMinute_ = minute;

    const auto* selected = next.Selected();
    if (!selected) {
        if (trackedSelected_) {
            trackedSelected_.reset();
            for (auto& arrow : arrows_) arrow.Reset(false, nowMs);
        }
        return;
    }
    const auto current = MotiveVector(*selected);
    const bool changed = trackedSelected_ != selected->Id;
    trackedSelected_ = selected->Id;
    const auto found = trackers_.find(selected->Id);
    const bool tracked = found != trackers_.end();
    const bool effects = ui_.InterfaceEffects;
    for (std::size_t i = 0; i < current.size(); i++) {
        if (changed) {
            bars_[i].Reset(current[i], nowMs, effects);
            arrows_[i].Reset(tracked, nowMs);
        } else {
            bars_[i].SetValue(current[i], nowMs, effects);
        }
        if (tracked && (changed || sampled)) arrows_[i].Update(found->second[i].Rate(), nowMs, effects);
    }
}

void OriginalGameplayOverlay::AppendNeeds(double top, std::uint64_t nowMs, std::vector<UIPart>& parts) {
    for (std::size_t i = 0; i < bars_.size(); i++) {
        const CGRect need = Layout::NeedRect(static_cast<int>(i), grid_.Width);
        const auto bar = bars_[i].Evaluate(nowMs);
        const int width = Layout::BarWidth(bars_[i].Value());
        const std::array<std::uint32_t, 3> barKey{static_cast<std::uint32_t>(width), bar.GreenRgb, bar.RedRgb};
        auto& barImage = barImages_[i];
        if (!barImage.Image.Texture || barImage.Key != barKey)
            barImage = {barKey, SolidBar(60, 5, width, Layout::MotiveColorRamp::UnpackRgb(bar.GreenRgb),
                                         Layout::MotiveColorRamp::UnpackRgb(bar.RedRgb))};
        parts.push_back({barImage.Image, {need.X + 20, need.Y + 12 + top, 60, 5}});

        const auto arrows = arrows_[i].Evaluate(nowMs);
        if (!arrows.Visible) continue;
        std::array<std::uint32_t, 6> key{arrows.Rising ? 1u : 0u};
        std::copy(arrows.Colors.begin(), arrows.Colors.end(), key.begin() + 1);
        auto& cached = arrowImages_[i];
        if (!cached.Image.Texture || cached.Key != key) {
            Base::Bytes pixels(19 * 5 * 4);
            const CGRect strip = Layout::MotiveArrowStripRect({0, 0, 0, 0}, arrows.Rising);
            for (int arrow = 0; arrow < 5; arrow++) {
                const auto color = arrows.Colors[static_cast<std::size_t>(arrow)];
                if (color == Layout::MotiveArrowBackgroundRgb) continue;
                const auto rgb = Layout::MotiveColorRamp::UnpackRgb(color);
                const int left = static_cast<int>(Layout::MotiveArrowOrigin({0, 0, 0, 0}, arrows.Rising, arrow).X - strip.X);
                for (int y = 0; y < 5; y++) {
                    for (int x = 0; x < 3; x++) {
                        if (!Layout::MotiveArrowMaskPixel(arrows.Rising, x, y)) continue;
                        const auto offset = static_cast<std::size_t>(y * 19 + left + x) * 4;
                        pixels[offset] = rgb.X;
                        pixels[offset + 1] = rgb.Y;
                        pixels[offset + 2] = rgb.Z;
                        pixels[offset + 3] = 255;
                    }
                }
            }
            cached = {key, CreateImage(19, 5, pixels)};
        }
        const CGRect place = Layout::MotiveArrowStripRect(need, arrows.Rising);
        parts.push_back({cached.Image, {place.X, place.Y + top, place.Width, place.Height}});
    }
}

// The strip behind the panel: its left part as it is, one column stretched, and the bevel at the right.
void OriginalGameplayOverlay::AppendBack(const UIFrame& frame, std::vector<UIDraw>& draws) const {
    const CGSize canvas = frame.Logical();
    const auto slices = OriginalUIScalingLayout::GetPanelBackLayout(canvas.Width, true, 800, back_->Width());
    const double top = canvas.Height - 100, left = OriginalUIScalingLayout::PanelBackLayout::PanelOriginX;
    const float column = 1.0f / static_cast<float>(std::max(1, back_->Width()));
    const auto slice = [&](double x, double width, double from, double columns) {
        if (width <= 0) return;
        draws.push_back({back_, ScaledRect({x, top, width, 100}, frame.Scale),
                         {static_cast<float>(from) * column, 0, static_cast<float>(columns) * column, 1}, 1});
    };
    draws.push_back({backPatch_,
                     ScaledRect({168, top, static_cast<double>(backPatch_->Width()),
                                 static_cast<double>(backPatch_->Height())},
                                frame.Scale),
                     {0, 0, 1, 1}, 1});
    slice(left, slices.LeftBodyWidth, 0, slices.LeftBodyWidth);
    slice(left + slices.LeftBodyWidth, slices.StretchBodyWidth, slices.StretchSampleColumn, 1);
    slice(slices.RightCapX, slices.RightCapWidth, slices.RightCapStartColumn, slices.RightCapWidth);
}

CGRect OriginalGameplayOverlay::ControlRect(std::size_t index, CGSize canvas) const {
    const auto& control = OriginalUniversalControl::All[index];
    CGSize size = control.Size;
    if (control.Kind == OriginalUniversalControl::Action::Help)
        size = {controls_[index]->Width() / 4.0, static_cast<double>(controls_[index]->Height())};
    return control.Rect(canvas, size);
}

void OriginalGameplayOverlay::AppendControls(const UIFrame& frame, std::vector<UIDraw>& draws) const {
    const bool live = !ui_.LiveModeLocked && !ui_.BuyMode && !ui_.BuildMode && !ui_.OptionsMode && !ui_.CameraVisible;
    using Action = OriginalUniversalControl::Action;
    for (std::size_t i = 0; i < controls_.size(); i++) {
        const auto& control = OriginalUniversalControl::All[i];
        bool selected = false;
        switch (control.Kind) {
            case Action::Live: selected = live; break;
            case Action::Buy: selected = ui_.BuyMode; break;
            case Action::Build: selected = ui_.BuildMode; break;
            case Action::WallsUp: selected = ui_.WallMode == "up"; break;
            case Action::WallsCutaway: selected = ui_.WallMode == "cutaway"; break;
            case Action::WallsDown: selected = ui_.WallMode == "down"; break;
            case Action::Story1: selected = !ui_.RoofsVisible && ui_.ViewLevel == 1; break;
            case Action::Story2: selected = !ui_.RoofsVisible && ui_.ViewLevel == 2; break;
            case Action::Roofs: selected = ui_.RoofsVisible; break;
            case Action::Options: selected = ui_.OptionsMode; break;
            default: break;
        }
        const bool enabled = control.Kind != Action::Live || !ui_.LiveModeLocked;
        const bool hovered = ui_.HoveredUniversalControl == control.Kind;
        const float state = !enabled ? 3.0f : selected ? 1.0f : hovered ? 2.0f : 0.0f;
        draws.push_back({controls_[i], ScaledRect(ControlRect(i, frame.Logical()), frame.Scale), {state / 4, 0, 0.25f, 1}, 1});
    }
}

UIPart OriginalGameplayOverlay::UniversalBackPart(CGSize canvas) const {
    return {universal_, {0, canvas.Height - 150 - 33, 220, 183}};
}

std::vector<UIPart> OriginalGameplayOverlay::UniversalStatusParts(CGSize canvas) const {
    auto parts = status_;
    for (auto& part : parts) part.Rect = part.Rect.OffsetBy(0, canvas.Height - 150);
    return parts;
}

void OriginalGameplayOverlay::Draw(const UIFrame& frame, std::vector<UIDraw>& draws) {
    if (ui_.BuyMode || ui_.BuildMode || ui_.OptionsMode) {
        AppendBack(frame, draws);
        ui_.DrawEditing(frame, draws);
        AppendControls(frame, draws);
        return;
    }
    const auto parts = Parts(frame.Logical(), ui_.PanelMinimized);
    if (!ui_.PanelMinimized) AppendBack(frame, draws);
    Append(draws, parts, frame.Scale);
    AppendControls(frame, draws);
}

bool OriginalGameplayOverlay::Covers(const UIFrame& frame, CGPoint point) const {
    const CGPoint local = frame.Local(point);
    const CGSize canvas = frame.Logical();
    // The upper universal buttons stick out above the panel.
    if (ui_.BuyMode || ui_.BuildMode || ui_.OptionsMode)
        return local.Y >= canvas.Height - 150 || ContainsPanel(local, canvas);
    for (int i = 0; i < ShownActions(canvas.Width); i++)
        if (CurrentActionRect(i).Contains(local)) return true;
    return ContainsPanel(local, canvas, ui_.PanelMinimized);
}

}  // namespace SimsSDL
