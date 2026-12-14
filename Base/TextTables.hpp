#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

// Data for Base/Text.cpp, generated from .NET by tools/gen_tables.
namespace Base::Tables {

struct EncodeEntry {
    char16_t code;
    std::uint16_t bytes;  // one byte, or lead << 8 | trail
};

struct CaseEntry {
    char32_t from;
    char32_t to;
};

struct CodePage {
    template <std::size_t N>
    constexpr CodePage(int id, const char16_t* single, const short* leadRows, const std::uint32_t* pairs,
                       const EncodeEntry (&encode)[N])
        : Id(id), Single(single), LeadRows(leadRows), Pairs(pairs), Encode(encode) {}

    int Id;
    const char16_t* Single;            // 256 entries
    const short* LeadRows;             // 256 entries (-1: not a lead byte), or null for single-byte pages
    const std::uint32_t* Pairs;        // 256 per lead row: first unit | second unit << 16 (0xFFFF: none)
    std::span<const EncodeEntry> Encode;  // sorted by code; anything absent encodes as '?'
};

extern const CodePage CodePages[];
extern const std::size_t CodePageCount;
extern const std::span<const CaseEntry> Upper;

}  // namespace Base::Tables
