#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "Base/Memory.hpp"

// C# strings are UTF-16; the port holds text as UTF-8 std::string. These cover the conversions and the
// comparisons the C# makes.
namespace Base {

// System.Text.Encoding, for the encodings the engine uses.
class Encoding {
public:
    static const Encoding& Latin1();
    static const Encoding& UTF8();
    // Encoding.GetEncoding(codepage) for the code pages of the game's languages; others give Latin-1.
    static const Encoding& GetEncoding(int codePage);

    std::string GetString(ByteSpan bytes) const;
    Bytes GetBytes(std::string_view text) const;

private:
    constexpr Encoding(int codePage) : codePage_(codePage) {}
    int codePage_;
};

// Appends one code point as UTF-8.
void AppendUtf8(std::string& out, char32_t code);
// Reads the code point at `at` and moves past it. An invalid sequence gives U+FFFD, as .NET's decoder does.
char32_t NextCodePoint(std::string_view text, std::size_t& at);
// string.Length: the number of UTF-16 code units.
std::size_t Utf16Length(std::string_view text);

char32_t ToUpperInvariant(char32_t code);
// string.ToUpperInvariant()
std::string ToUpperInvariant(std::string_view text);

// StringComparer.OrdinalIgnoreCase
int CompareOrdinalIgnoreCase(std::string_view a, std::string_view b);
bool EqualsOrdinalIgnoreCase(std::string_view a, std::string_view b);
std::size_t HashOrdinalIgnoreCase(std::string_view text);
// string.CompareOrdinal: orders by UTF-16 code units, which differs from UTF-8 byte order above U+D7FF.
int CompareOrdinal(std::string_view a, std::string_view b);

struct OrdinalIgnoreCaseHash {
    std::size_t operator()(const std::string& text) const { return HashOrdinalIgnoreCase(text); }
};
struct OrdinalIgnoreCaseEqual {
    bool operator()(const std::string& a, const std::string& b) const { return EqualsOrdinalIgnoreCase(a, b); }
};
struct OrdinalIgnoreCaseLess {
    bool operator()(std::string_view a, std::string_view b) const { return CompareOrdinalIgnoreCase(a, b) < 0; }
};

}  // namespace Base
