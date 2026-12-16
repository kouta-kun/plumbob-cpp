#include "Base/Base64.hpp"

#include "Base/Exceptions.hpp"

namespace Base {

std::string ToBase64(ByteSpan data) {
    static constexpr char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    std::size_t at = 0;
    for (; at + 3 <= data.size(); at += 3) {
        const unsigned value = data[at] << 16 | data[at + 1] << 8 | data[at + 2];
        out += digits[value >> 18];
        out += digits[(value >> 12) & 63];
        out += digits[(value >> 6) & 63];
        out += digits[value & 63];
    }
    if (const std::size_t rest = data.size() - at; rest > 0) {
        const unsigned value = data[at] << 16 | (rest == 2 ? data[at + 1] << 8 : 0);
        out += digits[value >> 18];
        out += digits[(value >> 12) & 63];
        out += rest == 2 ? digits[(value >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

Bytes FromBase64(std::string_view text) {
    Bytes out;
    unsigned value = 0;
    int count = 0, padding = 0;
    for (const char c : text) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        unsigned digit = 0;
        if (c >= 'A' && c <= 'Z') digit = c - 'A';
        else if (c >= 'a' && c <= 'z') digit = c - 'a' + 26;
        else if (c >= '0' && c <= '9') digit = c - '0' + 52;
        else if (c == '+') digit = 62;
        else if (c == '/') digit = 63;
        else if (c != '=') throw FormatException("The input is not a valid Base-64 string.");
        if (c == '=') padding++;
        else if (padding != 0) throw FormatException("The input is not a valid Base-64 string.");
        value = value << 6 | digit;
        if (++count % 4 == 0) {
            out.push_back(static_cast<std::uint8_t>(value >> 16));
            out.push_back(static_cast<std::uint8_t>(value >> 8));
            out.push_back(static_cast<std::uint8_t>(value));
            value = 0;
        }
    }
    if (count % 4 != 0 || padding > 2 || (padding != 0 && out.size() < static_cast<std::size_t>(padding)))
        throw FormatException("The input is not a valid Base-64 string.");
    out.resize(out.size() - padding);
    return out;
}

}  // namespace Base
