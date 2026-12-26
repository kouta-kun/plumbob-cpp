#pragma once

// GameplayPanel.cs: the panel state of the server's State() and the panel metrics of OriginalGameplayLayout that
// this file adds. GroundTileExtensions.ToGroundTile waits for LotVertex (BuildBrushes.cs).
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Base/Json.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

namespace SimsSDL {

struct GameplayPanelState {
    // IReadOnlyDictionary<string, int>: only looked up.
    using Values32 = std::map<std::string, int, std::less<>>;

    struct Career {
        int Type = 0, Level = 0, Performance = 0, Age = 0, AtWorkSchool = 0;
        std::optional<bool> School;
        std::optional<std::string> Track, Title, JobDescription;
        std::optional<int> Salary, StartHour, EndHour;
        std::optional<std::vector<int>> CurrentLevelRequirements, NextLevelRequirements;
        std::optional<std::string> PerformanceLabel, ReportCardGrade;
        std::optional<int> FamilyFriends;

        bool IsSchool() const { return School.value_or(Age < 18); }
        bool HasJob() const { return IsSchool() || (Type != 0 && Title && !Title->empty()); }
        std::optional<int> FriendsNeeded() const;
        void Validate() const;
    };

    struct Fame {
        int Score = 0, Level = 0;
        std::string Title;
        std::vector<int> Skills, SkillRequirements;
        int FriendStarPower = 0, FriendsNeeded = 0, NextScore = 0;

        void Validate() const;
    };

    struct Image {
        std::string File;
        int Columns = 0, Rows = 0;

        void Validate() const;
    };

    struct HousePanel {
        std::optional<int> SquareFeet, Bedrooms, Bathrooms, LotSize, SizeScore, FurnishingsScore, YardScore,
            UpkeepScore, LayoutScore;
    };

    struct InventoryItem {
        int Type = 0;
        std::uint32_t Guid = 0;
        int Count = 0;
        std::optional<std::string> Name, Description;
        std::optional<Image> Icon;
    };

    struct Relationship {
        struct LivePosition {
            float X = 0, Y = 0;
            int Level = 0;
        };

        int NeighborId = 0;
        std::uint32_t Guid = 0;
        std::string Name;
        std::optional<std::string> Description;
        std::optional<int> Zodiac;
        std::optional<Values32> Personality;
        std::vector<int> Values;
        bool Household = false;
        std::optional<Image> Portrait;
        std::optional<int> ReverseDaily;
        std::optional<bool> Famous, MutualFriend;
        std::optional<LivePosition> Position;

        int Daily() const { return !Values.empty() ? Values[0] : 0; }
        int Lifetime() const { return Values.size() > 2 ? Values[2] : 0; }
        bool Friend() const { return MutualFriend.value_or(Daily() >= 50 && ReverseDaily.value_or(0) >= 50); }
        bool Crush() const { return Values.size() > 1 && Values[1] != 0; }
        bool Love() const { return Values.size() > 3 && Values[3] != 0; }
        void Validate() const;
    };

    struct Action {
        std::optional<std::string> Name;
        std::string Token;
        bool Active = false, Visible = false, Cancellable = false, CancelRequested = false;
        std::optional<Image> Icon;
    };

    struct Sim {
        int Id = 0;
        std::string Name;
        std::optional<std::string> InternalName, TooltipName;
        bool Household = false;
        std::optional<Image> Portrait, PieHead;
        int Mood = 0;
        Values32 Motives;
        std::vector<Action> Actions;
        std::optional<Values32> Personality;
        std::optional<int> PersonType;
        // PersonData gender flags: bit 0x2 = dog, bit 0x4 = cat.
        std::optional<int> Gender;
        std::optional<int> Zodiac;
        std::optional<Values32> Skills;
        // Pet skill aliases repurposing the shared PersonData skill words.
        std::optional<Values32> PetSkills;
        std::optional<GameplayPanelState::Career> Career;
        std::optional<GameplayPanelState::Fame> Fame;
        std::optional<std::vector<int>> Interests;
        std::optional<std::vector<Relationship>> Relationships;
        std::optional<std::vector<InventoryItem>> Inventory;
        std::optional<int> NeighborID;

        bool HasHumanInterests() const;
        bool HasHumanCareer() const;
        bool HasPetSkills() const;
        bool HasHumanPersonality() const;
    };

    int SelectedSim = 0, Hours = 0, Minutes = 0;
    std::optional<int> Budget, FamilyFriends;
    std::vector<Sim> Sims;
    std::optional<bool> CanUndo, CanRedo;
    std::optional<HousePanel> House;

    // JsonSerializer.Deserialize<GameplayPanelState>: unknown members are ignored; a missing required member or a
    // value of the wrong type throws Base::JsonException.
    static GameplayPanelState FromJson(const Base::Json& state);
    // One member of it, read the same way. T is one of the member types above (or a vector of one).
    template <class T>
    static void ReadPart(const Base::Json& json, T& value);

    // Both point into Sims.
    std::vector<const Sim*> Household() const;
    const Sim* Selected() const;

    void Validate() const;
};

namespace OriginalGameplayLayout {

CGRect FamilyFriendsButton(CGRect funds, double fontHeight, double captionWidth);

struct PanelGrid {
    double Width = 0;
    int RelationshipCapacity = 0;
    int InterestColumns = 0;

    PanelGrid() = default;
    explicit PanelGrid(double width);
    int InterestCapacity() const { return InterestColumns * 3; }
    CGRect Interest(int index) const;
    CGRect RelationshipArrow(bool next) const;
    CGRect InterestArrow(bool next) const;
    int PageCount(int items, int capacity) const;
    int ResizedPage(int page, int oldCapacity, int newCapacity, int items) const;
    friend bool operator==(const PanelGrid&, const PanelGrid&) = default;
};

enum class RelationshipFilter { Family, Friends, Famous, All };

// The results point into `values`.
std::vector<const GameplayPanelState::Relationship*> Relationships(
    const std::vector<GameplayPanelState::Relationship>& values, RelationshipFilter filter);

enum class InventorySort { Magic, Other, Gift };

bool Includes(InventorySort sort, int type);
std::vector<const GameplayPanelState::InventoryItem*> InventoryItems(
    const std::vector<GameplayPanelState::InventoryItem>& values, InventorySort sort);

bool UsesAsianInventoryLayout(int languageCode);
CGRect InventorySortButton(int index, bool asian = false);
CGPoint InventoryTitle(bool asian = false);
inline constexpr CGPoint InventoryButton{457, 116};
int InventoryCapacity(double width);
inline constexpr CGSize InventoryTileSize{42, 60};
CGRect InventoryTile(int index, bool asian = false);
CGRect InventoryArrow(bool next, double width, bool asian = false);
CGRect Relationship(int index);
CGRect RelationshipFilterRect(int index);
int RelationshipWidth(int value);
int RelationshipExpression(int value);

inline constexpr std::array<std::string_view, 19> Interests{
    "Travel", "Violence", "Politics", "The60s", "Weather", "Sports", "Music", "Outdoors",
    "Toys", "Aliens", "Pets", "School", "Exercise", "Food", "Parties", "Style", "Charisma", "Health", "Romance",
};

std::vector<int> InterestIndices(int age);

inline constexpr std::array<std::string_view, 6> Skills{"Cooking", "Mechanical", "Charisma", "Body", "Logic",
                                                        "Creativity"};
inline constexpr std::array<std::string_view, 3> PetSkills{"HouseBroken", "Obedience", "Tricks"};

CGRect PetSkillBar(int index);
CGRect PetSkillLabel(int index);
int PetSkillWidth(int value);
CGRect HouseBar(int index);
double HouseScoreLabelY(int index);
double HouseInfoLabelY(int index);
CGRect SkillBar(int index);
CGRect SkillLabel(int index);
CGRect FameSkillBar(int index);
CGRect FameSkillLabel(int index);

inline constexpr CGRect FameStarBar{523, 80, 80, 16};
inline constexpr CGRect FameTitleLabel{523, 95, 102, 16};
inline constexpr CGRect FameFriendsButton{523, 125, 120, 15};

std::optional<int> RequiredSkillWidth(int index, int value, const GameplayPanelState::Career& career);

inline constexpr std::array<std::string_view, 5> Traits{"Neat", "Outgoing", "Active", "Playful", "Nice"};
inline constexpr std::array<std::string_view, 12> Signs{
    "Aries", "Taurus", "Gemini", "Cancer", "Leo", "Virgo",
    "Libra", "Scorpio", "Sagittarius", "Capricorn", "Aquarius", "Pisces",
};

int Zodiac(const GameplayPanelState::Values32& personality, int stored);
std::optional<GameplayPanelState::Values32> ZodiacPersonality(int sign);
int PersonalityWidth(int value);
CGRect Personality(int index, int labelWidth);

inline constexpr std::array<std::string_view, 8> Motives{"Hunger", "Energy", "Comfort", "Fun",
                                                         "Hygiene", "Social", "Bladder", "Room"};

CGRect Portrait(int index);
CGRect Need(int index);
CGRect MoodRatingSegment(bool positive);
CGRect Action(int index);
int BarWidth(int value);

struct Rgb {
    std::uint8_t X = 0, Y = 0, Z = 0;
    friend bool operator==(const Rgb&, const Rgb&) = default;
};
struct BarColorPair {
    Rgb Green, Red;
};
BarColorPair BarColors(int value);

}  // namespace OriginalGameplayLayout
}  // namespace SimsSDL
