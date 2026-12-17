#include "SimsSDL/Core/HouseholdCreation.hpp"

#include <algorithm>

#include "Base/Text.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

namespace SimsSDL {

namespace {

// Rune.IsControl: the C0 and C1 controls.
bool IsControl(char32_t code) { return code < 0x20 || (code >= 0x7F && code <= 0x9F); }

bool ContainsControl(std::string_view text, bool allowNewline) {
    for (std::size_t at = 0; at < text.size();) {
        const char32_t code = Base::NextCodePoint(text, at);
        if (IsControl(code) && !(allowNewline && code == U'\n')) return true;
    }
    return false;
}

bool BlankOrWhitespace(std::string_view text) {
    for (std::size_t at = 0; at < text.size();) {
        const char32_t code = Base::NextCodePoint(text, at);
        const bool space = code == U' ' || (code >= 0x09 && code <= 0x0D) || code == 0x85 || code == 0xA0 ||
                           code == 0x1680 || (code >= 0x2000 && code <= 0x200A) || code == 0x2028 ||
                           code == 0x2029 || code == 0x202F || code == 0x205F || code == 0x3000;
        if (!space) return false;
    }
    return true;
}

bool IsValidCode(const std::string& code) {
    if (code.size() != 5 || (code[0] != 'm' && code[0] != 'f') || (code[1] != 'a' && code[1] != 'c')) return false;
    for (int i = 2; i < 5; i++)
        if (code[i] < 'a' || code[i] > 'z') return false;
    return true;
}

bool IsValidChoice(const std::optional<std::string>& choice) {
    return !choice || (!choice->empty() && choice->size() <= 128 && !ContainsControl(*choice, false));
}

bool IsValidPersonality(const std::vector<int>& personality) {
    int sum = 0;
    for (const int value : personality) {
        if (value < 0 || value > 1000 || value % 100 != 0) return false;
        sum += value;
    }
    return sum <= 2500;
}

}  // namespace

bool HouseholdCreationRequest::AllowsFamilyNameInput(std::string_view text) {
    static constexpr std::string_view filtered = "\\/|*?:<>\"'%()&;@!#,.";
    return std::none_of(text.begin(), text.end(), [](char c) { return filtered.find(c) != std::string_view::npos; });
}

bool HouseholdCreationRequest::CanInsert(std::string_view inserted, std::string_view current, TextField field) {
    if (inserted.empty()) return false;
    std::size_t limit = 0;
    switch (field) {
        case TextField::FamilyName:
            limit = 24;
            if (!AllowsFamilyNameInput(inserted)) return false;
            break;
        case TextField::FirstName: limit = 25; break;
        case TextField::Biography: limit = 2048; break;
    }
    if (ContainsControl(inserted, field == TextField::Biography)) return false;
    return current.size() + inserted.size() <= limit;
}

void HouseholdCreationRequest::Member::Validate() const {
    if (BlankOrWhitespace(Name) || Name.size() > 25 || ContainsControl(Name, false) || Bio.size() > 2048 ||
        ContainsControl(Bio, true) || !IsValidCode(Code) || (Skin != "lgt" && Skin != "med" && Skin != "drk") ||
        !IsValidChoice(HeadChoice) || !IsValidChoice(BodyChoice) || Personality.size() != 5 ||
        !IsValidPersonality(Personality) || (Zodiac && (*Zodiac < 1 || *Zodiac > 12)))
        throw ContentError("Invalid household member data");
}

void HouseholdCreationRequest::Validate() const {
    if (BlankOrWhitespace(FamilyName) || FamilyName.size() > 24 || !AllowsFamilyNameInput(FamilyName) ||
        ContainsControl(FamilyName, false) || Members.empty() || Members.size() > 8)
        throw ContentError("Invalid household name or member count");
    bool hasAdult = false;
    for (const auto& member : Members) {
        member.Validate();
        if (member.Code.size() >= 2 && member.Code[1] == 'a') hasAdult = true;
    }
    if (!hasAdult) throw ContentError("A household must contain at least one adult Sim");
}

HouseholdAppearanceCatalog HouseholdAppearanceCatalog::FromJson(const Base::Json& json) {
    const auto text = [&](const Base::Json& object, const char* name) {
        const auto* value = object.Find(name);
        return value && value->IsString() ? value->GetString() : std::string();
    };
    const auto choices = [&](const char* name) {
        std::vector<Choice> result;
        const auto* list = json.Find(name);
        if (list && list->IsArray())
            for (const auto& item : list->Items())
                result.push_back({text(item, "id"), text(item, "texture"), text(item, "bodyType")});
        return result;
    };
    HouseholdAppearanceCatalog catalog;
    catalog.Gender = text(json, "gender");
    catalog.Age = text(json, "age");
    catalog.Skin = text(json, "skin");
    catalog.Heads = choices("heads");
    catalog.Bodies = choices("bodies");
    return catalog;
}

std::optional<HouseholdAppearanceSelectionCache::Indices> HouseholdAppearanceSelectionCache::Selection(
    const std::string& gender, const std::string& age) const {
    const auto found = values_.find(gender + "/" + age);
    return found == values_.end() ? std::nullopt : std::optional<Indices>(found->second);
}

void HouseholdAppearanceSelectionCache::Remember(Indices indices, const std::string& gender, const std::string& age) {
    values_[gender + "/" + age] = indices;
}

std::optional<std::vector<int>> HouseholdPersonalityEditor::Step(const std::vector<int>& values, int trait,
                                                                 bool increasing) {
    if (values.size() != 5 || trait < 0 || trait >= static_cast<int>(values.size())) return std::nullopt;
    int total = 0;
    for (const int value : values) {
        if (value < 0 || value > 1000 || value % 100 != 0) return std::nullopt;
        total += value;
    }
    if (total > 2500) return std::nullopt;
    auto result = values;
    if (increasing) {
        if (result[trait] >= 1000 || total >= 2500) return std::nullopt;
        result[trait] += 100;
    } else {
        if (result[trait] <= 0) return std::nullopt;
        result[trait] -= 100;
    }
    return result;
}

}  // namespace SimsSDL
