#include "Base/Base64.hpp"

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

}  // namespace Base
