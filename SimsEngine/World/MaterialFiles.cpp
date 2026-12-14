#include "SimsEngine/World/MaterialFiles.hpp"

#include <algorithm>
#include <deque>

#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "Base/TextTables.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Formats/StringTable.hpp"

namespace SimsEngine::World::MaterialFiles {

namespace {
// char.ToLowerInvariant
char32_t ToLower(char32_t code) {
    if (code < 0x80) return code >= 'A' && code <= 'Z' ? code + 32 : code;
    if (Base::ToUpperInvariant(code) != code) return code;
    for (const auto& entry : Base::Tables::Upper)
        if (entry.to == code && entry.from > code) return entry.from;
    for (const auto& entry : Base::Tables::Upper)
        if (entry.to == code) return entry.from;
    return code;
}
}  // namespace

std::vector<std::string> EnumerateAllFiles(const std::string& root, bool enumerationOptions) {
    std::vector<std::string> files;
    std::deque<std::string> pending{root};
    while (!pending.empty()) {
        const auto directory = std::move(pending.front());
        pending.pop_front();
        std::vector<std::string> entries;
        try {
            entries = Base::Directory::EnumerateFileSystemEntries(directory);
        } catch (const Base::IOException&) {
            if (!enumerationOptions) throw;
            continue;
        }
        for (auto& entry : entries) {
            if (enumerationOptions && Base::Path::GetFileName(entry).starts_with('.')) continue;
            if (Base::Directory::Exists(entry))
                pending.push_back(std::move(entry));
            else
                files.push_back(std::move(entry));
        }
    }
    return files;
}

std::vector<std::string> FilesByRelativePath(const std::string& root, const std::string& extension) {
    std::vector<std::pair<std::string, std::string>> files;
    for (auto& path : EnumerateAllFiles(root, false))
        if (Base::EqualsOrdinalIgnoreCase(Base::Path::GetExtension(path), extension))
            files.emplace_back(Base::Path::GetRelativePath(root, path), std::move(path));
    std::stable_sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        return Base::CompareOrdinalIgnoreCase(a.first, b.first) < 0;
    });
    std::vector<std::string> paths;
    for (auto& file : files) paths.push_back(std::move(file.second));
    return paths;
}

std::string ToLowerInvariant(std::string_view text) {
    std::string out;
    for (std::size_t at = 0; at < text.size();) Base::AppendUtf8(out, ToLower(Base::NextCodePoint(text, at)));
    return out;
}

bool TryReadPrice(const DynamicMaterialEntry& entry, std::uint8_t language, int& price) {
    price = 0;
    try {
        const auto iff = entry.Open();
        if (const auto* chunk = iff->Find(Formats::ResourceType::Str, 0)) {
            const auto raw = Formats::StringTable::Read(*iff, *chunk).GetString(1, language);
            if (const auto parsed = Base::TryParseInt32(Base::Trim(raw))) price = std::max(0, *parsed);
        }
    } catch (const Base::IOException&) {
        return false;
    } catch (const Base::InvalidDataException&) {
        return false;
    } catch (const Formats::ResourceFormatException&) {
        return false;
    } catch (const Base::ArgumentException&) {
        return false;
    } catch (const Base::OverflowException&) {
        return false;
    }
    return true;
}

}  // namespace SimsEngine::World::MaterialFiles
