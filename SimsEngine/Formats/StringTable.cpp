#include "SimsEngine/Formats/StringTable.hpp"

#include <algorithm>
#include <mutex>

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

namespace {
struct ParsedTable {
    StringTable Table;
    std::unordered_map<std::uint8_t, std::vector<std::string>> Languages;
};
std::mutex parsedMutex;

void WriteInt16(Base::Bytes& output, std::int16_t value) {
    std::uint8_t bytes[2];
    Base::BinaryPrimitives::WriteInt16LittleEndian(bytes, value);
    output.insert(output.end(), bytes, bytes + 2);
}

// checked((short)count)
std::int16_t CheckedShort(std::size_t count) {
    if (count > 0x7FFF) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<std::int16_t>(count);
}

void WriteEntry(Base::Bytes& output, const StringEntry& entry, const Base::Encoding& encoding) {
    output.push_back(entry.Language);
    const auto value = encoding.GetBytes(entry.Value);
    output.insert(output.end(), value.begin(), value.end());
    output.push_back(0);
    const auto comment = encoding.GetBytes(entry.Comment);
    output.insert(output.end(), comment.begin(), comment.end());
    output.push_back(0);
}

bool AnyLanguage(const std::vector<StringEntry>& entries, std::uint8_t language) {
    return std::any_of(entries.begin(), entries.end(), [&](const StringEntry& e) { return e.Language == language; });
}
}  // namespace

const std::vector<std::string>& StringTable::CachedLanguage(const IffFile& file, const IffChunk& chunk,
                                                            std::uint8_t language) {
    const std::lock_guard lock(parsedMutex);
    auto& slot = chunk.Parsed();
    if (!slot) slot = std::make_shared<ParsedTable>(ParsedTable{Read(file, chunk), {}});
    auto& parsed = *static_cast<ParsedTable*>(slot.get());
    const auto found = parsed.Languages.find(language);
    if (found != parsed.Languages.end()) return found->second;
    return parsed.Languages.emplace(language, parsed.Table.ForLanguage(language)).first->second;
}

std::vector<std::string> StringTable::UncachedLanguage(const IffFile& file, const IffChunk& chunk,
                                                       std::uint8_t language) {
    const std::lock_guard lock(parsedMutex);  // a chunk's bytes are first read under it
    return Read(file, chunk).ForLanguage(language);
}

StringTable StringTable::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    std::vector<StringEntry> entries;
    if (reader.Remaining() < 2) return StringTable(0, std::move(entries), false);
    const auto format = reader.S16();
    bool truncated = false;
    switch (format) {
        case -1:
            for (int index = 0, count = reader.S16(); index < count; index++)
                entries.push_back({reader.CString(1), "", 0});
            break;
        case -2:
            for (int index = 0, count = reader.S16(); index < count; index++) {
                auto value = reader.CString(1);
                auto comment = reader.CString(1);
                entries.push_back({std::move(value), std::move(comment), 0});
            }
            break;
        case -3:
            for (int index = 0, count = reader.S16(); index < count; index++) {
                const auto language = reader.U8();
                const std::uint8_t decodeLanguage = language == 0 ? 1 : language;
                auto value = reader.CString(decodeLanguage);
                auto comment = reader.CString(decodeLanguage);
                entries.push_back({std::move(value), std::move(comment), language});
            }
            break;
        case -4:
            for (int set = 0, sets = reader.U8(); set < sets; set++)
                for (int index = 0, count = reader.U16(); index < count; index++) {
                    reader.U8();
                    auto value = reader.VariableLengthString();
                    auto comment = reader.VariableLengthString();
                    entries.push_back({std::move(value), std::move(comment), static_cast<std::uint8_t>(set + 1)});
                }
            break;
        default:
            if (format < 0) break;
            for (int index = 0; index < format; index++) {
                const int length = reader.Remaining() > 0 ? reader.U8() : -1;
                if (length < 0 || length > reader.Remaining()) {
                    truncated = true;
                    break;
                }
                const auto span = reader.Bytes(length);
                Base::Bytes bytes(span.begin(), span.end());
                for (auto& value : bytes) value = value == 0xA1 ? 'o' : value == 0xD5 ? '\'' : value;
                entries.push_back({ResourceReader::Decode(bytes, 1), "", 0});
            }
            break;
    }
    return StringTable(format, std::move(entries), truncated);
}

std::vector<std::string> StringTable::ForLanguage(std::uint8_t language) const {
    if (format_ != -3) {
        std::vector<std::string> values;
        values.reserve(entries_.size());
        for (const auto& entry : entries_) values.push_back(entry.Value);
        return values;
    }
    auto chosen = Pick(language);
    return chosen.empty() && language != 1 ? PickEnglishFallback() : chosen;
}

std::string StringTable::GetString(int index, std::uint8_t language) const {
    if (index < 0) return {};
    const auto list = ForLanguage(language);
    if (index < static_cast<int>(list.size()) && !list[index].empty()) return list[index];
    if (language != 1) {
        const auto english = ForLanguage(1);
        if (index < static_cast<int>(english.size()) && !english[index].empty()) return english[index];
    }
    return {};
}

Base::Bytes StringTable::WriteWithValue(int number, const std::string& value, std::uint8_t language) const {
    if (number < 1) throw Base::ArgumentOutOfRangeException("number must be at least 1.");
    auto entries = entries_;
    const std::uint8_t target = AnyLanguage(entries_, language) ? language : 1;
    int seen = 0;
    const auto at = std::find_if(entries.begin(), entries.end(),
                                 [&](const StringEntry& e) { return e.Language == target && ++seen == number; });
    if (at == entries.end()) throw Base::ArgumentOutOfRangeException("The table has no such string.");
    at->Value = value;
    Base::Bytes output;
    WriteInt16(output, -3);
    WriteInt16(output, CheckedShort(entries.size()));
    for (const auto& entry : entries) WriteEntry(output, entry, ResourceReader::EncodingForLanguage(entry.Language));
    return output;
}

Base::Bytes StringTable::WriteLanguageValues(const std::vector<std::string>& values, std::uint8_t language) const {
    auto entries = entries_;
    if (format_ != -3) {
        const std::uint8_t normalizedLang = language == 0 ? 1 : language;
        std::vector<StringEntry> converted;
        converted.reserve(std::max(entries.size(), values.size()));
        for (std::size_t i = 0; i < values.size(); i++) {
            const auto comment = i < entries.size() ? entries[i].Comment : std::string();
            converted.push_back({values[i], comment, normalizedLang});
        }
        return EncodeFormatMinusThree(converted);
    }

    const std::uint8_t target = AnyLanguage(entries, language) ? language
                                : AnyLanguage(entries, 1)      ? 1
                                : AnyLanguage(entries, 0)      ? 0
                                : language == 0                ? 1
                                                               : language;

    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < entries.size(); i++)
        if (entries[i].Language == target) indices.push_back(i);

    const auto common = std::min(indices.size(), values.size());
    for (std::size_t i = 0; i < common; i++) entries[indices[i]].Value = values[i];

    if (values.size() > indices.size()) {
        auto insertAt = !indices.empty() ? indices.back() + 1 : entries.size();
        const std::uint8_t emitLanguage = target == 0 ? 1 : target;
        for (auto i = indices.size(); i < values.size(); i++)
            entries.insert(entries.begin() + static_cast<std::ptrdiff_t>(insertAt++),
                           StringEntry{values[i], "", emitLanguage});
    }

    return EncodeFormatMinusThree(entries);
}

Base::Bytes StringTable::CreateLanguageValues(const std::vector<std::string>& values, std::uint8_t language) {
    const std::uint8_t emitLanguage = language == 0 ? 1 : language;
    std::vector<StringEntry> entries;
    entries.reserve(values.size());
    for (const auto& value : values) entries.push_back({value, "", emitLanguage});
    return EncodeFormatMinusThree(entries);
}

Base::Bytes StringTable::EncodeFormatMinusThree(const std::vector<StringEntry>& entries) {
    Base::Bytes output;
    WriteInt16(output, -3);
    WriteInt16(output, CheckedShort(entries.size()));
    for (const auto& entry : entries)
        WriteEntry(output, entry, ResourceReader::EncodingForLanguage(entry.Language == 0 ? 1 : entry.Language));
    return output;
}

std::vector<std::string> StringTable::Pick(std::uint8_t language) const {
    std::vector<std::string> result;
    int previous = -1;
    std::size_t number = 0;
    for (const auto& entry : entries_) {
        const int entryLanguage = entry.Language == 0 ? language : entry.Language;
        if (entryLanguage != previous) {
            number = 0;
            previous = entryLanguage;
        }
        if (entryLanguage != language) continue;
        if (number < result.size())
            result[number] = entry.Value;
        else
            result.push_back(entry.Value);
        number++;
    }
    return result;
}

std::vector<std::string> StringTable::PickEnglishFallback() const {
    std::vector<std::string> result;
    int previous = -1;
    std::size_t number = 0;
    for (const auto& entry : entries_) {
        const int entryLanguage = entry.Language == 0 ? 1 : entry.Language;
        if (entryLanguage != previous) {
            number = 0;
            previous = entryLanguage;
        }
        if (entryLanguage != 1) continue;
        if (number < result.size())
            result[number] = entry.Value;
        else
            result.push_back(entry.Value);
        number++;
    }
    return result;
}

}  // namespace SimsEngine::Formats
