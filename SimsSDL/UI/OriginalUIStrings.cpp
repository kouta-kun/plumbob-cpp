#include "SimsSDL/UI/OriginalUIStrings.hpp"

#include <algorithm>
#include <initializer_list>

#include "Base/Number.hpp"
#include "Base/Text.hpp"

namespace SimsSDL {

namespace {

using Strings = std::vector<std::string>;

const char* const DefaultPeoplePanelTips[] = {
    "Mood",      "Relationships", "Job",    "House",  "Personality",
    "Interests", "Inventory",     "Skills", "Grades", "Not Available to Pets",
};

const std::set<std::uint16_t> DefaultChunks{
    128, 129, 130, 131, 132, 134, 137, 138, 139, 140, 143, 144, 145, 146, 147, 150, 151, 152, 153, 154, 155, 156,
    158, 160, 164, 165, 166, 169, 200, 201, 202, 203, 204, 205, 206, 207, 210, 220, 221, 225, 240, 241, 250, 251,
};

bool IsBlank(std::string_view text) {
    for (std::size_t at = 0; at < text.size();)
        if (!Base::IsWhiteSpace(Base::NextCodePoint(text, at))) return false;
    return true;
}

const std::string* At(const Strings& list, int index) {
    if (index < 0 || index >= static_cast<int>(list.size())) return nullptr;
    return &list[static_cast<std::size_t>(index)];
}

// The entry, or the fallback where it is missing or empty.
std::string Entry(const Strings& list, int index, std::string_view fallback) {
    const auto* entry = At(list, index);
    return entry && !entry->empty() ? *entry : std::string(fallback);
}

std::optional<OriginalUIStrings::TitledText> Titled(const Strings& list, int title, int description) {
    const auto* first = At(list, title);
    const auto* second = At(list, description);
    if (!first || !second || first->empty() || second->empty()) return std::nullopt;
    return OriginalUIStrings::TitledText{*first, *second};
}

Strings GetTable(const StringTables& source, std::uint16_t key) {
    const auto found = source.find(key);
    return found == source.end() ? Strings{} : found->second;
}

std::optional<Base::Bytes> TryReadContent(const GameContent& content, std::initializer_list<const char*> paths) {
    for (const char* path : paths) {
        try {
            return content.Read(path);
        } catch (const std::exception&) {
        }
    }
    return std::nullopt;
}

// The tables of one of the game's string files; empty when the file is missing or damaged.
StringTables ReadTables(const GameContent& content, std::initializer_list<const char*> paths,
                        const std::optional<std::set<std::uint16_t>>& chunks = std::nullopt) {
    const auto data = TryReadContent(content, paths);
    if (!data) return {};
    const auto resource = OriginalStringResource::TryParse(*data, content.Language().Code, chunks);
    return resource ? resource->Tables() : StringTables{};
}

// Valid UTF-8 is taken as it is; anything else is read as Windows-1252.
std::string DecodeString(Base::ByteSpan bytes, bool utf8) {
    if (utf8) {
        std::string text = Base::Encoding::UTF8().GetString(bytes);
        if (std::equal(text.begin(), text.end(), bytes.begin(), bytes.end(),
                       [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; }))
            return text;
    }
    return Base::Encoding::GetEncoding(1252).GetString(bytes);
}

std::optional<std::string> ReadPascalString(Base::ByteSpan data, std::size_t& position, std::size_t end, bool utf8) {
    if (position >= end) return std::nullopt;
    const std::size_t length = data[position++];
    if (position + length > end) return std::nullopt;
    std::string value = DecodeString(data.subspan(position, length), utf8);
    position += length;
    return value;
}

std::optional<std::string> ReadCString(Base::ByteSpan data, std::size_t& position, std::size_t end, bool utf8) {
    if (position > end) return std::nullopt;
    const std::size_t start = position;
    while (position < end && data[position] != 0) position++;
    if (position >= end) return std::nullopt;
    std::string value = DecodeString(data.subspan(start, position - start), utf8);
    position++;
    return value;
}

using LanguageSets = std::array<Strings, 20>;

std::optional<LanguageSets> ReadStringChunk(Base::ByteSpan data, std::size_t start, std::size_t end, int languageCode) {
    if (start + 2 > end) return std::nullopt;

    const auto U16 = [&](std::size_t at) { return static_cast<std::uint16_t>(data[at] | (data[at + 1] << 8)); };
    const auto format = static_cast<std::int16_t>(U16(start));
    std::size_t position = start + 2;

    LanguageSets languages;
    if (position == end) return languages;
    if (position + 2 > end) return std::nullopt;

    const int count = U16(position);
    position += 2;

    switch (format) {
        case 0:
        case -1:
            for (int i = 0; i < count; i++) {
                auto value =
                    format == 0 ? ReadPascalString(data, position, end, false) : ReadCString(data, position, end, true);
                if (!value) return std::nullopt;
                languages[0].push_back(std::move(*value));
            }
            return languages;

        case -2:
            for (int i = 0; i < count; i++) {
                auto value = ReadCString(data, position, end, false);
                if (!value || !ReadCString(data, position, end, false)) return std::nullopt;
                languages[0].push_back(std::move(*value));
            }
            return languages;

        case -3: {
            const int selectedLanguage = std::clamp(languageCode, 1, 20);
            int previousLanguage = -1;
            std::size_t selectedIndex = 0;
            std::size_t englishIndex = 0;
            const auto Put = [](Strings& target, std::size_t index, const std::string& value) {
                if (index < target.size())
                    target[index] = value;
                else
                    target.push_back(value);
            };
            for (int i = 0; i < count; i++) {
                if (position >= end) return std::nullopt;
                int language = data[position++];
                const auto value = ReadCString(data, position, end, false);
                if (!value || !ReadCString(data, position, end, false)) return std::nullopt;

                if (language == 0) language = selectedLanguage;
                if (language != previousLanguage) {
                    selectedIndex = 0;
                    englishIndex = 0;
                    previousLanguage = language;
                }
                if (language == selectedLanguage)
                    Put(languages[static_cast<std::size_t>(selectedLanguage - 1)], selectedIndex++, *value);
                if (language == 1) Put(languages[0], englishIndex++, *value);
            }
            return languages;
        }

        default:
            return std::nullopt;
    }
}

std::optional<StringTables> ParseTables(Base::ByteSpan data, int languageCode,
                                        const std::optional<std::set<std::uint16_t>>& chunks) {
    if (data.size() < 64) return std::nullopt;
    const std::string_view header(reinterpret_cast<const char*>(data.data()), 60);
    if (!header.substr(0, header.find('\0')).starts_with("IFF FILE 2.")) return std::nullopt;

    const auto& targetChunks = chunks ? *chunks : DefaultChunks;
    const std::size_t selectedLanguage = static_cast<std::size_t>(std::clamp(languageCode, 0, 255));
    const std::size_t languageIndex = selectedLanguage >= 1 && selectedLanguage <= 20 ? selectedLanguage - 1 : 0;

    StringTables selected;
    std::size_t position = 64;
    while (position + 76 <= data.size()) {
        std::uint32_t chunkSize = 0;
        for (std::size_t i = 4; i < 8; i++) chunkSize = chunkSize << 8 | data[position + i];
        if (chunkSize < 76 || chunkSize > static_cast<std::uint32_t>(INT32_MAX)) return std::nullopt;
        if (chunkSize > data.size() - position) return std::nullopt;

        const std::string_view chunkType(reinterpret_cast<const char*>(data.data() + position), 4);
        const auto chunkID = static_cast<std::uint16_t>(data[position + 8] << 8 | data[position + 9]);
        if (chunkType == "STR#" && targetChunks.count(chunkID)) {
            auto languageSets = ReadStringChunk(data, position + 76, position + chunkSize, languageCode);
            if (!languageSets) return std::nullopt;
            auto& strings = (*languageSets)[languageIndex];
            selected[chunkID] = std::move(strings.empty() ? (*languageSets)[0] : strings);
        }
        position += chunkSize;
    }
    return selected;
}

}  // namespace

OriginalStringResource::OriginalStringResource(Base::ByteSpan data, int languageCode,
                                               const std::optional<std::set<std::uint16_t>>& chunks) {
    auto tables = ParseTables(data, languageCode, chunks);
    if (!tables) throw ContentError("Invalid IFF string resource");
    tables_ = std::move(*tables);
}

std::optional<OriginalStringResource> OriginalStringResource::TryParse(
    Base::ByteSpan data, int languageCode, const std::optional<std::set<std::uint16_t>>& chunks) {
    auto tables = ParseTables(data, languageCode, chunks);
    if (!tables) return std::nullopt;
    return OriginalStringResource(std::move(*tables));
}

const std::vector<int> OriginalUIStrings::SplashProgressOrder{3, 5, 6, 7, 8, 14, 9, 16, 10, 4, 11, 12, 13};

OriginalUIStrings::OriginalUIStrings(const GameContent& content) : languageCode_(content.Language().Code) {
    const StringTables live =
        ReadTables(content, {"GameData/Live.iff", "Live.iff"},
                   std::set<std::uint16_t>{130,  134,  141,  0x83, 0x84, 0xaa, 0x85, 0x87, 0x88, 0x89, 0x8a,
                                           0x8b, 0x8c, 0x8e, 0x8f, 0x90, 0x91, 0x92, 0x93, 0xab, 0xac, 0xb4});

    if (const auto inventory = GetTable(live, 141); !inventory.empty()) inventoryTitleText_ = inventory[0];
    motiveLabels_ = GetTable(live, 130);
    petMotiveLabels_ = GetTable(live, 0xb4);
    personalityStrings_ = GetTable(live, 0x83);
    relationshipStrings_ = GetTable(live, 0x84);
    petPersonalityStrings_ = GetTable(live, 0xaa);
    peoplePanelNames_ = GetTable(live, 134);
    houseLabels_ = GetTable(live, 0x85);
    housePopupText_ = GetTable(live, 0x87);
    houseSizes_ = GetTable(live, 0x8a);
    interestTooltips_ = GetTable(live, 0x8c);
    jobLabels_ = GetTable(live, 0x88);
    jobPopupText_ = GetTable(live, 0x89);
    petSkillPopupTitles_ = GetTable(live, 0xab);
    petSkillPopupDescriptions_ = GetTable(live, 0xac);
    reportCardStrings_ = GetTable(live, 0x8b);
    if (!reportCardStrings_.empty()) reportCardTitleText_ = reportCardStrings_[0];
    awayLeaveDowntown_ = GetTable(live, 0x8f);
    awayLeaveVacation_ = GetTable(live, 0x90);
    awayLeaveCommunity_ = GetTable(live, 0x91);
    awayLeaveStudioTown_ = GetTable(live, 0x92);
    awayLeaveMagicTown_ = GetTable(live, 0x93);

    fameStrings_ = GetTable(ReadTables(content, {"GameData/fame.iff", "fame.iff"}, std::set<std::uint16_t>{1}), 1);
    terrainCatalogStrings_ =
        GetTable(ReadTables(content, {"GameData/Build.iff", "Build.iff"}, std::set<std::uint16_t>{0x80}), 0x80);
    tables_ = ReadTables(content, {"GameData/UIText.iff", "UIText.iff"});
    buildTooltips_ = GetTable(tables_, 0x8b);
}

StringTables OriginalUIStrings::CreditBlocks(const GameContent& content) {
    std::set<std::uint16_t> chunks;
    for (std::uint16_t id = 163; id <= 171; id++) chunks.insert(id);
    return ReadTables(content, {"GameData/Credits.iff", "Credits.iff"}, chunks);
}

std::string OriginalUIStrings::SplashCopyright() const {
    return Value(154, 5, "The Sims is (c) 1999 by Maxis, Electronic Arts");
}

std::optional<std::string> OriginalUIStrings::SplashProgress(int position) const {
    std::string text = Value(155, position, "");
    if (text.empty()) return std::nullopt;
    return text;
}

std::vector<std::string> OriginalUIStrings::SplashProgressSequence(int startIndex) const {
    const auto found = std::find(SplashProgressOrder.begin(), SplashProgressOrder.end(), startIndex);
    const std::size_t start =
        found == SplashProgressOrder.end() ? 0 : static_cast<std::size_t>(found - SplashProgressOrder.begin());
    std::vector<std::string> result;
    for (std::size_t i = start; i < SplashProgressOrder.size(); i++) {
        if (auto text = SplashProgress(SplashProgressOrder[i]); text && !text->starts_with('!'))
            result.push_back(std::move(*text));
    }
    return result;
}

double OriginalUIStrings::PausedTimeoutSeconds() const {
    const auto milliseconds = Base::TryParseInt32(Value(148, 1, "3000"));
    return milliseconds && *milliseconds > 0 ? *milliseconds / 1000.0 : 3.0;
}

std::optional<OriginalUIStrings::NamedText> OriginalUIStrings::PersonalityPopup(int trait, int value, bool pet) const {
    if (trait < 0 || trait >= 5) return std::nullopt;

    const int points = value / 100;
    const int category = points < 3 ? 0 : points > 7 ? 2 : 1;
    const int start = 1 + trait * 7;
    const auto& table = pet ? petPersonalityStrings_ : personalityStrings_;
    const auto* name = At(table, start + 1 + category);
    const auto* description = At(table, start + 4 + category);
    if (!name || !description || name->empty() || description->empty()) return std::nullopt;
    return NamedText{*name, *description};
}

std::optional<OriginalUIStrings::TitledText> OriginalUIStrings::SkillPopup(int index) const {
    if (index < 0 || std::int64_t{index} * 2 + 1 >= static_cast<std::int64_t>(jobPopupText_.size()))
        return std::nullopt;
    return TitledText{jobPopupText_[static_cast<std::size_t>(index) * 2],
                      jobPopupText_[static_cast<std::size_t>(index) * 2 + 1]};
}

std::string OriginalUIStrings::PetSkillTitle(int index, bool cat, std::string_view fallback) const {
    const int entry = index == 0 ? (cat ? 4 : 1) : index == 1 ? 3 : index == 2 ? 2 : -1;
    return Entry(petSkillPopupTitles_, entry, fallback);
}

std::optional<OriginalUIStrings::TitledText> OriginalUIStrings::PetSkillPopup(int index, bool cat) const {
    const int pair = index == 0 ? (cat ? 3 : 0) : index == 1 ? 2 : index == 2 ? 1 : -1;
    if (pair < 0) return std::nullopt;
    return Titled(petSkillPopupDescriptions_, pair * 2, pair * 2 + 1);
}

std::optional<OriginalUIStrings::TitledText> OriginalUIStrings::ZodiacPopup(int zodiac) const {
    if (zodiac < 1 || zodiac > 12) return std::nullopt;
    const auto entries = tables_.find(165);
    if (entries == tables_.end()) return std::nullopt;
    return Titled(entries->second, (zodiac - 1) * 2, (zodiac - 1) * 2 + 1);
}

OriginalUIStrings::TitleMessage OriginalUIStrings::AwayLeaveWithoutSavingConfirmation(int house,
                                                                                      int lotTransitInfo) const {
    const auto Pick = [](const Strings& list, int index, const char* fallback) {
        const auto* entry = At(list, index);
        return entry && !IsBlank(*entry) ? *entry : std::string(fallback);
    };

    if (house >= 21 && house <= 30)
        return {Pick(awayLeaveDowntown_, 1, "Leaving?"),
                Pick(awayLeaveDowntown_, 0,
                     "You have chosen to leave Downtown without saving. You will lose all relationship, fame, and "
                     "inventory changes that occurred during your visit.  If you would like to save your relationship "
                     "and inventory changes, please call the taxi from the pay phone to leave this lot.")};
    if (house >= 40 && house <= 49)
        return {
            Pick(awayLeaveVacation_, 1, "Leaving?"),
            Pick(
                awayLeaveVacation_, 0,
                "You have chosen to leave Vacation Island without saving. You will lose all relationship, fame, and "
                "inventory changes that occurred during your visit and your date will end.  If you would like to save "
                "your relationship and inventory changes, please call the shuttle from the pay phone to return home.")};
    if (house >= 81 && house <= 89)
        return {Pick(awayLeaveStudioTown_, 1, "Leaving?"),
                Pick(awayLeaveStudioTown_, 0,
                     "You have chosen to leave Studio Town without saving. You will lose all relationship, fame, and "
                     "inventory changes that occurred during your visit.  If you would like to save your relationship "
                     "and inventory changes, please use the pay phone to leave this lot.")};
    if (house >= 93 && house <= 99)
        return {
            Pick(awayLeaveMagicTown_, 1, "Leaving?"),
            lotTransitInfo == 1
                ? Pick(awayLeaveMagicTown_, 0,
                       "You have chosen to leave Magic Town without saving. You will lose all relationship, fame, and "
                       "inventory changes that occurred during your visit.  If you would like to save your "
                       "relationship and inventory changes, please use the pay phone to leave this lot.")
                : Pick(awayLeaveMagicTown_, 2,
                       "You have chosen to leave Magic Town without saving. You will lose all relationship, fame, and "
                       "inventory changes that occurred during your visit.  If you would like to save your "
                       "relationship and inventory changes, please use a \"Hole in the Ground\" to leave this lot.")};
    return {Pick(awayLeaveCommunity_, 1, "Leaving?"),
            Pick(awayLeaveCommunity_, 0,
                 "You have chosen to leave a Community area without saving. You will lose all relationship, fame, and "
                 "inventory changes that occurred during your visit.  If you would like to save your relationship and "
                 "inventory changes, please call Old Town Shuttle from the pay phone to return home.")};
}

std::string OriginalUIStrings::CatalogCategoryTip(int index, bool room, std::string_view fallback) const {
    return Value(150, (room ? 0 : 8) + index, fallback);
}

std::string OriginalUIStrings::CatalogFunctionSubsortTip(int category, int index, std::string_view fallback) const {
    switch (index) {
        case 0:
        case 1:
        case 2:
        case 3:
            return Value(static_cast<std::uint16_t>(200 + category), index, fallback);
        case 4:
            return Value(210, 3, fallback);
        case 5:
            return Value(210, 4, fallback);
        case 6:
            return Value(210, 1, fallback);
        case 7:
            return Value(210, 2, fallback);
        default:
            return std::string(fallback);
    }
}

std::string OriginalUIStrings::BuildToolTip(int index, std::string_view fallback) const {
    const auto* entry = At(buildTooltips_, index);
    return entry && !IsBlank(*entry) ? *entry : std::string(fallback);
}

OriginalUIStrings::TerrainItem OriginalUIStrings::TerrainCatalogItemAt(int mode) const {
    // In the C#'s TerrainBrushMode order: Lower, Level, Raise, Grass.
    constexpr int Triples[] = {1, 2, 0, 3};
    constexpr const char* Labels[] = {"Lower", "Level", "Raise", "Grass"};
    if (mode < 0 || mode > 3) throw Base::ArgumentOutOfRangeException("mode");

    const int baseIndex = Triples[mode] * 3;
    std::optional<std::int32_t> price;
    if (const auto* entry = At(terrainCatalogStrings_, baseIndex)) price = Base::TryParseInt32(Base::Trim(*entry));
    const auto* description = At(terrainCatalogStrings_, baseIndex + 2);
    return {price.value_or(1), Entry(terrainCatalogStrings_, baseIndex + 1, Labels[mode]),
            description ? *description : std::string()};
}

// Live.iff STR# 140 entry 0 is the panel title.
std::string OriginalUIStrings::InterestTip(int index, std::string_view fallback) const {
    const auto* entry = At(interestTooltips_, index + 1);
    return entry && !IsBlank(*entry) ? *entry : std::string(fallback);
}

std::optional<std::string> OriginalUIStrings::MotiveHelp(int index, bool pet) const {
    const int stringIndex = index * 2 + 2;
    if (stringIndex < 0) return std::nullopt;
    if (pet)
        if (const auto* entry = At(petMotiveLabels_, stringIndex); entry && !entry->empty()) return *entry;
    if (const auto* entry = At(motiveLabels_, stringIndex); entry && !entry->empty()) return *entry;
    return std::nullopt;
}

std::string OriginalUIStrings::PeoplePanelName(int stringIndex, std::string_view fallback) const {
    if (const auto* entry = At(peoplePanelNames_, stringIndex); entry && !IsBlank(*entry)) return *entry;
    if (!IsBlank(fallback)) return std::string(fallback);
    if (stringIndex >= 0 && stringIndex < static_cast<int>(std::size(DefaultPeoplePanelTips)))
        return DefaultPeoplePanelTips[stringIndex];
    return std::string(fallback);
}

std::vector<OriginalUIStrings::HelpTopic> OriginalUIStrings::HelpTopics() const {
    const Strings entries = GetTable(tables_, 166);
    std::vector<HelpTopic> topics;
    topics.reserve((entries.size() + 1) / 2);
    for (std::size_t index = 0; index < entries.size(); index += 2)
        topics.push_back({entries[index], index + 1 < entries.size() ? entries[index + 1] : std::string()});
    return topics;
}

std::string OriginalUIStrings::InventoryTitle() const { return inventoryTitleText_.value_or("Inventory"); }
std::string OriginalUIStrings::NeedsTitle() const { return Entry(motiveLabels_, 0, "Needs"); }
std::string OriginalUIStrings::RelationshipsTitle() const { return Entry(relationshipStrings_, 0, "Relationships"); }
std::string OriginalUIStrings::PersonalityTitle() const { return Entry(personalityStrings_, 0, "Personality"); }

std::string OriginalUIStrings::PersonalityTraitLabel(int index, bool pet, std::string_view fallback) const {
    return Entry(pet ? petPersonalityStrings_ : personalityStrings_, 1 + index * 7, fallback);
}

std::string OriginalUIStrings::MotiveLabel(int index, bool pet, std::string_view fallback) const {
    const int stringIndex = index * 2 + 1;
    if (stringIndex < 0) return std::string(fallback);
    if (pet)
        if (const auto* entry = At(petMotiveLabels_, stringIndex); entry && !entry->empty()) return *entry;
    return Entry(motiveLabels_, stringIndex, fallback);
}

std::string OriginalUIStrings::HouseLabel(int index, std::string_view fallback) const {
    return Entry(houseLabels_, index, fallback);
}

std::string OriginalUIStrings::HouseLotSize(int index, std::string_view fallback) const {
    return Entry(houseSizes_, index, fallback);
}

std::optional<OriginalUIStrings::TitledText> OriginalUIStrings::HouseHint(int index) const {
    return Titled(housePopupText_, index * 2, index * 2 + 1);
}

std::string OriginalUIStrings::CorruptedFileMessage(std::string_view path) const {
    std::string message = Value(154, 22, "The following file is corrupted: %s");
    for (auto at = message.find("%s"); at != std::string::npos; at = message.find("%s", at + path.size()))
        message.replace(at, 2, path);
    return message;
}

std::string OriginalUIStrings::Format(std::string_view format, const std::vector<std::string>& arguments) {
    std::string result;
    result.reserve(format.size());
    std::size_t argument = 0;
    for (std::size_t i = 0; i < format.size();) {
        if (format[i] == '%' && i + 1 < format.size() && (format[i + 1] == 's' || format[i + 1] == 'd')) {
            if (argument < arguments.size()) result += arguments[argument++];
            i += 2;
        } else {
            result += format[i++];
        }
    }
    return result;
}

std::string OriginalUIStrings::Simoleons(int amount) {
    std::string digits = std::to_string(std::int64_t{amount});
    const int first = amount < 0 ? 1 : 0;
    for (int at = static_cast<int>(digits.size()) - 3; at > first; at -= 3)
        digits.insert(static_cast<std::size_t>(at), 1, ',');
    return "§" + digits;
}

std::optional<CGPoint> OriginalUIStrings::Point(std::string_view value) {
    const std::string_view trimmed = Base::Trim(value);
    if (trimmed.size() < 2 || trimmed.front() != '(' || trimmed.back() != ')') return std::nullopt;

    const std::string_view inner = trimmed.substr(1, trimmed.size() - 2);
    const std::size_t separator = inner.find(';');
    if (separator == std::string_view::npos || inner.find(';', separator + 1) != std::string_view::npos)
        return std::nullopt;

    const auto x = Base::TryParseInt32(Base::Trim(inner.substr(0, separator)));
    const auto y = Base::TryParseInt32(Base::Trim(inner.substr(separator + 1)));
    if (!x || !y) return std::nullopt;
    return CGPoint{static_cast<double>(*x), static_cast<double>(*y)};
}

std::string OriginalUIStrings::CareerSkill(std::string_view name) const {
    // OriginalGameplayLayout.Skills
    constexpr std::string_view Skills[] = {"Cooking", "Mechanical", "Charisma", "Body", "Logic", "Creativity"};
    const auto found = std::find(std::begin(Skills), std::end(Skills), name);
    if (found != std::end(Skills)) {
        const auto* label = At(jobLabels_, static_cast<int>(found - std::begin(Skills)) + 1);
        if (label && !label->empty()) return *label;
    }

    const int entry = name == "Cooking"      ? 7
                      : name == "Mechanical" ? 8
                      : name == "Logic"      ? 9
                      : name == "Body"       ? 10
                      : name == "Creativity" ? 11
                      : name == "Charisma"   ? 12
                                             : -1;
    if (entry < 0) return std::string(name);

    const std::string localized = Value(160, entry, "+ " + std::string(name));
    std::size_t start = 0;
    while (start < localized.size()) {
        std::size_t next = start;
        const char32_t code = Base::NextCodePoint(localized, next);
        if (code != U'+' && !Base::IsWhiteSpace(code)) break;
        start = next;
    }
    return localized.substr(start);
}

std::string OriginalUIStrings::CareerUnemployed() const {
    const auto* label = At(jobLabels_, 7);
    return label && !label->empty() ? *label : Value(158, 0, "Unemployed");
}

std::string OriginalUIStrings::CareerUnavailable(bool performance) const {
    return Entry(jobLabels_, performance ? 9 : 8, "n/a");
}

std::string OriginalUIStrings::CareerNeedFriends(int count) const {
    return Format(Entry(jobLabels_, 10, "Need %d"), {std::to_string(count)});
}

std::string OriginalUIStrings::CareerJobLabel() const {
    const auto* label = At(jobLabels_, 0);
    return label && !label->empty() ? *label : Value(166, 44, "Job");
}

std::string OriginalUIStrings::PetSkillsTitle() const { return Entry(petSkillPopupTitles_, 0, "Pet Skills"); }
std::string OriginalUIStrings::FameHeader() const { return Entry(fameStrings_, 0, "Fame"); }

std::string OriginalUIStrings::FameNeedFriends(std::string_view starPower, int needed) const {
    return Format(Entry(fameStrings_, 12, "%s (Need %d)"), {std::string(starPower), std::to_string(needed)});
}

std::optional<OriginalUIStrings::TitledText> OriginalUIStrings::FameLevelPopup(int level) const {
    const int titleIndex = 13 + std::clamp(level, 0, 10) * 2;
    return Titled(fameStrings_, titleIndex, titleIndex + 1);
}

std::optional<OriginalUIStrings::TitledText> OriginalUIStrings::FameFriendsPopup() const {
    return Titled(fameStrings_, 37, 38);
}

std::optional<OriginalUIStrings::TitledText> OriginalUIStrings::ReportCardPopup() const {
    return Titled(reportCardStrings_, 1, 2);
}

std::string OriginalUIStrings::ReportCardLabel() const { return reportCardTitleText_.value_or("Report Card"); }

std::string OriginalUIStrings::InterestsTitle() const {
    const auto* title = At(interestTooltips_, 0);
    return title && !title->empty() ? *title : Value(166, 42, "Interests");
}

std::string OriginalUIStrings::Control(std::string_view key) const {
    if (key == "familyName") return Family(12, "Family name");
    if (key == "addSim") return Family(0, "Add Sim");
    if (key == "editSim") return Family(2, "Edit selected Sim");
    if (key == "deleteSim") return Family(1, "Remove selected Sim");
    if (key == "familyCancel") return Family(4, "Cancel family");
    if (key == "familyDone") return Family(3, "Done");
    if (key == "simName") return Sim(26, "Sim name");
    if (key == "male") return Sim(3, "Male");
    if (key == "female") return Sim(2, "Female");
    if (key == "adult") return Sim(0, "Adult");
    if (key == "child") return Sim(1, "Child");
    if (key == "light") return Sim(6, "Light skin");
    if (key == "medium") return Sim(5, "Medium skin");
    if (key == "dark") return Sim(4, "Dark skin");
    if (key == "previousHead") return Sim(9, "Previous head");
    if (key == "nextHead") return Sim(10, "Next head");
    if (key == "previousBody") return Sim(7, "Previous outfit");
    if (key == "nextBody") return Sim(8, "Next outfit");
    if (key == "personality") return Sim(16, "Personality traits");
    if (key == "biography") return Sim(24, "Biography");
    if (key == "simCancel") return Sim(12, "Cancel");
    if (key == "simDone") return Sim(11, "Done");
    return std::string(key);
}

std::string OriginalUIStrings::Value(std::uint16_t table, int index, std::string_view fallback) const {
    const auto strings = tables_.find(table);
    if (strings != tables_.end())
        if (const auto* entry = At(strings->second, index); entry && !IsBlank(*entry)) return *entry;
    return std::string(fallback);
}

// One string each.
std::string OriginalUIStrings::PhoneBookCallVerb() const { return Value(180, 0, "Call"); }
std::string OriginalUIStrings::PhoneBookCallButton() const { return Value(180, 1, "Call"); }
std::string OriginalUIStrings::PhoneBookDoesNotKnowAnyone() const { return Value(180, 2, "doesn't know anyone."); }
std::string OriginalUIStrings::Camera(int index, std::string_view fallback) const {
    return Value(140, index, fallback);
}
std::string OriginalUIStrings::PictureInPictureTip() const { return Value(156, 0, "Click to center"); }
std::string OriginalUIStrings::PausedText() const { return Value(148, 0, "Paused"); }
std::string OriginalUIStrings::Album(int index, std::string_view fallback) const { return Value(144, index, fallback); }
std::string OriginalUIStrings::AlbumDescription() const { return Value(154, 3, "No Description"); }
std::string OriginalUIStrings::InsufficientFunds() const { return Value(137, 24, "Insufficient funds"); }
std::string OriginalUIStrings::Family(int index, std::string_view fallback) const {
    return Value(129, index, fallback);
}
std::string OriginalUIStrings::FamilyCancelConfirmationTitle() const { return Family(7, "Cancel?"); }
std::string OriginalUIStrings::FamilyCancelConfirmationMessage() const {
    return Family(8, "Are you sure you want to cancel and lose this family?");
}
std::string OriginalUIStrings::FamilyDoneConfirmationTitle() const { return Family(13, "Finished?"); }
std::string OriginalUIStrings::FamilyDoneConfirmationMessage() const {
    return Family(
        14,
        "Are you sure you are finished? You cannot return to the Create A Family screen to edit this family again.");
}
std::string OriginalUIStrings::FamilyDeleteConfirmationTitle() const { return Family(5, "Delete Sim?"); }
std::string OriginalUIStrings::FamilyDeleteConfirmationMessage() const {
    return Family(6, "Are you sure you would like to delete this Sim?");
}
std::string OriginalUIStrings::Sim(int index, std::string_view fallback) const { return Value(130, index, fallback); }
std::string OriginalUIStrings::Sign(int index, std::string_view fallback) const { return Value(164, index, fallback); }
std::string OriginalUIStrings::SaveHouseTitle() const { return Value(153, 15, "Save House"); }
std::string OriginalUIStrings::SaveConfirmationMessage() const {
    return Value(153, 4, "Do you want to save the game?");
}
std::string OriginalUIStrings::LoadHouseTitle() const { return Value(153, 19, "Load House"); }
std::string OriginalUIStrings::LoadConfirmationMessage() const { return Value(131, 8, "Are you sure?"); }
std::string OriginalUIStrings::QuitTitle() const { return Value(153, 1, "Quit?"); }
std::string OriginalUIStrings::QuitSaveTitle() const { return Value(153, 5, "Quit?"); }
std::string OriginalUIStrings::ResetTutorialTitle() const { return Value(153, 7, "Reset Tutorial"); }
std::string OriginalUIStrings::ResetTutorialMessage() const {
    return Value(153, 8,
                 "Are you sure you want to reset the tutorial? The current family in that lot will be evicted.");
}
std::string OriginalUIStrings::ResetTutorialFailedMessage() const {
    return Value(153, 9, "The tutorial could not be reset.");
}
std::string OriginalUIStrings::QuitMessage() const { return Value(153, 2, "Are you sure you want to quit?"); }
std::string OriginalUIStrings::SaveBeforeQuitMessage() const {
    return Value(153, 6, "Do you want to save before quitting?");
}
std::string OriginalUIStrings::SaveFailedMessage() const {
    return Value(153, 14, "An error was encountered saving the house.");
}
std::string OriginalUIStrings::LoadFailedMessage() const { return Value(153, 18, "The house could not be loaded."); }
std::string OriginalUIStrings::PickFamily(int index, std::string_view fallback) const {
    return Value(128, index, fallback);
}
std::string OriginalUIStrings::PurchaseHouseTitle() const { return Value(132, 0, "Purchase House?"); }
std::string OriginalUIStrings::PurchaseHouseMessage() const {
    return Value(132, 1, "Are you sure you want to buy this house?");
}
std::string OriginalUIStrings::VacantLotTitle() const { return Value(133, 0, "No one lives here!"); }
std::string OriginalUIStrings::MissingPackTip(int index, std::string_view fallback) const {
    return Value(225, index, fallback);
}
std::string OriginalUIStrings::ReturnTip(std::string_view fallback) const { return Value(169, 0, fallback); }
std::string OriginalUIStrings::RelationshipFilterTip(int index, std::string_view fallback) const {
    return Value(240, index, fallback);
}
std::string OriginalUIStrings::InventorySortTip(int index, std::string_view fallback) const {
    return Value(241, index, fallback);
}
std::string OriginalUIStrings::PeoplePageTip(int index, std::string_view fallback) const {
    return Value(154, index, fallback);
}
std::string OriginalUIStrings::CatalogBackTip(std::string_view fallback) const { return Value(210, 0, fallback); }
std::string OriginalUIStrings::PeopleRatingTip(int index, std::string_view fallback) const {
    return Value(154, index, fallback);
}
std::string OriginalUIStrings::PanelTip(int index, std::string_view fallback) const {
    return Value(138, index, fallback);
}
std::string OriginalUIStrings::RoofString(int index, std::string_view fallback) const {
    return Value(147, index, fallback);
}
std::string OriginalUIStrings::BudgetCategory(int index, std::string_view fallback) const {
    return Value(146, index, fallback);
}
std::string OriginalUIStrings::BudgetLabel(int index, std::string_view fallback) const {
    return Value(146, index, fallback);
}
std::string OriginalUIStrings::NeighborhoodButtonTip(int index, std::string_view fallback) const {
    return Value(151, index, fallback);
}
std::string OriginalUIStrings::BulldozeTitle() const { return Value(131, 0, "Bulldoze House?"); }
std::string OriginalUIStrings::BulldozeMessage() const { return Value(131, 1, "Do you want to bulldoze this house?"); }
std::string OriginalUIStrings::RezoneTitle() const { return Value(250, 0, "Rezone House?"); }
std::string OriginalUIStrings::RezoneMessage() const {
    return Value(250, 1,
                 "This lot is currently zoned as a %s lot. Please choose what type of lot you want this to be:");
}
std::string OriginalUIStrings::ZoningType(int index) const {
    return Value(251, index, index == 0 ? "Residential" : "Community");
}
std::string OriginalUIStrings::RezoneEvictTitle() const { return Value(131, 6, "Are You Sure?"); }
std::string OriginalUIStrings::RezoneEvictMessage() const {
    return Value(131, 7,
                 "The %s family has net worth of %s. You cannot rezone this lot until the family that is living there "
                 "is evicted. Proceed with the eviction?");
}
std::string OriginalUIStrings::RezoneBulldozeTitle() const { return Value(131, 8, "Are you sure?"); }
std::string OriginalUIStrings::RezoneBulldozeMessage() const {
    return Value(131, 9, "You cannot rezone this lot until it has been bulldozed. Proceed with the bulldoze?");
}
std::string OriginalUIStrings::EvictTitle() const { return Value(131, 2, "Evict Family?"); }
std::string OriginalUIStrings::VacationEvictTitle() const { return Value(131, 17, "Not So Fast!"); }
std::string OriginalUIStrings::VacationEvictMessage() const {
    return Value(
        131, 16,
        "This family is currently on vacation. Strict laws forbid evictions of Sims while they are away from home.");
}
std::string OriginalUIStrings::EvictMessage() const {
    return Value(131, 3, "The %s family has net worth of %s.  Do you want to evict them?");
}
std::string OriginalUIStrings::EvictFailedMessage() const { return Value(131, 11, "Could not evict!"); }
std::string OriginalUIStrings::NothingToBulldozeTitle() const { return Value(131, 4, "Nothing to Bulldoze"); }
std::string OriginalUIStrings::NothingToBulldozeMessage() const {
    return Value(131, 5, "There is nothing here to bulldoze.");
}
std::string OriginalUIStrings::OutfitText(bool pet, int index, std::string_view fallback) const {
    return Value(static_cast<std::uint16_t>(pet ? 221 : 220), index, fallback);
}
std::string OriginalUIStrings::SorryTitle() const { return Value(132, 2, "Sorry"); }
std::string OriginalUIStrings::CannotAffordMessage() const { return Value(132, 3, "You can't afford it."); }
std::string OriginalUIStrings::MoveInErrorTitle() const { return Value(132, 18, "Error!"); }
std::string OriginalUIStrings::MoveInErrorMessage() const { return Value(132, 19, "Could not move in!"); }
std::string OriginalUIStrings::CommunityLotTitle() const { return Value(132, 12, "Community Lot"); }
std::string OriginalUIStrings::CommunityLotMessage() const {
    return Value(132, 13, "You cannot move a family into a community lot.");
}
std::string OriginalUIStrings::HouseOccupiedTitle() const { return Value(132, 14, "House Occupied"); }
std::string OriginalUIStrings::HouseOccupiedMessage() const {
    return Value(132, 15, "This house is occupied by another family.");
}
std::string OriginalUIStrings::ImportFamilyTitle() const { return Value(143, 8, "Import Family"); }
std::string OriginalUIStrings::CorruptedFileTitle() const { return Value(154, 21, "Corrupted File"); }
std::string OriginalUIStrings::NeighborhoodRollover(int index, std::string_view fallback) const {
    return Value(134, index, fallback);
}
std::string OriginalUIStrings::FatalErrorTitle() const { return Value(153, 21, "Fatal Error"); }
std::string OriginalUIStrings::YesButton() const { return Value(152, 2, "Yes"); }
std::string OriginalUIStrings::CancelButton() const { return Value(152, 1, "Cancel"); }
std::string OriginalUIStrings::NoButton() const { return Value(152, 3, "No"); }
std::string OriginalUIStrings::OkButton() const { return Value(152, 0, "OK"); }
std::string OriginalUIStrings::SaveMenuTitle() const { return Value(145, 3, "Save"); }
std::string OriginalUIStrings::LoadMenuTitle() const { return Value(153, 19, "Load"); }
std::string OriginalUIStrings::OptionString(int index, std::string_view fallback) const {
    return Value(145, index, fallback);
}
std::string OriginalUIStrings::SoundOptionsTitle() const { return Value(145, 9, "Sound Options"); }
std::string OriginalUIStrings::SoundEffectVolume() const { return Value(145, 44, "F/X"); }
std::string OriginalUIStrings::SoundMusicVolume() const { return Value(145, 47, "Music"); }
std::string OriginalUIStrings::SoundVoiceVolume() const { return Value(145, 50, "Vox"); }
std::string OriginalUIStrings::CareerSchool() const { return Value(154, 16, "School"); }

}  // namespace SimsSDL
