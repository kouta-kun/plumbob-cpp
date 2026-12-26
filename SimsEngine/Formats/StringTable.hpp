#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

struct StringEntry {
    std::string Value;
    std::string Comment;
    std::uint8_t Language = 0;
    friend bool operator==(const StringEntry&, const StringEntry&) = default;
};

class StringTable {
public:
    std::int16_t Format() const { return format_; }
    const std::vector<StringEntry>& Entries() const { return entries_; }
    bool ReadBySimsExe() const { return format_ != -4; }
    bool Truncated() const { return truncated_; }

    // The result lives as long as the chunk.
    static const std::vector<std::string>& CachedLanguage(const IffFile& file, const IffChunk& chunk,
                                                          std::uint8_t language);
    static std::vector<std::string> UncachedLanguage(const IffFile& file, const IffChunk& chunk, std::uint8_t language);
    static StringTable Read(const IffFile& file, const IffChunk& chunk);

    std::vector<std::string> ForLanguage(std::uint8_t language) const;
    std::string GetString(int index, std::uint8_t language) const;
    Base::Bytes WriteWithValue(int number, const std::string& value, std::uint8_t language) const;
    Base::Bytes WriteLanguageValues(const std::vector<std::string>& values, std::uint8_t language) const;
    static Base::Bytes CreateLanguageValues(const std::vector<std::string>& values, std::uint8_t language = 1);

private:
    StringTable(std::int16_t format, std::vector<StringEntry> entries, bool truncated)
        : format_(format), entries_(std::move(entries)), truncated_(truncated) {}
    static Base::Bytes EncodeFormatMinusThree(const std::vector<StringEntry>& entries);
    std::vector<std::string> Pick(std::uint8_t language) const;
    std::vector<std::string> PickEnglishFallback() const;

    std::int16_t format_;
    std::vector<StringEntry> entries_;
    bool truncated_;
};

}  // namespace SimsEngine::Formats
