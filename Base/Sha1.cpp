#include "Base/Sha1.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace Base {

namespace {
std::uint32_t Rotl(std::uint32_t x, int n) { return x << n | x >> (32 - n); }
}  // namespace

std::array<std::uint8_t, 20> Sha1::Hash(ByteSpan data) {
    std::array<std::uint32_t, 5> h = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    std::vector<std::uint8_t> message(data.begin(), data.end());
    const std::uint64_t bits = static_cast<std::uint64_t>(data.size()) * 8;
    message.push_back(0x80);
    while (message.size() % 64 != 56) message.push_back(0);
    for (int i = 7; i >= 0; i--) message.push_back(static_cast<std::uint8_t>(bits >> (i * 8)));
    for (std::size_t offset = 0; offset < message.size(); offset += 64) {
        std::uint32_t w[80];
        for (int i = 0; i < 16; i++) {
            const std::uint8_t* p = message.data() + offset + static_cast<std::size_t>(i) * 4;
            w[i] = static_cast<std::uint32_t>(p[0]) << 24 | static_cast<std::uint32_t>(p[1]) << 16 | static_cast<std::uint32_t>(p[2]) << 8 | p[3];
        }
        for (int i = 16; i < 80; i++) w[i] = Rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            std::uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            const std::uint32_t t = Rotl(a, 5) + f + e + k + w[i];
            e = d; d = c; c = Rotl(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    std::array<std::uint8_t, 20> out{};
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 4; j++) out[static_cast<std::size_t>(i * 4 + j)] = static_cast<std::uint8_t>(h[static_cast<std::size_t>(i)] >> (24 - j * 8));
    return out;
}

std::string Sha1::ToHex(const std::array<std::uint8_t, 20>& hash, std::size_t count) {
    static const char digits[] = "0123456789ABCDEF";
    std::string text;
    for (std::size_t i = 0; i < std::min<std::size_t>(count, hash.size()); i++) {
        text.push_back(digits[hash[i] >> 4]);
        text.push_back(digits[hash[i] & 15]);
    }
    return text;
}

}  // namespace Base
