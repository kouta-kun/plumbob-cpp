#include "SimsSDL/Core/InstalledGameLanguage.hpp"

#include <algorithm>
#include <climits>
#include <set>
#include <vector>

#include "Base/File.hpp"
#include "Base/Path.hpp"

namespace SimsSDL {

namespace {

struct SupportedLanguage {
    std::uint16_t WindowsID;
    int Code;
    const char* Name;
};

constexpr SupportedLanguage SupportedLanguages[] = {
    {0x0409, 1, "English (US)"},         {0x0809, 2, "English (UK)"},
    {0x040C, 3, "French"},               {0x080C, 3, "French"},
    {0x100C, 3, "French"},               {0x0407, 4, "German"},
    {0x0807, 4, "German"},               {0x0C07, 4, "German"},
    {0x0410, 5, "Italian"},              {0x0810, 5, "Italian"},
    {0x040A, 6, "Spanish"},              {0x0C0A, 6, "Spanish"},
    {0x0413, 7, "Dutch"},                {0x0813, 7, "Dutch"},
    {0x0406, 8, "Danish"},               {0x041D, 9, "Swedish"},
    {0x0414, 10, "Norwegian"},           {0x040B, 11, "Finnish"},
    {0x040D, 12, "Hebrew"},              {0x0419, 13, "Russian"},
    {0x0816, 14, "Portuguese"},          {0x0416, 14, "Portuguese"},
    {0x0411, 15, "Japanese"},            {0x0415, 16, "Polish"},
    {0x0804, 17, "Simplified Chinese"},  {0x1004, 17, "Simplified Chinese"},
    {0x0404, 18, "Traditional Chinese"}, {0x0C04, 18, "Traditional Chinese"},
    {0x1404, 18, "Traditional Chinese"}, {0x041E, 19, "Thai"},
    {0x0412, 20, "Korean"},
};

struct Section {
    std::uint32_t VirtualAddress, VirtualSize, RawOffset, RawSize;
};
struct DirectoryEntry {
    std::uint16_t Id;
    bool Named, Directory;
    int Offset;
};

bool TryAdd(int left, int right, int& value) {
    const std::int64_t sum = std::int64_t{left} + right;
    if (sum < 0 || sum > INT_MAX) {
        value = 0;
        return false;
    }
    value = static_cast<int>(sum);
    return true;
}

bool Fits(Base::ByteSpan data, int offset, int length) {
    int end = 0;
    return offset >= 0 && TryAdd(offset, length, end) && static_cast<std::size_t>(end) <= data.size();
}

std::optional<std::uint16_t> U16(Base::ByteSpan data, int offset) {
    if (!Fits(data, offset, 2)) return std::nullopt;
    const auto at = static_cast<std::size_t>(offset);
    return static_cast<std::uint16_t>(data[at] | (data[at + 1] << 8));
}

std::optional<std::uint32_t> U32(Base::ByteSpan data, int offset) {
    if (!Fits(data, offset, 4)) return std::nullopt;
    std::uint32_t value = 0;
    for (int i = 3; i >= 0; i--) value = value << 8 | data[static_cast<std::size_t>(offset + i)];
    return value;
}

std::optional<int> RvaToOffset(std::uint32_t rva, const std::vector<Section>& sections, std::size_t dataCount) {
    for (const auto& section : sections) {
        const std::uint32_t extent = std::max(section.VirtualSize, section.RawSize);
        if (rva < section.VirtualAddress || rva - section.VirtualAddress >= extent) continue;
        const std::uint32_t delta = rva - section.VirtualAddress;
        if (delta >= section.RawSize) return std::nullopt;
        const std::uint64_t raw = std::uint64_t{section.RawOffset} + delta;
        if (raw >= dataCount) return std::nullopt;
        return static_cast<int>(raw);
    }
    return std::nullopt;
}

std::optional<std::vector<DirectoryEntry>> DirectoryEntries(Base::ByteSpan data, int offset) {
    const auto namedCount = U16(data, offset + 12);
    const auto idCount = U16(data, offset + 14);
    if (!namedCount || !idCount) return std::nullopt;

    const int count = *namedCount + *idCount;
    int entriesStart = 0;
    if (count > 4096 || !TryAdd(offset, 16, entriesStart) || !Fits(data, entriesStart, count * 8)) return std::nullopt;

    std::vector<DirectoryEntry> result;
    result.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; index++) {
        const int entry = entriesStart + index * 8;
        const auto name = U32(data, entry);
        const auto target = U32(data, entry + 4);
        if (!name || !target) return std::nullopt;
        result.push_back({static_cast<std::uint16_t>(*name), (*name & 0x8000'0000u) != 0,
                          (*target & 0x8000'0000u) != 0, static_cast<int>(*target & 0x7FFF'FFFFu)});
    }
    return result;
}

std::set<std::uint16_t> VersionLanguages(Base::ByteSpan data, int rootOffset, const std::vector<Section>& sections) {
    const auto types = DirectoryEntries(data, rootOffset);
    if (!types) return {};

    std::optional<DirectoryEntry> version;
    for (const auto& entry : *types) {
        if (!entry.Named && entry.Id == 16 && entry.Directory) {
            version = entry;
            break;
        }
    }

    int versionDirectory = 0;
    if (!version || !TryAdd(rootOffset, version->Offset, versionDirectory)) return {};
    const auto resources = DirectoryEntries(data, versionDirectory);
    if (!resources) return {};

    std::set<std::uint16_t> languageIDs;
    for (const auto& resource : *resources) {
        int resourceOffset = 0;
        if (!resource.Directory || !TryAdd(rootOffset, resource.Offset, resourceOffset)) continue;
        const auto languages = DirectoryEntries(data, resourceOffset);
        if (!languages) continue;
        for (const auto& language : *languages) {
            int entry = 0;
            if (language.Named || language.Directory || !TryAdd(rootOffset, language.Offset, entry)) continue;
            const auto resourceDataRva = U32(data, entry);
            const auto resourceDataSize = U32(data, entry + 4);
            if (!resourceDataRva || !resourceDataSize || *resourceDataSize < 6 ||
                !RvaToOffset(*resourceDataRva, sections, data.size()))
                continue;
            languageIDs.insert(language.Id);
        }
    }
    return languageIDs;
}

std::optional<std::set<std::uint16_t>> ParseResourceLanguageIDs(Base::ByteSpan data) {
    if (data.size() < 0x40 || data[0] != 0x4D || data[1] != 0x5A) return std::nullopt;

    const auto peOffsetValue = U32(data, 0x3C);
    if (!peOffsetValue || *peOffsetValue > static_cast<std::uint32_t>(INT_MAX)) return std::nullopt;

    const int peOffset = static_cast<int>(*peOffsetValue);
    if (U32(data, peOffset) != 0x4550u) return std::nullopt;
    const auto sectionCount = U16(data, peOffset + 6);
    const auto optionalSize = U16(data, peOffset + 20);
    int optionalStart = 0;
    if (!sectionCount || !optionalSize || !TryAdd(peOffset, 24, optionalStart)) return std::nullopt;
    const auto magic = U16(data, optionalStart);
    if (!magic || (*magic != 0x10B && *magic != 0x20B)) return std::nullopt;

    int directoriesOffset = 0;
    int directoryCountOffset = 0;
    if (!TryAdd(optionalStart, *magic == 0x10B ? 96 : 112, directoriesOffset) ||
        !TryAdd(optionalStart, *magic == 0x10B ? 92 : 108, directoryCountOffset))
        return std::nullopt;

    const auto directoryCount = U32(data, directoryCountOffset);
    int dirEnd = 0;
    int sectionTable = 0;
    if (!directoryCount || *directoryCount <= 2 || !TryAdd(directoriesOffset, 24, dirEnd) ||
        !TryAdd(optionalStart, *optionalSize, sectionTable) || dirEnd > sectionTable)
        return std::nullopt;
    const auto resourceRva = U32(data, directoriesOffset + 16);
    if (!resourceRva || *resourceRva == 0) return std::nullopt;

    std::vector<Section> sections;
    sections.reserve(*sectionCount);
    for (int index = 0; index < *sectionCount; index++) {
        int header = 0;
        if (!TryAdd(sectionTable, index * 40, header)) return std::nullopt;
        const auto virtualSize = U32(data, header + 8);
        const auto virtualAddress = U32(data, header + 12);
        const auto rawSize = U32(data, header + 16);
        const auto rawOffset = U32(data, header + 20);
        if (!virtualSize || !virtualAddress || !rawSize || !rawOffset) return std::nullopt;
        sections.push_back({*virtualAddress, *virtualSize, *rawOffset, *rawSize});
    }

    const auto rootOffset = RvaToOffset(*resourceRva, sections, data.size());
    if (!rootOffset) return std::nullopt;
    return VersionLanguages(data, *rootOffset, sections);
}

}  // namespace

InstalledGameLanguage InstalledGameLanguage::Detect(const std::string& gameRoot) {
    try {
        const std::string exePath = Base::Path::Combine(gameRoot, "Sims.exe");
        if (!Base::FileExists(exePath)) return EnglishUS();
        const Base::Bytes data = Base::ReadAllBytes(exePath);
        return Parse(data).value_or(EnglishUS());
    } catch (const std::exception&) {
        return EnglishUS();
    }
}

std::optional<InstalledGameLanguage> InstalledGameLanguage::Parse(Base::ByteSpan data) {
    const auto languageIDs = ParseResourceLanguageIDs(data);
    if (!languageIDs) return std::nullopt;
    for (const auto& language : SupportedLanguages)
        if (languageIDs->count(language.WindowsID))
            return InstalledGameLanguage{language.Code, language.Name, language.WindowsID};
    return std::nullopt;
}

}  // namespace SimsSDL
