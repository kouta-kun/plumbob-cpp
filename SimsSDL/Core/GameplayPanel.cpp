// GameplayPanel.cs
#include "Base/FloatClass.hpp"
#include "SimsSDL/Core/GameplayPanel.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#include "Base/Text.hpp"

namespace SimsSDL {
namespace {

using Base::Json;
using State = GameplayPanelState;

[[noreturn]] void Bad(std::string_view name) {
    throw Base::JsonException("Invalid gameplay panel JSON: " + std::string(name));
}

const Json& Object(const Json& json, std::string_view name) {
    if (!json.IsObject()) Bad(name);
    return json;
}

void Read(const Json& json, int& value, std::string_view name) {
    const auto read = json.TryInt32();
    if (!read) Bad(name);
    value = *read;
}

void Read(const Json& json, std::uint32_t& value, std::string_view name) {
    const auto read = json.TryUInt32();
    if (!read) Bad(name);
    value = *read;
}

void Read(const Json& json, float& value, std::string_view name) {
    const auto read = json.TrySingle();
    if (!read) Bad(name);
    value = *read;
}

void Read(const Json& json, bool& value, std::string_view name) {
    if (!json.IsBool()) Bad(name);
    value = json.GetBoolean();
}

void Read(const Json& json, std::string& value, std::string_view name) {
    if (!json.IsString()) Bad(name);
    value = json.GetString();
}

void Read(const Json& json, State::Image& value, std::string_view name);
void Read(const Json& json, State::Career& value, std::string_view name);
void Read(const Json& json, State::Fame& value, std::string_view name);
void Read(const Json& json, State::HousePanel& value, std::string_view name);
void Read(const Json& json, State::InventoryItem& value, std::string_view name);
void Read(const Json& json, State::Relationship::LivePosition& value, std::string_view name);
void Read(const Json& json, State::Relationship& value, std::string_view name);
void Read(const Json& json, State::Action& value, std::string_view name);
void Read(const Json& json, State::Sim& value, std::string_view name);

template <typename T>
void Read(const Json& json, std::vector<T>& value, std::string_view name) {
    if (!json.IsArray()) Bad(name);
    value.clear();
    value.reserve(json.Items().size());
    for (const auto& item : json.Items()) {
        T element{};
        Read(item, element, name);
        value.push_back(std::move(element));
    }
}

void Read(const Json& json, State::Values32& value, std::string_view name) {
    Object(json, name);
    value.clear();
    for (const auto& [key, item] : json.Members()) Read(item, value[key], name);
}

template <typename T>
void Required(const Json& json, std::string_view name, T& value) {
    const auto* member = json.Find(name);
    if (member == nullptr) Bad(name);
    Read(*member, value, name);
}

template <typename T>
void Optional(const Json& json, std::string_view name, std::optional<T>& value) {
    const auto* member = json.Find(name);
    if (member == nullptr || member->IsNull()) return;
    Read(*member, value.emplace(), name);
}

void Read(const Json& json, State::Image& value, std::string_view name) {
    Object(json, name);
    Required(json, "file", value.File);
    Required(json, "columns", value.Columns);
    Required(json, "rows", value.Rows);
}

void Read(const Json& json, State::Career& value, std::string_view name) {
    Object(json, name);
    Required(json, "type", value.Type);
    Required(json, "level", value.Level);
    Required(json, "performance", value.Performance);
    Required(json, "age", value.Age);
    Required(json, "atWorkSchool", value.AtWorkSchool);
    Optional(json, "school", value.School);
    Optional(json, "track", value.Track);
    Optional(json, "title", value.Title);
    Optional(json, "jobDescription", value.JobDescription);
    Optional(json, "salary", value.Salary);
    Optional(json, "startHour", value.StartHour);
    Optional(json, "endHour", value.EndHour);
    Optional(json, "currentLevelRequirements", value.CurrentLevelRequirements);
    Optional(json, "nextLevelRequirements", value.NextLevelRequirements);
    Optional(json, "performanceLabel", value.PerformanceLabel);
    Optional(json, "reportCardGrade", value.ReportCardGrade);
    Optional(json, "familyFriends", value.FamilyFriends);
}

void Read(const Json& json, State::Fame& value, std::string_view name) {
    Object(json, name);
    Required(json, "score", value.Score);
    Required(json, "level", value.Level);
    Required(json, "title", value.Title);
    Required(json, "skills", value.Skills);
    Required(json, "skillRequirements", value.SkillRequirements);
    Required(json, "friendStarPower", value.FriendStarPower);
    Required(json, "friendsNeeded", value.FriendsNeeded);
    Required(json, "nextScore", value.NextScore);
}

void Read(const Json& json, State::HousePanel& value, std::string_view name) {
    Object(json, name);
    Optional(json, "squareFeet", value.SquareFeet);
    Optional(json, "bedrooms", value.Bedrooms);
    Optional(json, "bathrooms", value.Bathrooms);
    Optional(json, "lotSize", value.LotSize);
    Optional(json, "sizeScore", value.SizeScore);
    Optional(json, "furnishingsScore", value.FurnishingsScore);
    Optional(json, "yardScore", value.YardScore);
    Optional(json, "upkeepScore", value.UpkeepScore);
    Optional(json, "layoutScore", value.LayoutScore);
}

void Read(const Json& json, State::InventoryItem& value, std::string_view name) {
    Object(json, name);
    Required(json, "type", value.Type);
    Required(json, "guid", value.Guid);
    Required(json, "count", value.Count);
    Optional(json, "name", value.Name);
    Optional(json, "description", value.Description);
    Optional(json, "icon", value.Icon);
}

void Read(const Json& json, State::Relationship::LivePosition& value, std::string_view name) {
    Object(json, name);
    Required(json, "x", value.X);
    Required(json, "y", value.Y);
    Required(json, "level", value.Level);
}

void Read(const Json& json, State::Relationship& value, std::string_view name) {
    Object(json, name);
    Required(json, "neighborID", value.NeighborId);
    Required(json, "guid", value.Guid);
    Required(json, "name", value.Name);
    Optional(json, "description", value.Description);
    Optional(json, "zodiac", value.Zodiac);
    Optional(json, "personality", value.Personality);
    Required(json, "values", value.Values);
    Required(json, "household", value.Household);
    Optional(json, "portrait", value.Portrait);
    Optional(json, "reverseDaily", value.ReverseDaily);
    Optional(json, "famous", value.Famous);
    Optional(json, "mutualFriend", value.MutualFriend);
    Optional(json, "livePosition", value.Position);
}

void Read(const Json& json, State::Action& value, std::string_view name) {
    Object(json, name);
    Optional(json, "name", value.Name);
    Required(json, "token", value.Token);
    Required(json, "active", value.Active);
    Required(json, "visible", value.Visible);
    Required(json, "cancellable", value.Cancellable);
    Required(json, "cancelRequested", value.CancelRequested);
    Optional(json, "icon", value.Icon);
}

void Read(const Json& json, State::Sim& value, std::string_view name) {
    Object(json, name);
    Required(json, "id", value.Id);
    Required(json, "name", value.Name);
    Optional(json, "internalName", value.InternalName);
    Optional(json, "tooltipName", value.TooltipName);
    Required(json, "household", value.Household);
    Optional(json, "portrait", value.Portrait);
    Optional(json, "pieHead", value.PieHead);
    Required(json, "mood", value.Mood);
    Required(json, "motives", value.Motives);
    Required(json, "actions", value.Actions);
    Optional(json, "personality", value.Personality);
    Optional(json, "personType", value.PersonType);
    Optional(json, "gender", value.Gender);
    Optional(json, "zodiac", value.Zodiac);
    Optional(json, "skills", value.Skills);
    Optional(json, "petSkills", value.PetSkills);
    Optional(json, "career", value.Career);
    Optional(json, "fame", value.Fame);
    Optional(json, "interests", value.Interests);
    Optional(json, "relationships", value.Relationships);
    Optional(json, "inventory", value.Inventory);
    Optional(json, "neighborID", value.NeighborID);
}

bool IsInt16Range(int value) { return value >= -32768 && value <= 32767; }

bool AllInt16(const std::vector<int>& values) { return std::all_of(values.begin(), values.end(), IsInt16Range); }

bool AllInt16(const State::Values32& values) {
    return std::all_of(values.begin(), values.end(), [](const auto& pair) { return IsInt16Range(pair.second); });
}

template <std::size_t N>
bool KeysMatch(const State::Values32& values, const std::array<std::string_view, N>& expected) {
    if (values.size() != N) return false;
    return std::all_of(expected.begin(), expected.end(),
                       [&](std::string_view key) { return values.find(key) != values.end(); });
}

std::size_t Length(const std::optional<std::string>& text) { return text ? Base::Utf16Length(*text) : 0; }

bool Outside(const std::optional<int>& value, int minimum, int maximum) {
    return value && (*value < minimum || *value > maximum);
}

bool Negative(const std::optional<int>& value) { return value && *value < 0; }

}  // namespace

template <class T>
void GameplayPanelState::ReadPart(const Base::Json& json, T& value) {
    Read(json, value, "part");
}
template void GameplayPanelState::ReadPart(const Base::Json&, Career&);
template void GameplayPanelState::ReadPart(const Base::Json&, Fame&);
template void GameplayPanelState::ReadPart(const Base::Json&, HousePanel&);
template void GameplayPanelState::ReadPart(const Base::Json&, Image&);
template void GameplayPanelState::ReadPart(const Base::Json&, Values32&);
template void GameplayPanelState::ReadPart(const Base::Json&, std::vector<Action>&);
template void GameplayPanelState::ReadPart(const Base::Json&, std::vector<InventoryItem>&);
template void GameplayPanelState::ReadPart(const Base::Json&, std::vector<Relationship>&);

GameplayPanelState GameplayPanelState::FromJson(const Base::Json& json) {
    Object(json, "state");
    GameplayPanelState state;
    Required(json, "selectedSim", state.SelectedSim);
    Required(json, "hours", state.Hours);
    Required(json, "minutes", state.Minutes);
    Optional(json, "budget", state.Budget);
    Optional(json, "familyFriends", state.FamilyFriends);
    Required(json, "sims", state.Sims);
    Optional(json, "canUndo", state.CanUndo);
    Optional(json, "canRedo", state.CanRedo);
    Optional(json, "housePanel", state.House);
    return state;
}

std::optional<int> GameplayPanelState::Career::FriendsNeeded() const {
    if (NextLevelRequirements && !NextLevelRequirements->empty() &&
        (*NextLevelRequirements)[0] > FamilyFriends.value_or(0))
        return (*NextLevelRequirements)[0];
    return std::nullopt;
}

void GameplayPanelState::Career::Validate() const {
    if (!IsInt16Range(Type) || !IsInt16Range(Level) || !IsInt16Range(Performance) || !IsInt16Range(Age) ||
        !IsInt16Range(AtWorkSchool) || Length(Track) > 512 || Length(Title) > 512 || Length(JobDescription) > 512 ||
        Length(PerformanceLabel) > 512 || Length(ReportCardGrade) > 512 || Negative(Salary) ||
        Negative(FamilyFriends) || Outside(StartHour, 0, 24) || Outside(EndHour, 0, 24))
        throw ContentError("Invalid career data");

    if ((CurrentLevelRequirements && CurrentLevelRequirements->size() != 10) ||
        (NextLevelRequirements && NextLevelRequirements->size() != 10))
        throw ContentError("Invalid career requirements");
}

void GameplayPanelState::Fame::Validate() const {
    if (Score < 0 || Score > 1000 || Level < 0 || Level > 10 || Base::Utf16Length(Title) > 512 || Skills.size() != 6 ||
        SkillRequirements.size() != 6 || FriendStarPower < 0 || FriendStarPower > 32767 || FriendsNeeded < 0 ||
        FriendsNeeded > 32767 || NextScore < 0 || NextScore > 1000)
        throw ContentError("Invalid fame data");

    for (const int skill : Skills)
        if (skill < 0 || skill > 32767) throw ContentError("Invalid fame data");
    for (const int required : SkillRequirements)
        if (required < 0 || required > 10) throw ContentError("Invalid fame data");
}

void GameplayPanelState::Image::Validate() const {
    if (!File.starts_with("ui-") || !File.ends_with(".bmp") || Base::Utf16Length(File) != 71 || Columns < 1 ||
        Columns > 5 || Rows < 1 || Rows > 4)
        throw ContentError("Invalid gameplay image");

    for (const char c : std::string_view(File).substr(3, 64))
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) throw ContentError("Invalid gameplay image");
}

void GameplayPanelState::Relationship::Validate() const {
    if (NeighborId < 1 || NeighborId > 32767 || Base::Utf16Length(Name) > 512 || Values.size() > 1024 ||
        (ReverseDaily && !IsInt16Range(*ReverseDaily)))
        throw ContentError("Invalid relationship data");

    if (!AllInt16(Values)) throw ContentError("Invalid relationship data");
    if (Portrait) Portrait->Validate();
}

bool GameplayPanelState::Sim::HasHumanInterests() const {
    return Interests && Interests->size() == OriginalGameplayLayout::Interests.size() && PersonType &&
           *PersonType >= 0 && *PersonType <= 1 && (Gender.value_or(0) & 6) == 0 && Career.has_value();
}

bool GameplayPanelState::Sim::HasHumanCareer() const {
    return Skills && Career && PersonType && *PersonType >= 0 && *PersonType <= 1 && (Gender.value_or(0) & 6) == 0 &&
           KeysMatch(*Skills, OriginalGameplayLayout::Skills) && Career->Age >= 0;
}

bool GameplayPanelState::Sim::HasPetSkills() const {
    return Gender && (*Gender & 6) != 0 && PetSkills && KeysMatch(*PetSkills, OriginalGameplayLayout::PetSkills);
}

bool GameplayPanelState::Sim::HasHumanPersonality() const {
    return Personality && PersonType && *PersonType >= 0 && *PersonType <= 1 &&
           KeysMatch(*Personality, OriginalGameplayLayout::Traits);
}

std::vector<const GameplayPanelState::Sim*> GameplayPanelState::Household() const {
    std::vector<const Sim*> household;
    for (const auto& sim : Sims)
        if (sim.Household) household.push_back(&sim);
    return household;
}

const GameplayPanelState::Sim* GameplayPanelState::Selected() const {
    for (const auto& sim : Sims)
        if (sim.Household && sim.Id == SelectedSim) return &sim;
    return nullptr;
}

void GameplayPanelState::Validate() const {
    std::set<int> ids;
    for (const auto& sim : Sims) ids.insert(sim.Id);
    if (Sims.size() > 128 || Household().size() > 8 || ids.size() != Sims.size() || Hours < 0 || Hours >= 24 ||
        Minutes < 0 || Minutes >= 60 || (SelectedSim != 0 && Selected() == nullptr))
        throw ContentError("Invalid gameplay panel state");

    if (House) {
        if (Negative(House->SquareFeet) || Outside(House->Bedrooms, 0, 32767) ||
            Outside(House->Bathrooms, 0, 32767) || Outside(House->LotSize, 0, 2) ||
            Outside(House->SizeScore, 0, 100) || Outside(House->FurnishingsScore, 0, 100) ||
            Outside(House->YardScore, 0, 100) || Outside(House->UpkeepScore, 0, 100) ||
            Outside(House->LayoutScore, 0, 100))
            throw ContentError("Invalid House panel state");
    }

    for (const auto& sim : Sims) {
        std::set<std::string_view> tokens;
        for (const auto& action : sim.Actions) tokens.insert(action.Token);
        if (sim.Id < 1 || sim.Id > 32767 || Base::Utf16Length(sim.Name) > 512 || sim.Actions.size() > 128 ||
            tokens.size() != sim.Actions.size() || sim.Motives.size() > 16 || !AllInt16(sim.Motives))
            throw ContentError("Invalid Sim panel state");

        if (sim.Portrait) sim.Portrait->Validate();
        if (sim.PieHead) sim.PieHead->Validate();
        if (sim.Career) sim.Career->Validate();
        if (sim.Fame) sim.Fame->Validate();

        if (sim.Relationships) {
            std::set<int> neighbors;
            for (const auto& relationship : *sim.Relationships) neighbors.insert(relationship.NeighborId);
            if (sim.Relationships->size() > 32767 || neighbors.size() != sim.Relationships->size())
                throw ContentError("Invalid relationship identities");
            for (const auto& relationship : *sim.Relationships) relationship.Validate();
        }

        if (sim.Inventory) {
            if (sim.Inventory->size() > 4096 ||
                !std::all_of(sim.Inventory->begin(), sim.Inventory->end(), [](const InventoryItem& item) {
                    return IsInt16Range(item.Count) && Length(item.Name) <= 512;
                }))
                throw ContentError("Invalid inventory data");
            for (const auto& item : *sim.Inventory) {
                if (Length(item.Name) > 512 || Length(item.Description) > 4096)
                    throw ContentError("Invalid inventory text");
                if (item.Icon) item.Icon->Validate();
            }
        }

        if (sim.Interests) {
            if (sim.Interests->size() != OriginalGameplayLayout::Interests.size() || !AllInt16(*sim.Interests))
                throw ContentError("Invalid interest data");
        }

        if (sim.Skills) {
            if (!KeysMatch(*sim.Skills, OriginalGameplayLayout::Skills) || !AllInt16(*sim.Skills))
                throw ContentError("Invalid skill data");
        }

        if (sim.PetSkills) {
            if (!KeysMatch(*sim.PetSkills, OriginalGameplayLayout::PetSkills) || !AllInt16(*sim.PetSkills))
                throw ContentError("Invalid pet skill data");
        }

        if (sim.Personality) {
            if (!KeysMatch(*sim.Personality, OriginalGameplayLayout::Traits) || !AllInt16(*sim.Personality))
                throw ContentError("Invalid personality data");
        }

        if ((sim.PersonType && !IsInt16Range(*sim.PersonType)) || (sim.Gender && !IsInt16Range(*sim.Gender)) ||
            (sim.Zodiac && !IsInt16Range(*sim.Zodiac)))
            throw ContentError("Invalid Sim type, gender, or zodiac");

        for (const auto& action : sim.Actions) {
            if (action.Token.empty() || Base::Utf16Length(action.Token) > 64 || Length(action.Name) > 512)
                throw ContentError("Invalid queued action");
            if (action.Icon) action.Icon->Validate();
        }
    }
}

namespace OriginalGameplayLayout {

CGRect FamilyFriendsButton(CGRect funds, double fontHeight, double captionWidth) {
    return {funds.MinX() - captionWidth, funds.MinY(), captionWidth, fontHeight};
}

PanelGrid::PanelGrid(double width) {
    Width = Base::IsFinite(width) ? std::max(800.0, std::min(16384.0, std::floor(width))) : 800.0;
    RelationshipCapacity = std::max(1, static_cast<int>((Width - 566.0) / 45.0));
    InterestColumns = std::max(1, static_cast<int>((Width - 544.0) / 128.0));
}

CGRect PanelGrid::Interest(int index) const {
    return {static_cast<double>(533 + index / 3 * 128), static_cast<double>(68 + index % 3 * 27), 125, 25};
}

CGRect PanelGrid::RelationshipArrow(bool next) const { return {next ? Width - 11 : 544, 82, 9, 49}; }

CGRect PanelGrid::InterestArrow(bool next) const { return {next ? Width - 11 : 522, 83, 9, 49}; }

int PanelGrid::PageCount(int items, int capacity) const {
    return std::max(1, (std::max(0, items) + capacity - 1) / capacity);
}

int PanelGrid::ResizedPage(int page, int oldCapacity, int newCapacity, int items) const {
    return std::min(std::max(0, page) * oldCapacity / newCapacity, PageCount(items, newCapacity) - 1);
}

std::vector<const GameplayPanelState::Relationship*> Relationships(
    const std::vector<GameplayPanelState::Relationship>& values, RelationshipFilter filter) {
    std::vector<const GameplayPanelState::Relationship*> result;
    for (const auto& value : values) {
        if (value.Values.empty()) continue;
        const bool included = filter == RelationshipFilter::Family    ? value.Household
                              : filter == RelationshipFilter::Friends ? value.Friend()
                              : filter == RelationshipFilter::Famous  ? value.Famous == true
                                                                      : filter == RelationshipFilter::All;
        if (included) result.push_back(&value);
    }
    std::stable_sort(result.begin(), result.end(), [](const auto* a, const auto* b) {
        if (a->Household != b->Household) return a->Household;
        if (a->Position.has_value() != b->Position.has_value()) return a->Position.has_value();
        if (a->Daily() != b->Daily()) return a->Daily() > b->Daily();
        return a->NeighborId < b->NeighborId;
    });
    return result;
}

bool Includes(InventorySort sort, int type) {
    switch (sort) {
        case InventorySort::Magic: return type == 7;
        case InventorySort::Other: return type == 8;
        case InventorySort::Gift: return type == 0 || type == 4 || type == 5;
    }
    return false;
}

std::vector<const GameplayPanelState::InventoryItem*> InventoryItems(
    const std::vector<GameplayPanelState::InventoryItem>& values, InventorySort sort) {
    std::map<std::int32_t, const GameplayPanelState::InventoryItem*> byGuid;
    for (const auto& item : values)
        if (Includes(sort, item.Type)) byGuid[static_cast<std::int32_t>(item.Guid)] = &item;
    std::vector<const GameplayPanelState::InventoryItem*> result;
    for (const auto& [guid, item] : byGuid) result.push_back(item);
    return result;
}

bool UsesAsianInventoryLayout(int languageCode) {
    return languageCode == 15 || (languageCode >= 17 && languageCode <= 20);
}

CGRect InventorySortButton(int index, bool asian) {
    return {522, static_cast<double>((asian ? 53 : 83) + index * 21), 20, 20};
}

CGPoint InventoryTitle(bool asian) { return asian ? CGPoint{530, 5} : CGPoint{525, 50}; }

int InventoryCapacity(double width) {
    return width < 1024 ? 5 : 9 + static_cast<int>((std::min(width, 16384.0) - 1024.0) / 56.0);
}

CGRect InventoryTile(int index, bool asian) {
    return {static_cast<double>(565 + index * 42), asian ? 29.0 : 79.0, 42, 60};
}

CGRect InventoryArrow(bool next, double width, bool asian) {
    return {next ? width - 11 : 554, asian ? 34.0 : 84.0, 9, 49};
}

CGRect Relationship(int index) { return {static_cast<double>(555 + index * 45), 68, 45, 90}; }

CGRect RelationshipFilterRect(int index) {
    return {index == 0 ? 523.0 : 522.0, static_cast<double>(64 + index * 21), 20, 20};
}

int RelationshipWidth(int value) { return (std::min(100, std::max(-100, value)) + 100) / 5; }

int RelationshipExpression(int value) { return std::min(4, std::max(0, (value + 100) / 40)); }

std::vector<int> InterestIndices(int age) {
    if (age > 0 && age < 18) return {8, 9, 10, 11, 4, 5, 6, 7};
    return {0, 1, 2, 3, 4, 5, 6, 7, 12, 13, 14, 15, 16, 17, 18};
}

CGRect PetSkillBar(int index) { return {727, static_cast<double>(77 + index * 15), 40, 11}; }

CGRect PetSkillLabel(int index) { return {623, static_cast<double>(75 + index * 15), 102, 16}; }

int PetSkillWidth(int value) { return std::min(40, std::max(0, value / 100 * 4)); }

CGRect HouseBar(int index) {
    static constexpr int ys[] = {56, 74, 92, 110, 129};
    return {677, static_cast<double>(ys[std::min(std::max(0, index), 4)]), 40, 16};
}

double HouseScoreLabelY(int index) {
    static constexpr double ys[] = {57, 75, 93, 111, 129};
    return ys[std::min(std::max(0, index), 4)];
}

double HouseInfoLabelY(int index) {
    static constexpr double ys[] = {68, 88, 108, 128};
    return ys[std::min(std::max(0, index), 3)];
}

CGRect SkillBar(int index) { return {677, static_cast<double>(57 + index * 15), 40, 11}; }

CGRect SkillLabel(int index) { return {613, static_cast<double>(56 + index * 15), 62, 16}; }

CGRect FameSkillBar(int index) { return {730, static_cast<double>(57 + index * 15), 40, 11}; }

CGRect FameSkillLabel(int index) { return {665, static_cast<double>(56 + index * 15), 62, 16}; }

std::optional<int> RequiredSkillWidth(int index, int value, const GameplayPanelState::Career& career) {
    const auto& requirements = career.NextLevelRequirements;
    if (!requirements || requirements->size() != 10 || index < 0 || index >= static_cast<int>(Skills.size()) ||
        (*requirements)[static_cast<std::size_t>(index + 1)] <= value)
        return std::nullopt;
    return PersonalityWidth((*requirements)[static_cast<std::size_t>(index + 1)]);
}

namespace {

constexpr std::array<std::string_view, 5> ZodiacTraitOrder{"Outgoing", "Nice", "Playful", "Neat", "Active"};

constexpr float ZodiacProfiles[12][5] = {
    {8, 3, 3, 5, 6}, {5, 4, 8, 5, 3}, {7, 3, 3, 4, 8}, {3, 6, 4, 6, 6},
    {10, 3, 4, 4, 4}, {2, 5, 3, 9, 6}, {8, 7, 6, 2, 2}, {5, 3, 3, 6, 8},
    {3, 4, 7, 2, 9}, {4, 5, 8, 7, 1}, {4, 6, 7, 4, 4}, {3, 7, 3, 5, 7},
};

}  // namespace

int Zodiac(const GameplayPanelState::Values32& personality, int stored) {
    if (stored != 0) return std::min(12, std::max(1, stored));

    int nearest = 1;
    float distance = 1e38f;
    for (int index = 0; index < 12; index++) {
        float squared = 0;
        for (int t = 0; t < 5; t++) {
            const auto raw = personality.find(ZodiacTraitOrder[static_cast<std::size_t>(t)]);
            const float value =
                static_cast<float>(raw != personality.end() ? raw->second : 0) * 0.009999999776482582f;
            const float delta = value - ZodiacProfiles[index][t];
            squared += delta * delta;
        }
        if (squared < distance) {
            nearest = index + 1;
            distance = squared;
        }
    }
    return nearest;
}

std::optional<GameplayPanelState::Values32> ZodiacPersonality(int sign) {
    if (sign < 1 || sign > 12) return std::nullopt;
    GameplayPanelState::Values32 result;
    for (int i = 0; i < 5; i++)
        result[std::string(ZodiacTraitOrder[static_cast<std::size_t>(i)])] =
            static_cast<int>(std::trunc(ZodiacProfiles[sign - 1][i] * 100.0 + 0.5));
    return result;
}

int PersonalityWidth(int value) { return std::min(10, std::max(0, value / 100)) * 4; }

CGRect Personality(int index, int labelWidth) {
    return {static_cast<double>(520 + 202 - (labelWidth + 49)), static_cast<double>(58 + index * 18),
            static_cast<double>(labelWidth + 49), 14};
}

CGRect Portrait(int index) {
    return {static_cast<double>(229 + (index % 4) * 45), static_cast<double>(55 + (index / 4) * 45), 45, 45};
}

CGRect Need(int index) {
    return {static_cast<double>(520 + (index % 2) * 100), static_cast<double>(71 + (index / 2) * 19), 100, 20};
}

CGRect MoodRatingSegment(bool positive) { return {425, positive ? 53.0 : 123.0, 27, 25}; }

CGRect Action(int index) { return {static_cast<double>(32 + index * 50), 32, 45, 45}; }

int BarWidth(int value) { return static_cast<int>((std::min(100, std::max(-100, value)) + 100) * 0.3); }

BarColorPair BarColors(int value) {
    const float factor = std::min(1.0f, std::max(0.0f, static_cast<float>(value + 50) * 0.01f));
    const auto mix = [](float targetX, float targetY, float targetZ, float amount) {
        const int weightByte = static_cast<int>(static_cast<double>(amount) * 255.0 + 0.5);
        const double weight = static_cast<double>(static_cast<float>(weightByte) * (1.0f / 255.0f));
        const auto channel = [&](float start, float end) {
            const double blended = static_cast<double>(start) + static_cast<double>(end - start) * weight + 0.5;
            return static_cast<std::uint8_t>(std::clamp(static_cast<int>(blended), 0, 255));
        };
        return Rgb{channel(64.0f, targetX), channel(93.0f, targetY), channel(95.0f, targetZ)};
    };
    return {mix(0.0f, 202.0f, 57.0f, factor), mix(209.0f, 0.0f, 0.0f, 1.0f - factor)};
}

}  // namespace OriginalGameplayLayout
}  // namespace SimsSDL
