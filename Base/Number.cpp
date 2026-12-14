#include "Base/Number.hpp"

#include <charconv>
#include <cmath>
#include <limits>

#include "Base/Exceptions.hpp"
#include "Base/Text.hpp"

namespace Base {

bool IsWhiteSpace(char32_t code) {
    return (code >= 9 && code <= 13) || code == 32 || code == 0x85 || code == 0xA0 || code == 0x1680 ||
           (code >= 0x2000 && code <= 0x200A) || code == 0x2028 || code == 0x2029 || code == 0x202F || code == 0x205F ||
           code == 0x3000;
}

std::string_view Trim(std::string_view text) {
    std::size_t start = 0, end = 0;
    bool seen = false;
    for (std::size_t at = 0; at < text.size();) {
        const auto from = at;
        if (IsWhiteSpace(NextCodePoint(text, at))) continue;
        if (!seen) start = from;
        seen = true;
        end = at;
    }
    return seen ? text.substr(start, end - start) : std::string_view();
}

std::vector<std::string_view> Split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    for (auto found = text.find(separator); found != std::string_view::npos; found = text.find(separator, start)) {
        parts.push_back(text.substr(start, found - start));
        start = found + 1;
    }
    parts.push_back(text.substr(start));
    return parts;
}

namespace {
// The white space .NET's number parser skips, and the NULs it tolerates at the end.
bool IsNumberSpace(char c) { return c == ' ' || (c >= 9 && c <= 13); }

std::string_view NumberText(std::string_view text, bool allowWhite) {
    while (!text.empty() && text.back() == '\0') text.remove_suffix(1);
    if (allowWhite) {
        while (!text.empty() && IsNumberSpace(text.front())) text.remove_prefix(1);
        while (!text.empty() && IsNumberSpace(text.back())) text.remove_suffix(1);
    }
    return text;
}
}  // namespace

std::optional<std::int32_t> TryParseInt32(std::string_view text, bool allowWhite) {
    text = NumberText(text, allowWhite);
    bool negative = false;
    if (!text.empty() && (text.front() == '+' || text.front() == '-')) {
        negative = text.front() == '-';
        text.remove_prefix(1);
    }
    if (text.empty()) return std::nullopt;
    std::int64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value * 10 + (c - '0');
        if (value > std::int64_t{std::numeric_limits<std::int32_t>::max()} + 1) return std::nullopt;
    }
    if (negative) value = -value;
    if (value > std::numeric_limits<std::int32_t>::max()) return std::nullopt;
    return static_cast<std::int32_t>(value);
}

std::int32_t ParseInt32(std::string_view text) {
    const auto value = TryParseInt32(text);
    if (!value) throw FormatException("The input string '" + std::string(text) + "' was not in a correct format.");
    return *value;
}

std::optional<float> TryParseSingle(std::string_view text) {
    text = NumberText(text, true);
    bool negative = false;
    if (!text.empty() && (text.front() == '+' || text.front() == '-')) {
        negative = text.front() == '-';
        text.remove_prefix(1);
    }
    float value = 0;
    if (EqualsOrdinalIgnoreCase(text, "Infinity") || EqualsOrdinalIgnoreCase(text, "∞")) {
        value = std::numeric_limits<float>::infinity();
    } else if (EqualsOrdinalIgnoreCase(text, "NaN")) {
        return std::numeric_limits<float>::quiet_NaN();
    } else {
        if (text.empty() || !((text.front() >= '0' && text.front() <= '9') || text.front() == '.')) return std::nullopt;
        const auto* end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, value);
        if (result.ptr != end) return std::nullopt;
        if (result.ec == std::errc::result_out_of_range) {
            // Too large is infinity and too small is zero.
            long double wide = 0;
            std::from_chars(text.data(), end, wide);
            value = static_cast<float>(wide);
        } else if (result.ec != std::errc()) {
            return std::nullopt;
        }
    }
    return negative ? -value : value;
}

}  // namespace Base
