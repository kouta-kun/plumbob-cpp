#include "SimsEngine/Simulation/InteractionBehaviorScope.hpp"

#include "Base/Exceptions.hpp"

namespace SimsEngine::Simulation {

int InteractionBehaviorActionList::FindIndex(const std::string& first, const std::string& second) const {
    for (std::size_t index = 0; index < Entries.size(); index++) {
        const auto& entry = *Entries[index];
        if (AsciiEqualsIgnoreCase(entry.First, first) && AsciiEqualsIgnoreCase(entry.Second, second))
            return static_cast<int>(index);
    }
    return -1;
}

bool InteractionBehaviorActionList::AsciiEqualsIgnoreCase(const std::string& left, const std::string& right) {
    if (left.size() != right.size()) return false;
    const auto fold = [](char value) {
        return value >= 'A' && value <= 'Z' ? static_cast<char>(value + ('a' - 'A')) : value;
    };
    for (std::size_t index = 0; index < left.size(); index++)
        if (fold(left[index]) != fold(right[index])) return false;
    return true;
}

InteractionBehaviorAction::InteractionBehaviorAction(std::string first, std::string second)
    : First(std::move(first)), Second(std::move(second)) {}

InteractionBehaviorActionQuery InteractionBehaviorActionQueryBuilder::Build(const std::optional<std::string>& source,
                                                                            bool afterSemicolon) {
    const auto input = CStringPrefix(source.value_or(std::string()));
    const auto temporary = Truncate(input, TemporaryCapacity - 1);
    const auto semicolon = temporary.find(';');
    auto section = semicolon == std::string::npos ? (afterSemicolon ? std::string() : temporary)
                   : afterSemicolon               ? temporary.substr(semicolon + 1)
                                                  : temporary.substr(0, semicolon);
    section = Truncate(section, TemporaryCapacity - 1);

    const auto comma = section.find(',');
    auto second = section;
    if (comma != std::string::npos) {
        const auto prefix = section.substr(0, comma);
        const auto suffix = section.substr(comma + 1);
        const auto equals = suffix.find('=');
        second = equals == std::string::npos ? suffix : prefix + suffix.substr(equals + 1);
    }

    return {std::string(), AsciiLower(Truncate(second, OutputCapacity - 1))};
}

InteractionBehaviorActionQuery InteractionBehaviorActionQueryBuilder::BuildBodyStringQuery(
    const std::optional<std::string>& source, bool afterSemicolon) {
    const auto input = CStringPrefix(source.value_or(std::string()));
    const auto temporary = Truncate(input, TemporaryCapacity - 1);
    const auto semicolon = temporary.find(';');
    auto section = semicolon == std::string::npos ? (afterSemicolon ? std::string() : temporary)
                   : afterSemicolon               ? temporary.substr(semicolon + 1)
                                                  : temporary.substr(0, semicolon);
    section = Truncate(section, TemporaryCapacity - 1);

    const auto comma = section.find(',');
    if (comma == std::string::npos) return {AsciiLower(Truncate(section, OutputCapacity - 1)), std::string()};

    const auto first = AsciiLower(Truncate(section.substr(0, comma), OutputCapacity - 1));
    const auto suffix = section.substr(comma + 1);
    const auto equals = suffix.find('=');
    std::string second;
    if (equals == std::string::npos) {
        second = AsciiLower(Truncate(suffix, OutputCapacity - 1));
    } else {
        const auto keyPrefix = AsciiLower(Truncate(suffix.substr(0, equals + 1), OutputCapacity - 1));
        second = Truncate(keyPrefix + suffix.substr(equals + 1), OutputCapacity - 1);
    }

    return {first, second};
}

int InteractionBehaviorActionQueryBuilder::FindMatchingIndex(const InteractionBehaviorActionList& list,
                                                             const std::optional<std::string>& source,
                                                             bool afterSemicolon) {
    bool hasAppearanceNames = false;
    for (const auto& entry : list.Entries) {
        if (!entry->First.empty()) {
            hasAppearanceNames = true;
            break;
        }
    }

    const auto query = hasAppearanceNames ? BuildBodyStringQuery(source, afterSemicolon) : Build(source, afterSemicolon);
    return list.FindIndex(query.First, query.Second);
}

std::string InteractionBehaviorActionQueryBuilder::BuildSelectedActionUpdate(const std::string& action) {
    return Truncate("," + CStringPrefix(action), TemporaryCapacity - 1);
}

std::string InteractionBehaviorActionQueryBuilder::BuildSelectedActionUpdate(const InteractionBehaviorAction& action) {
    return Truncate(CStringPrefix(action.First) + "," + CStringPrefix(action.Second), TemporaryCapacity - 1);
}

std::string InteractionBehaviorActionQueryBuilder::CStringPrefix(const std::string& value) {
    return value.substr(0, value.find('\0'));
}

// The limit counts UTF-16 units, as in the C#; a character that would be split is dropped whole.
std::string InteractionBehaviorActionQueryBuilder::Truncate(const std::string& value, int maximumLength) {
    std::size_t at = 0;
    int units = 0;
    while (at < value.size()) {
        const auto lead = static_cast<unsigned char>(value[at]);
        const std::size_t length = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        units += length == 4 ? 2 : 1;
        if (units > maximumLength) break;
        at += length;
    }
    return value.substr(0, at);
}

std::string InteractionBehaviorActionQueryBuilder::AsciiLower(const std::string& value) {
    auto result = value;
    for (auto& c : result)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return result;
}

bool InteractionBehaviorActionGroup::TryGet(int mode, InteractionBehaviorActionGroup& group) {
    switch (mode) {
        case 0: group = {0, 0x02}; break;
        case 1: group = {1, 0x1f}; break;
        case 2: group = {2, 0x20}; break;
        case 3: group = {3, 0x21}; break;
        case 4: group = {4, 0x22}; break;
        case 5: group = {5, 0x23}; break;
        default: group = {}; break;
    }
    return static_cast<std::uint32_t>(mode) < InteractionBehaviorScope::ActionArrayCount;
}

InteractionBehaviorScope::InteractionBehaviorScope() = default;

std::shared_ptr<const InteractionBehaviorActionList> InteractionBehaviorScope::ActionList(int index) const {
    if (index < 0 || index >= ActionArrayCount) throw Base::ArgumentOutOfRangeException("index");
    return actionLists_[index];
}

void InteractionBehaviorScope::SetActionList(int index, std::shared_ptr<const InteractionBehaviorActionList> list) {
    if (index < 0 || index >= ActionArrayCount) throw Base::ArgumentOutOfRangeException("index");
    actionLists_[index] = std::move(list);
}

void InteractionBehaviorScope::Close() {
    TypeRecord.reset();
    QueryContext = nullptr;
    actionLists_.fill(nullptr);
    RuntimeContext.ClearStrings();
}

std::shared_ptr<InteractionBehaviorScope> InteractionBehaviorScope::Initialize() {
    return std::shared_ptr<InteractionBehaviorScope>(new InteractionBehaviorScope());
}

InteractionBehaviorRuntimeContext::InteractionBehaviorRuntimeContext(std::int8_t mode)
    : ClearedRange14(0x40), Offset5D(mode) {}

std::optional<std::string> InteractionBehaviorRuntimeContext::StringAt(int index, std::int8_t mode) const {
    if (index > 0 && index <= StringCount(mode)) return strings_[index - 1];
    return std::nullopt;
}

void InteractionBehaviorRuntimeContext::SetString(int index, const std::optional<std::string>& value) {
    if (index <= 0) return;
    while (static_cast<int>(strings_.size()) < index) strings_.emplace_back();
    strings_[index - 1] = value.value_or(std::string());
}

}  // namespace SimsEngine::Simulation
