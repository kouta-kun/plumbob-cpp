#include "SimsEngine/Formats/FameTuning.hpp"

#include "Base/Number.hpp"
#include "SimsEngine/Formats/StringTable.hpp"

namespace SimsEngine::Formats {

FameTuning FameTuning::Read(const std::string& path) { return Read(IffFile::Open(path)); }

FameTuning FameTuning::Read(const IffFile& iff) {
    auto score = Integers(iff, 5);
    auto friends = Integers(iff, 4);
    std::vector<std::vector<int>> skillRows;
    const auto rows = Strings(iff, 6);
    for (std::size_t index = 0; index < rows.size(); index++)
        skillRows.push_back(ParseSkillRow(rows[index], static_cast<int>(index), iff.Source()));
    if (score.size() != 11 || friends.size() != 11 || skillRows.size() != 11)
        throw Base::InvalidDataException(iff.Source() + ": fame.iff STR# 4, 5 and 6 must each contain 11 star levels.");

    std::vector<std::vector<int>> skills(6);
    for (int skill = 0; skill < 6; skill++)
        for (const auto& row : skillRows) skills[skill].push_back(row[skill]);
    return FameTuning{std::move(score), std::move(friends), std::move(skills)};
}

std::vector<int> FameTuning::Integers(const IffFile& iff, std::uint16_t id) {
    std::vector<int> values;
    for (const auto& value : Strings(iff, id)) values.push_back(Base::ParseInt32(Base::Trim(value)));
    return values;
}

std::vector<std::string> FameTuning::Strings(const IffFile& iff, std::uint16_t id) {
    const auto* chunk = iff.Find(ResourceType::Str, id);
    if (!chunk) throw Base::InvalidDataException(iff.Source() + ": fame.iff is missing STR# " + std::to_string(id) + ".");
    const auto table = StringTable::Read(iff, *chunk);
    if (table.Truncated())
        throw Base::InvalidDataException(iff.Source() + ": fame.iff STR# " + std::to_string(id) + " is truncated.");
    return table.ForLanguage(1);
}

std::vector<int> FameTuning::ParseSkillRow(const std::string& value, int row, const std::string& source) {
    const auto parts = Base::Split(value, ',');
    if (parts.size() != 6)
        throw Base::InvalidDataException(source + ": fame.iff STR# 6 row " + std::to_string(row) +
                                         " must contain six skill thresholds.");
    std::vector<int> values;
    for (const auto part : parts) values.push_back(Base::ParseInt32(Base::Trim(part)));
    return values;
}

}  // namespace SimsEngine::Formats
