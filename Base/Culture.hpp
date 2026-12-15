// string.CompareTo / Order() on strings (the current-culture comparer, ICU root collation), for ASCII text.
// Primary order: whitespace, punctuation (CLDR order), symbols, digits, letters (case-insensitive); ties break
// lowercase before uppercase. Strings with non-ASCII bytes fall back to byte order after the ASCII comparison.
#pragma once
#include <string>
#include <string_view>

namespace Base {

inline int CulturePrimary(unsigned char c) {
    static const std::string_view punctuation = "_-,;:!?.'\"()[]{}@*/\\&#%`^+<=>|~$";
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') return 1 + (c == ' ' ? 0 : 1);
    if (c >= '0' && c <= '9') return 100 + (c - '0');
    if (c >= 'a' && c <= 'z') return 200 + (c - 'a');
    if (c >= 'A' && c <= 'Z') return 200 + (c - 'A');
    const auto at = punctuation.find(static_cast<char>(c));
    if (at != std::string_view::npos) return 10 + static_cast<int>(at);
    return 300 + c;
}

inline int CompareCulture(std::string_view a, std::string_view b) {
    const std::size_t n = a.size() < b.size() ? a.size() : b.size();
    for (std::size_t i = 0; i < n; i++) {
        const int x = CulturePrimary(static_cast<unsigned char>(a[i]));
        const int y = CulturePrimary(static_cast<unsigned char>(b[i]));
        if (x != y) return x < y ? -1 : 1;
    }
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    for (std::size_t i = 0; i < n; i++) {
        if (a[i] == b[i]) continue;
        const bool al = a[i] >= 'a' && a[i] <= 'z';
        const bool bl = b[i] >= 'a' && b[i] <= 'z';
        if (al != bl) return al ? -1 : 1;
        return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[i]) ? -1 : 1;
    }
    return 0;
}

}  // namespace Base
