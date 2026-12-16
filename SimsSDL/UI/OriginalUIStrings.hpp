#pragma once

// OriginalUIStrings.cs: the game's interface text, with the C#'s English fallbacks.
//
// The methods that read gameplay panel data are templates, so that this file does not depend on the panel types:
// a property the C# computes (IsSchool, HasJob, Lifetime, Crush, Friend) is a method, a stored one a member.
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Base/Memory.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"
#include "SimsSDL/Core/Packs.hpp"

namespace SimsSDL {

// STR# chunk id to the strings of one language.
using StringTables = std::unordered_map<std::uint16_t, std::vector<std::string>>;

class OriginalStringResource {
public:
    // Throws ContentError where TryParse gives nothing. Without `chunks`, the interface's usual ones are read.
    OriginalStringResource(Base::ByteSpan data, int languageCode,
                           const std::optional<std::set<std::uint16_t>>& chunks = std::nullopt);
    static std::optional<OriginalStringResource> TryParse(
        Base::ByteSpan data, int languageCode, const std::optional<std::set<std::uint16_t>>& chunks = std::nullopt);

    const StringTables& Tables() const { return tables_; }

private:
    explicit OriginalStringResource(StringTables tables) : tables_(std::move(tables)) {}

    StringTables tables_;
};

class OriginalUIStrings {
public:
    struct NamedText {
        std::string Name, Description;
    };
    struct TitledText {
        std::string Title, Description;
    };
    struct HelpTopic {
        std::string Title, Text;
    };
    struct TitleMessage {
        std::string Title, Message;
    };
    struct TerrainItem {
        int Price = 0;
        std::string Name, Description;
    };

    static const std::vector<int> SplashProgressOrder;

    explicit OriginalUIStrings(const GameContent& content);
    static StringTables CreditBlocks(const GameContent& content);

    std::string SplashCopyright() const;
    std::optional<std::string> SplashProgress(int position) const;
    std::vector<std::string> SplashProgressSequence(int startIndex = 3) const;
    double PausedTimeoutSeconds() const;

    std::optional<NamedText> PersonalityPopup(int trait, int value, bool pet) const;
    std::optional<TitledText> SkillPopup(int index) const;
    // `career` is GameplayPanelState.Career.
    template <class Career>
    std::optional<TitledText> CareerSummaryPopup(int index, const Career& career) const;
    std::string PetSkillTitle(int index, bool cat = false, std::string_view fallback = "") const;
    std::optional<TitledText> PetSkillPopup(int index, bool cat = false) const;
    std::optional<TitledText> ZodiacPopup(int zodiac) const;
    // `relationship` is GameplayPanelState.Relationship. `zodiacOf(relationship, stored)` is
    // OriginalGameplayLayout.Zodiac(relationship.Personality, stored), and `signs` is its Signs.
    template <class Relationship, class ZodiacOf, class Signs>
    std::optional<TitledText> RelationshipPopup(const Relationship& relationship, ZodiacOf zodiacOf,
                                                const Signs& signs) const;
    TitleMessage AwayLeaveWithoutSavingConfirmation(int house, int lotTransitInfo) const;
    std::string CatalogCategoryTip(int index, bool room, std::string_view fallback) const;
    std::string CatalogFunctionSubsortTip(int category, int index, std::string_view fallback) const;
    std::string BuildToolTip(int index, std::string_view fallback) const;
    // `mode` is TerrainBrushMode, in the C#'s order: Lower, Level, Raise, Grass.
    template <class Mode>
    TerrainItem TerrainCatalogItem(Mode mode) const {
        return TerrainCatalogItemAt(static_cast<int>(mode));
    }
    std::string InterestTip(int index, std::string_view fallback) const;
    std::optional<std::string> MotiveHelp(int index, bool pet = false) const;
    // `selected` is GameplayPanelState.Sim or null.
    template <class Person>
    std::string PeoplePanelTip(int index, const Person* selected, std::string_view fallback) const;
    std::vector<HelpTopic> HelpTopics() const;
    std::string InventoryTitle() const;
    std::string NeedsTitle() const;
    std::string RelationshipsTitle() const;
    std::string PersonalityTitle() const;
    std::string PersonalityTraitLabel(int index, bool pet = false, std::string_view fallback = "") const;
    std::string MotiveLabel(int index, bool pet = false, std::string_view fallback = "") const;
    std::string HouseLabel(int index, std::string_view fallback) const;
    std::string HouseLotSize(int index, std::string_view fallback) const;
    std::optional<TitledText> HouseHint(int index) const;
    std::string CorruptedFileMessage(std::string_view path) const;

    // Puts the arguments in the places of %s and %d, in order.
    static std::string Format(std::string_view format, const std::vector<std::string>& arguments);
    static std::string Simoleons(int amount);
    // "(x;y)"
    static std::optional<CGPoint> Point(std::string_view value);

    std::string CareerSkill(std::string_view name) const;
    std::string CareerUnemployed() const;
    std::string CareerUnavailable(bool performance = false) const;
    std::string CareerNeedFriends(int count) const;
    std::string CareerJobLabel() const;
    std::string PetSkillsTitle() const;
    std::string FameHeader() const;
    std::string FameNeedFriends(std::string_view starPower, int needed) const;
    std::optional<TitledText> FameLevelPopup(int level) const;
    std::optional<TitledText> FameFriendsPopup() const;
    std::optional<TitledText> ReportCardPopup() const;
    std::string ReportCardLabel() const;
    std::string InterestsTitle() const;
    std::string Control(std::string_view key) const;

    // The rest are one string each.
    std::string PhoneBookCallVerb() const;
    std::string PhoneBookCallButton() const;
    std::string PhoneBookDoesNotKnowAnyone() const;
    std::string Camera(int index, std::string_view fallback) const;
    std::string PictureInPictureTip() const;
    std::string PausedText() const;
    std::string Album(int index, std::string_view fallback) const;
    std::string AlbumDescription() const;
    std::string InsufficientFunds() const;
    std::string Family(int index, std::string_view fallback) const;
    std::string FamilyCancelConfirmationTitle() const;
    std::string FamilyCancelConfirmationMessage() const;
    std::string FamilyDoneConfirmationTitle() const;
    std::string FamilyDoneConfirmationMessage() const;
    std::string FamilyDeleteConfirmationTitle() const;
    std::string FamilyDeleteConfirmationMessage() const;
    std::string Sim(int index, std::string_view fallback) const;
    std::string Sign(int index, std::string_view fallback) const;
    std::string SaveHouseTitle() const;
    std::string SaveConfirmationMessage() const;
    std::string LoadHouseTitle() const;
    std::string LoadConfirmationMessage() const;
    std::string QuitTitle() const;
    std::string QuitSaveTitle() const;
    std::string ResetTutorialTitle() const;
    std::string ResetTutorialMessage() const;
    std::string ResetTutorialFailedMessage() const;
    std::string QuitMessage() const;
    std::string SaveBeforeQuitMessage() const;
    std::string SaveFailedMessage() const;
    std::string LoadFailedMessage() const;
    std::string PickFamily(int index, std::string_view fallback) const;
    std::string PurchaseHouseTitle() const;
    std::string PurchaseHouseMessage() const;
    std::string VacantLotTitle() const;
    std::string MissingPackTip(int index, std::string_view fallback) const;
    std::string ReturnTip(std::string_view fallback) const;
    std::string RelationshipFilterTip(int index, std::string_view fallback) const;
    std::string InventorySortTip(int index, std::string_view fallback) const;
    std::string PeoplePageTip(int index, std::string_view fallback) const;
    std::string CatalogBackTip(std::string_view fallback) const;
    std::string PeopleRatingTip(int index, std::string_view fallback) const;
    std::string PanelTip(int index, std::string_view fallback) const;
    std::string RoofString(int index, std::string_view fallback) const;
    std::string BudgetCategory(int index, std::string_view fallback) const;
    std::string BudgetLabel(int index, std::string_view fallback) const;
    std::string NeighborhoodButtonTip(int index, std::string_view fallback) const;
    std::string BulldozeTitle() const;
    std::string BulldozeMessage() const;
    std::string RezoneTitle() const;
    std::string RezoneMessage() const;
    std::string ZoningType(int index) const;
    std::string RezoneEvictTitle() const;
    std::string RezoneEvictMessage() const;
    std::string RezoneBulldozeTitle() const;
    std::string RezoneBulldozeMessage() const;
    std::string EvictTitle() const;
    std::string VacationEvictTitle() const;
    std::string VacationEvictMessage() const;
    std::string EvictMessage() const;
    std::string EvictFailedMessage() const;
    std::string NothingToBulldozeTitle() const;
    std::string NothingToBulldozeMessage() const;
    std::string OutfitText(bool pet, int index, std::string_view fallback) const;
    std::string SorryTitle() const;
    std::string CannotAffordMessage() const;
    std::string MoveInErrorTitle() const;
    std::string MoveInErrorMessage() const;
    std::string CommunityLotTitle() const;
    std::string CommunityLotMessage() const;
    std::string HouseOccupiedTitle() const;
    std::string HouseOccupiedMessage() const;
    std::string ImportFamilyTitle() const;
    std::string CorruptedFileTitle() const;
    std::string NeighborhoodRollover(int index, std::string_view fallback) const;
    std::string FatalErrorTitle() const;
    std::string YesButton() const;
    std::string CancelButton() const;
    std::string NoButton() const;
    std::string OkButton() const;
    std::string SaveMenuTitle() const;
    std::string LoadMenuTitle() const;
    std::string OptionString(int index, std::string_view fallback) const;
    std::string SoundOptionsTitle() const;
    std::string SoundEffectVolume() const;
    std::string SoundMusicVolume() const;
    std::string SoundVoiceVolume() const;
    std::string CareerSchool() const;

private:
    std::string PeoplePanelName(int stringIndex, std::string_view fallback) const;
    // A string of UIText.iff, or the fallback where it is missing or blank.
    std::string Value(std::uint16_t table, int index, std::string_view fallback) const;
    TerrainItem TerrainCatalogItemAt(int mode) const;

    StringTables tables_;
    int languageCode_ = 1;
    std::optional<std::string> inventoryTitleText_;
    std::vector<std::string> motiveLabels_, petMotiveLabels_, personalityStrings_, relationshipStrings_,
        petPersonalityStrings_, peoplePanelNames_, houseLabels_, houseSizes_, housePopupText_, buildTooltips_,
        interestTooltips_, jobLabels_, jobPopupText_, fameStrings_, petSkillPopupTitles_, petSkillPopupDescriptions_,
        reportCardStrings_;
    std::optional<std::string> reportCardTitleText_;
    std::vector<std::string> terrainCatalogStrings_, awayLeaveDowntown_, awayLeaveVacation_, awayLeaveCommunity_,
        awayLeaveStudioTown_, awayLeaveMagicTown_;
};

template <class Career>
std::optional<OriginalUIStrings::TitledText> OriginalUIStrings::CareerSummaryPopup(int index,
                                                                                   const Career& career) const {
    const auto LiveEntry = [&](int entry) -> const std::string* {
        if (entry < 0 || entry >= static_cast<int>(jobPopupText_.size())) return nullptr;
        const auto& text = jobPopupText_[static_cast<std::size_t>(entry)];
        return text.empty() ? nullptr : &text;
    };
    const auto Pair = [&](int title, int description) -> std::optional<TitledText> {
        const auto* first = LiveEntry(title);
        const auto* second = LiveEntry(description);
        if (!first || !second) return std::nullopt;
        return TitledText{*first, *second};
    };

    if (index < 0 || index > 3) return std::nullopt;

    const bool hasAdultJob = career.HasJob() && !career.IsSchool();
    if (index == 0) {
        if (!hasAdultJob) return Pair(12, 13);

        const auto* format = LiveEntry(23);
        if (!format || !career.StartHour || !career.EndHour) return std::nullopt;

        const auto FormatHour = [&](int hour) {
            if (languageCode_ == 1 || languageCode_ == 2 || languageCode_ == 19) {
                const int hour12 = hour % 12 == 0 ? 12 : hour % 12;
                return std::to_string(hour12) + ":00 " + PanelTip(hour < 12 ? 21 : 22, hour < 12 ? "AM" : "PM");
            }
            return (hour >= 0 && hour < 10 ? "0" : "") + std::to_string(hour) + ":00";
        };
        const auto Replace = [](std::string& text, std::string_view from, const std::string& to) {
            for (auto at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
                text.replace(at, from.size(), to);
        };

        std::string description = *format;
        Replace(description, "$Start", FormatHour(*career.StartHour));
        Replace(description, "$End", FormatHour(*career.EndHour));
        Replace(description, "$CarTime", FormatHour((*career.StartHour + 23) % 24));
        if (career.JobDescription && !career.JobDescription->empty()) description += "\n" + *career.JobDescription;

        std::string title;
        if (career.Title) title = *career.Title;
        return TitledText{title, description};
    }

    if (index == 1) return Pair(14, hasAdultJob ? 15 : 24);
    if (index == 3) return Pair(18, 19);
    if (!LiveEntry(16)) return std::nullopt;

    int descriptionIndex = 22;
    if (hasAdultJob) {
        const int rating = career.Performance < -60   ? 0
                           : career.Performance < -30 ? 1
                           : career.Performance < 30  ? 2
                           : career.Performance < 60  ? 3
                                                      : 4;
        constexpr int TopLevel[] = {27, 28, 29, 30, 31};
        constexpr int Promotable[] = {17, 20, 21, 25, 26};
        descriptionIndex = career.NextLevelRequirements ? Promotable[rating] : TopLevel[rating];
    }
    return Pair(16, descriptionIndex);
}

template <class Relationship, class ZodiacOf, class Signs>
std::optional<OriginalUIStrings::TitledText> OriginalUIStrings::RelationshipPopup(const Relationship& relationship,
                                                                                  ZodiacOf zodiacOf,
                                                                                  const Signs& signs) const {
    if (relationshipStrings_.size() < 15) return std::nullopt;

    const int lifetime = relationship.Lifetime() < -100  ? -100
                         : relationship.Lifetime() > 100 ? 100
                                                         : relationship.Lifetime();
    const int level = (lifetime + 99) / 40 < 0 ? 0 : (lifetime + 99) / 40 > 4 ? 4 : (lifetime + 99) / 40;
    constexpr int Mapping[] = {0, 3, 1, 4, 2};
    const int index = Mapping[level];
    const int pair = index == 2 && relationship.Crush() ? 13 : index == 2 && relationship.Friend() ? 11 : 1 + index * 2;

    std::string details = relationship.Name;
    if (!details.empty()) {
        const int stored = relationship.Zodiac ? *relationship.Zodiac : 0;
        if (stored >= 0) {
            const int zodiac = zodiacOf(relationship, stored);
            details += " (" + Sign(zodiac - 1, signs[static_cast<std::size_t>(zodiac - 1)]) + ")";
        }
        details += " -- ";
    }
    if (relationship.Description) details += *relationship.Description;

    return TitledText{relationshipStrings_[static_cast<std::size_t>(pair)],
                      relationshipStrings_[static_cast<std::size_t>(pair + 1)] + "\n\n" + details};
}

template <class Person>
std::string OriginalUIStrings::PeoplePanelTip(int index, const Person* selected, std::string_view fallback) const {
    int stringIndex = index;
    if ((index == 2 || index == 5 || index == 6) && selected) {
        if (selected->Gender && (*selected->Gender & 6) != 0)
            stringIndex = index == 2 ? 7 : 9;
        else if (selected->Career && selected->Career->Age > 0 && selected->Career->Age < 18)
            stringIndex = index == 2 ? 8 : index == 5 ? 5 : 6;
        else
            stringIndex = index == 2 ? 2 : index == 5 ? 5 : 6;
    }
    return PeoplePanelName(stringIndex, fallback);
}

}  // namespace SimsSDL
