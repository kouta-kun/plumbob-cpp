#include "SimsEngine/Content/TuningOverrideImporter.hpp"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <set>
#include <unordered_map>

#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/Behavior.hpp"

namespace SimsEngine::Content {

using namespace Formats;

namespace {
constexpr std::string_view VersionMarker = "Version ";
constexpr std::string_view GuidMarker = "GUID:";

std::mutex overridesLock;
std::unordered_map<std::uint32_t, std::shared_ptr<const GuidTuningOverrideGroup>> guidOverrides;
std::atomic<int> overridesVersion{0};

// uint.TryParse with AllowHexSpecifier, then with Integer.
std::optional<std::uint32_t> ParseGuid(std::string_view text) {
    const auto digit = [](char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return 99;
    };
    const auto parse = [&](std::string_view digits, int radix) -> std::optional<std::uint32_t> {
        if (digits.empty()) return std::nullopt;
        std::uint64_t value = 0;
        for (const char c : digits) {
            if (digit(c) >= radix) return std::nullopt;
            value = value * radix + digit(c);
            if (value > 0xFFFFFFFFu) return std::nullopt;
        }
        return static_cast<std::uint32_t>(value);
    };
    if (const auto value = parse(text, 16)) return value;
    auto trimmed = Base::Trim(text);
    if (!trimmed.empty() && trimmed[0] == '+') trimmed.remove_prefix(1);
    return parse(trimmed, 10);
}
}  // namespace

InteractionTable GuidTuningOverrideGroup::Apply(const InteractionTable& table) const {
    if (Interactions.empty()) return table;

    std::vector<Interaction> list;
    list.reserve(table.Interactions().size());
    for (int i = 0; i < static_cast<int>(table.Interactions().size()); i++) {
        const auto& interaction = table.Interactions()[i];
        auto ov = Interactions.find(i);
        if (ov == Interactions.end()) ov = Interactions.find(i + 1);
        if (ov == Interactions.end()) ov = Interactions.find(interaction.TtaIndex);
        if (ov == Interactions.end()) {
            list.push_back(interaction);
            continue;
        }

        auto updated = interaction;
        updated.AttenuationCode = ov->second.AttenuationCode.value_or(interaction.AttenuationCode);
        updated.AttenuationValue = ov->second.AttenuationValue.value_or(interaction.AttenuationValue);
        auto& motives = updated.Motives;

        for (const auto& [motiveIndex, motiveOv] : ov->second.Motives) {
            if (motiveIndex < 0) continue;
            while (static_cast<int>(motives.size()) <= motiveIndex) motives.push_back(MotiveAdvertisement{0, 0, 0});

            const auto current = motives[motiveIndex];
            const auto min = motiveOv.ActiveFlag.value_or(current.Minimum);
            const auto delta = motiveOv.DeltaAdjustment
                                   ? static_cast<std::int16_t>(*motiveOv.DeltaAdjustment - current.Minimum)
                                   : current.Delta;
            const auto personality = motiveOv.AdKind.value_or(current.Personality);

            motives[motiveIndex] = MotiveAdvertisement{min, delta, personality};
        }

        list.push_back(std::move(updated));
    }

    return InteractionTable(table.Version(), table.FieldEncoded(), std::move(list));
}

int TuningOverrideImporter::Version() { return overridesVersion.load(); }

void TuningOverrideImporter::ClearGuidOverrides() {
    const std::lock_guard lock(overridesLock);
    guidOverrides.clear();
    overridesVersion++;
}

void TuningOverrideImporter::SetGuidOverride(std::uint32_t guid, std::shared_ptr<const GuidTuningOverrideGroup> group) {
    const std::lock_guard lock(overridesLock);
    guidOverrides[guid] = std::move(group);
    overridesVersion++;
}

std::shared_ptr<const GuidTuningOverrideGroup> TuningOverrideImporter::GetGuidOverrides(std::uint32_t guid) {
    const std::lock_guard lock(overridesLock);
    const auto found = guidOverrides.find(guid);
    return found == guidOverrides.end() ? nullptr : found->second;
}

InteractionTable TuningOverrideImporter::ApplyGuidOverrides(std::uint32_t guid, const InteractionTable& table) {
    const auto group = GetGuidOverrides(guid);
    return group ? group->Apply(table) : table;
}

int TuningOverrideImporter::GetGameAttFromDBAtt(const std::string& attenuation) {
    if (Base::EqualsOrdinalIgnoreCase(attenuation, "none")) return 1;
    if (Base::EqualsOrdinalIgnoreCase(attenuation, "low")) return 2;
    if (Base::EqualsOrdinalIgnoreCase(attenuation, "medium")) return 3;
    if (Base::EqualsOrdinalIgnoreCase(attenuation, "high")) return 4;
    return 3;
}

int TuningOverrideImporter::GetGameAdFromDBImpact(int impact) {
    switch (impact) {
        case 18: return 3;
        case 19: return 11;
        case 20: return 1;
        case 21: return 9;
        case 22: return 7;
        case 23: return 21;
        case 24: return 15;
        case 25: return 14;
        case 26: return 19;
        case 27: return 22;
        case 28: return 16;
        case 33: return 4;
        case 34: return 12;
        case 35: return 2;
        case 36: return 10;
        case 37: return 8;
        default: return -1;
    }
}

int TuningOverrideImporter::MapMotiveCode(int code) {
    static constexpr int codes[] = {0, 9, 6, 5, 15, 7, 8, 3, 13, 14};
    return code >= 0 && code < 10 ? codes[code] : -1;
}

std::vector<std::string> TuningOverrideImporter::Apply(const std::string& gameRoot, const ObjectRegistry& registry) {
    std::vector<std::string> issues;
    const auto gameData = ObjectRegistry::Resolve(gameRoot, "GameData");
    if (!gameData) return issues;

    std::optional<std::string> path;
    for (const auto& candidate : Base::Directory::EnumerateFiles(*gameData))
        if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileName(candidate), "Tuning.txt")) {
            path = candidate;
            break;
        }
    if (!path) return issues;

    std::string text;
    try {
        text = Base::Encoding::Latin1().GetString(Base::ReadAllBytes(*path));
    } catch (const Base::IOException& error) {
        issues.push_back("Could not read " + *path + ": " + error.what());
        return issues;
    }

    return ApplyText(text, registry, gameData);
}

std::vector<std::string> TuningOverrideImporter::ApplyText(const std::string& text, const ObjectRegistry& registry,
                                                           const std::optional<std::string>& gameData) {
    std::vector<std::string> issues;
    const auto rows = ParseRows(text);
    std::size_t widest = 0;
    for (const auto& row : rows) widest = std::max(widest, row.size());
    if (rows.empty() || widest < 2) {
        issues.emplace_back("Tuning.txt must contain rows with at least two tab-separated columns.");
        return issues;
    }

    // Like the C#, a first row with one column throws here.
    const auto& versionCell = rows[0].at(1);
    const auto markerIndex = versionCell.find(VersionMarker);
    int version = 0;
    if (markerIndex == std::string::npos ||
        !TryParseDecimalPrefix(versionCell.substr(markerIndex + VersionMarker.size()), version)) {
        issues.emplace_back("Tuning.txt has no parseable Version header in row 1, column 2.");
        return issues;
    }

    if (version != 2) {
        issues.push_back("Tuning.txt version " + std::to_string(version) + " is not supported; Sims.exe accepts version 2.");
        return issues;
    }
    if (rows.size() < 2) {
        issues.emplace_back("Tuning.txt has no data rows.");
        return issues;
    }

    ClearGuidOverrides();
    std::set<const IffFile*> clearedFiles;
    for (const auto& entry : registry.Entries())
        if (clearedFiles.insert(entry->File.get()).second) BehaviorScope::ClearConstantOverridesForFile(*entry->File);

    const auto count = static_cast<int>(rows.size());
    int rowIndex = 1;
    while (rowIndex < count) {
        const auto& row = rows[rowIndex];
        const auto& fileKey = Cell(row, 0);
        const auto& selector = Cell(row, 1);
        if (fileKey.empty()) {
            rowIndex++;
            continue;
        }

        if (selector.starts_with(GuidMarker)) {
            rowIndex = ParseGuidGroup(rows, rowIndex, registry, issues);
            continue;
        }

        const auto where = "Tuning.txt row " + std::to_string(rowIndex + 1);
        const auto currentFile = gameData ? FindObjectFile(registry, *gameData, fileKey) : nullptr;
        if (!currentFile) {
            issues.push_back(where + " names an unknown object file '" + fileKey + "'.");
            rowIndex = SkipGroup(rows, rowIndex + 1);
            continue;
        }

        int constantIdValue = 0;
        if (!TryParseDecimalPrefix(selector, constantIdValue) || constantIdValue <= 0 || constantIdValue > 0xFFFF) {
            issues.push_back(where + " has an invalid BCON id '" + selector + "'.");
            rowIndex = SkipGroup(rows, rowIndex + 1);
            continue;
        }

        const auto constantId = static_cast<std::uint16_t>(constantIdValue);
        const auto* bconChunk = currentFile->Find(ResourceType::Bcon, constantId);
        if (!bconChunk) {
            issues.push_back(where + " refers to missing BCON " + std::to_string(constantId) + ".");
            rowIndex = SkipGroup(rows, rowIndex + 1);
            continue;
        }

        const auto bcon = Bcon::Read(*currentFile, *bconChunk);
        if (!bcon.TuningOverride) {
            issues.push_back(where + " refers to unflagged BCON " + std::to_string(constantId) + ".");
            rowIndex = SkipGroup(rows, rowIndex + 1);
            continue;
        }

        auto values = bcon.Constants;
        int valueRow = rowIndex + 1;
        while (valueRow < count && !Cell(rows[valueRow], 0).empty()) {
            int index = 0;
            int value = 0;
            if (TryParseDecimalPrefix(Cell(rows[valueRow], 0), index) &&
                TryParseDecimalPrefix(Cell(rows[valueRow], 1), value) && index >= 0 &&
                index < static_cast<int>(values.size())) {
                values[index] = static_cast<std::int16_t>(value);
            } else {
                issues.push_back("Tuning.txt row " + std::to_string(valueRow + 1) + " has an invalid BCON index/value pair.");
            }
            valueRow++;
        }

        BehaviorScope::SetConstantOverrideForFile(*currentFile, constantId, &values);
        rowIndex = SkipGroup(rows, valueRow);
    }

    return issues;
}

int TuningOverrideImporter::ParseGuidGroup(const Rows& rows, int headerRowIndex, const ObjectRegistry& registry,
                                           std::vector<std::string>& issues) {
    const auto& selector = Cell(rows[headerRowIndex], 1);
    auto guidText = Base::Trim(std::string_view(selector).substr(GuidMarker.size()));
    if (guidText.size() >= 2 && guidText[0] == '0' && (guidText[1] == 'x' || guidText[1] == 'X')) guidText.remove_prefix(2);

    const auto guid = ParseGuid(guidText);
    if (!guid || (!registry.Entries().empty() && !registry.Find(*guid))) {
        issues.push_back("Tuning.txt row " + std::to_string(headerRowIndex + 1) + " names an unknown object GUID '" +
                         std::string(guidText) + "'.");
        return SkipGroup(rows, headerRowIndex + 1);
    }

    auto group = std::make_shared<GuidTuningOverrideGroup>(*guid);
    int valueRow = headerRowIndex + 1;

    while (valueRow < static_cast<int>(rows.size()) && !Cell(rows[valueRow], 0).empty()) {
        const auto& dataRow = rows[valueRow];
        const auto& entryIndexText = Cell(dataRow, 0);
        const auto& motiveCodeText = Cell(dataRow, 1);
        const auto keyword = std::string(Base::Trim(Cell(dataRow, 2)));
        const auto paramText = std::string(Base::Trim(Cell(dataRow, 3)));
        const auto where = "Tuning.txt row " + std::to_string(valueRow + 1);

        int entryIndex = 0;
        if (!TryParseDecimalPrefix(entryIndexText, entryIndex) || entryIndex < 0) {
            issues.push_back(where + " has an invalid interaction index '" + entryIndexText + "'.");
            valueRow++;
            continue;
        }

        auto& interactionOverride = group->Interactions[entryIndex];

        int rawMotive = 0;
        int number = 0;
        if (Base::EqualsOrdinalIgnoreCase(keyword, "att")) {
            const auto attCode = GetGameAttFromDBAtt(paramText);
            interactionOverride.AttenuationCode = static_cast<std::uint32_t>(attCode);
            interactionOverride.AttenuationValue = attCode == 1   ? 1.0f
                                                   : attCode == 2 ? 0.66f
                                                   : attCode == 3 ? 0.33f
                                                   : attCode == 4 ? 0.0f
                                                                  : 0.33f;
        } else if (Base::EqualsOrdinalIgnoreCase(keyword, "ads")) {
            if (!TryParseDecimalPrefix(motiveCodeText, rawMotive) || MapMotiveCode(rawMotive) < 0) {
                issues.push_back(where + " has an invalid motive index '" + motiveCodeText + "'.");
            } else if (!TryParseDecimalPrefix(paramText, number) || GetGameAdFromDBImpact(number) < 0) {
                issues.push_back(where + " has an invalid advertisement impact '" + paramText + "'.");
            } else {
                auto& motiveOv = interactionOverride.Motives[MapMotiveCode(rawMotive)];
                motiveOv.AdKind = static_cast<std::int16_t>(GetGameAdFromDBImpact(number));
                motiveOv.ActiveFlag = 1;
            }
        } else if (Base::EqualsOrdinalIgnoreCase(keyword, "mod") || Base::EqualsOrdinalIgnoreCase(keyword, "max")) {
            if (!TryParseDecimalPrefix(motiveCodeText, rawMotive) || MapMotiveCode(rawMotive) < 0) {
                issues.push_back(where + " has an invalid motive index '" + motiveCodeText + "'.");
            } else if (!TryParseDecimalPrefix(paramText, number)) {
                issues.push_back(where + " has an invalid motive delta '" + paramText + "'.");
            } else {
                interactionOverride.Motives[MapMotiveCode(rawMotive)].DeltaAdjustment = static_cast<std::int16_t>(number);
            }
        } else {
            issues.push_back(where + " has an unrecognized keyword '" + keyword + "'.");
        }

        valueRow++;
    }

    SetGuidOverride(*guid, group);
    return SkipGroup(rows, valueRow);
}

TuningOverrideImporter::Rows TuningOverrideImporter::ParseRows(const std::string& text) {
    Rows rows;
    for (auto line : Base::Split(text, '\n')) {
        if (line.ends_with('\r')) line.remove_suffix(1);
        std::vector<std::string> cells;
        for (const auto cell : Base::Split(line, '\t')) cells.emplace_back(cell);
        rows.push_back(std::move(cells));
    }
    if (text.ends_with('\n')) rows.pop_back();
    return rows;
}

int TuningOverrideImporter::SkipGroup(const Rows& rows, int rowIndex) {
    const auto count = static_cast<int>(rows.size());
    while (rowIndex < count && !Cell(rows[rowIndex], 0).empty()) rowIndex++;
    return rowIndex + (rowIndex < count ? 1 : 0);
}

const std::string& TuningOverrideImporter::Cell(const std::vector<std::string>& row, int column) {
    static const std::string empty;
    return column < static_cast<int>(row.size()) ? row[column] : empty;
}

bool TuningOverrideImporter::TryParseDecimalPrefix(const std::string& value, int& number) {
    number = 0;
    const std::string_view text = value;
    const auto trimmed = Base::Trim(text);
    if (trimmed.empty()) return false;
    const auto start = static_cast<std::size_t>(trimmed.data() - text.data());
    auto end = start;
    if (end < text.size() && (text[end] == '+' || text[end] == '-')) end++;
    const auto digitsStart = end;
    while (end < text.size() && text[end] >= '0' && text[end] <= '9') end++;
    if (end == digitsStart) return false;
    const auto parsed = Base::TryParseInt32(text.substr(start, end - start), false);
    number = parsed.value_or(0);
    return parsed.has_value();
}

std::shared_ptr<const IffFile> TuningOverrideImporter::FindObjectFile(const ObjectRegistry& registry,
                                                                      const std::string& gameData, const std::string& key) {
    const auto normalizedKey = NormalizePath(key);
    std::set<std::shared_ptr<const IffFile>> matches;
    for (const auto& entry : registry.Entries()) {
        const auto separator = entry->Source.find("::");
        const auto sourcePath = entry->Source.substr(0, separator);
        const auto resourceName = separator != std::string::npos ? entry->Source.substr(separator + 2)
                                                                 : Base::Path::GetFileName(sourcePath);
        const auto archiveRelative = NormalizePath(Base::Path::GetRelativePath(gameData, sourcePath));
        const auto resourceRelative = NormalizePath(resourceName);
        const auto archiveMemberPath = NormalizePath(archiveRelative + "/" + resourceRelative);
        if (Base::EqualsOrdinalIgnoreCase(archiveRelative, normalizedKey) ||
            Base::EqualsOrdinalIgnoreCase(resourceRelative, normalizedKey) ||
            Base::EqualsOrdinalIgnoreCase(archiveMemberPath, normalizedKey) ||
            Base::EqualsOrdinalIgnoreCase(NormalizePath(Base::Path::GetFileName(resourceName)), normalizedKey) ||
            Base::EqualsOrdinalIgnoreCase(Base::Path::GetFileNameWithoutExtension(resourceName), key))
            matches.insert(entry->File);
    }
    return matches.size() == 1 ? *matches.begin() : nullptr;
}

std::string TuningOverrideImporter::NormalizePath(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    const auto start = path.find_first_not_of("./");
    return start == std::string::npos ? std::string() : path.substr(start);
}

}  // namespace SimsEngine::Content
