#include "Base/Text.hpp"

#include <algorithm>
#include <cstdint>

#include "Base/TextTables.hpp"

namespace Base {

namespace {
constexpr int Latin1Page = 28591;
constexpr int Utf8Page = 65001;
constexpr char32_t Replacement = 0xFFFD;

const Tables::CodePage* FindPage(int codePage) {
    for (std::size_t i = 0; i < Tables::CodePageCount; i++)
        if (Tables::CodePages[i].Id == codePage) return &Tables::CodePages[i];
    return nullptr;
}

// Joins the UTF-16 units a code page table yields into UTF-8.
struct Utf16Writer {
    std::string out;
    char16_t high = 0;
    void Put(char16_t unit) {
        if (high != 0) {
            if (unit >= 0xDC00 && unit <= 0xDFFF) {
                AppendUtf8(out, 0x10000 + ((high - 0xD800) << 10) + (unit - 0xDC00));
                high = 0;
                return;
            }
            AppendUtf8(out, Replacement);
            high = 0;
        }
        if (unit >= 0xD800 && unit <= 0xDBFF)
            high = unit;
        else
            AppendUtf8(out, unit >= 0xDC00 && unit <= 0xDFFF ? Replacement : char32_t{unit});
    }
    std::string Finish() {
        if (high != 0) AppendUtf8(out, Replacement);
        high = 0;
        return std::move(out);
    }
};
}  // namespace

const Encoding& Encoding::Latin1() {
    static constexpr Encoding encoding(Latin1Page);
    return encoding;
}

const Encoding& Encoding::UTF8() {
    static constexpr Encoding encoding(Utf8Page);
    return encoding;
}

const Encoding& Encoding::GetEncoding(int codePage) {
    static constexpr Encoding pages[] = {874, 932, 936, 949, 950, 1250, 1251, 1252, 1255};
    for (const auto& page : pages)
        if (page.codePage_ == codePage) return page;
    return codePage == Utf8Page ? UTF8() : Latin1();
}

std::string Encoding::GetString(ByteSpan bytes) const {
    if (codePage_ == Latin1Page) {
        std::string out;
        out.reserve(bytes.size());
        for (const auto value : bytes) AppendUtf8(out, value);
        return out;
    }
    if (codePage_ == Utf8Page) {
        const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        std::string out;
        out.reserve(bytes.size());
        for (std::size_t at = 0; at < text.size();) AppendUtf8(out, NextCodePoint(text, at));
        return out;
    }

    const auto& page = *FindPage(codePage_);
    Utf16Writer writer;
    for (std::size_t at = 0; at < bytes.size(); at++) {
        const auto lead = bytes[at];
        const int row = page.LeadRows ? page.LeadRows[lead] : -1;
        if (row < 0 || at + 1 >= bytes.size()) {
            writer.Put(page.Single[lead]);
            continue;
        }
        const auto packed = page.Pairs[row * 256 + bytes[++at]];
        writer.Put(static_cast<char16_t>(packed & 0xFFFF));
        if ((packed >> 16) != 0xFFFF) writer.Put(static_cast<char16_t>(packed >> 16));
    }
    return writer.Finish();
}

Bytes Encoding::GetBytes(std::string_view text) const {
    Bytes out;
    out.reserve(text.size());
    if (codePage_ == Utf8Page) {
        std::string clean;
        for (std::size_t at = 0; at < text.size();) AppendUtf8(clean, NextCodePoint(text, at));
        out.assign(clean.begin(), clean.end());
        return out;
    }
    const auto* page = FindPage(codePage_);
    for (std::size_t at = 0; at < text.size();) {
        const auto code = NextCodePoint(text, at);
        // A surrogate pair falls back once per UTF-16 unit.
        if (code > 0xFFFF) {
            out.push_back('?');
            out.push_back('?');
            continue;
        }
        const auto found = std::lower_bound(page->Encode.begin(), page->Encode.end(), code,
                                            [](const Tables::EncodeEntry& entry, char32_t value) { return char32_t{entry.code} < value; });
        if (found == page->Encode.end() || char32_t{found->code} != code) {
            out.push_back('?');
            continue;
        }
        if (found->bytes > 0xFF) out.push_back(static_cast<std::uint8_t>(found->bytes >> 8));
        out.push_back(static_cast<std::uint8_t>(found->bytes & 0xFF));
    }
    return out;
}

void AppendUtf8(std::string& out, char32_t code) {
    if (code < 0x80) {
        out.push_back(static_cast<char>(code));
    } else if (code < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (code >> 6)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else if (code < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (code >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (code >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
}

char32_t NextCodePoint(std::string_view text, std::size_t& at) {
    const auto first = static_cast<std::uint8_t>(text[at++]);
    if (first < 0x80) return first;
    int more;
    std::uint8_t low = 0x80, high = 0xBF;
    char32_t code;
    if (first >= 0xC2 && first <= 0xDF) {
        more = 1;
        code = first & 0x1F;
    } else if (first >= 0xE0 && first <= 0xEF) {
        more = 2;
        code = first & 0x0F;
        if (first == 0xE0) low = 0xA0;
        if (first == 0xED) high = 0x9F;
    } else if (first >= 0xF0 && first <= 0xF4) {
        more = 3;
        code = first & 0x07;
        if (first == 0xF0) low = 0x90;
        if (first == 0xF4) high = 0x8F;
    } else {
        return Replacement;
    }
    for (; more > 0; more--) {
        if (at >= text.size()) return Replacement;
        const auto next = static_cast<std::uint8_t>(text[at]);
        if (next < low || next > high) return Replacement;
        code = (code << 6) | (next & 0x3F);
        at++;
        low = 0x80;
        high = 0xBF;
    }
    return code;
}

std::size_t Utf16Length(std::string_view text) {
    std::size_t length = 0;
    for (std::size_t at = 0; at < text.size();) length += NextCodePoint(text, at) > 0xFFFF ? 2 : 1;
    return length;
}

char32_t ToUpperInvariant(char32_t code) {
    if (code < 0x80) return code >= 'a' && code <= 'z' ? code - ('a' - 'A') : code;
    const auto found = std::lower_bound(Tables::Upper.begin(), Tables::Upper.end(), code,
                                        [](const Tables::CaseEntry& entry, char32_t value) { return entry.from < value; });
    return found != Tables::Upper.end() && found->from == code ? found->to : code;
}

namespace {
// A key that sorts code points in UTF-16 code unit order: surrogate pairs come before U+E000..U+FFFF.
char32_t Utf16Order(char32_t code) { return code >= 0xE000 && code <= 0xFFFF ? code + 0x110000 : code; }

template <typename Fold>
int Compare(std::string_view a, std::string_view b, Fold fold) {
    std::size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const auto x = Utf16Order(fold(NextCodePoint(a, i)));
        const auto y = Utf16Order(fold(NextCodePoint(b, j)));
        if (x != y) return x < y ? -1 : 1;
    }
    return i < a.size() ? 1 : j < b.size() ? -1 : 0;
}
}  // namespace

std::string ToUpperInvariant(std::string_view text) {
    std::string upper;
    upper.reserve(text.size());
    for (std::size_t at = 0; at < text.size();) AppendUtf8(upper, ToUpperInvariant(NextCodePoint(text, at)));
    return upper;
}

int CompareOrdinalIgnoreCase(std::string_view a, std::string_view b) { return Compare(a, b, static_cast<char32_t (*)(char32_t)>(ToUpperInvariant)); }

bool EqualsOrdinalIgnoreCase(std::string_view a, std::string_view b) { return CompareOrdinalIgnoreCase(a, b) == 0; }

std::size_t HashOrdinalIgnoreCase(std::string_view text) {
    std::uint64_t hash = 14695981039346656037ull;
    for (std::size_t at = 0; at < text.size();) {
        hash ^= ToUpperInvariant(NextCodePoint(text, at));
        hash *= 1099511628211ull;
    }
    return static_cast<std::size_t>(hash);
}

int CompareOrdinal(std::string_view a, std::string_view b) {
    return Compare(a, b, [](char32_t code) { return code; });
}

}  // namespace Base
