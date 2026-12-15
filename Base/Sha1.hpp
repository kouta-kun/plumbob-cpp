#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "Base/Memory.hpp"

// SHA1.HashData and Convert.ToHexString(hash, 0, count): the avatar texture identifiers.
namespace Base {

class Sha1 {
public:
    static std::array<std::uint8_t, 20> Hash(ByteSpan data);
    // Convert.ToHexString(bytes, 0, count): uppercase hex of the first `count` bytes.
    static std::string ToHex(const std::array<std::uint8_t, 20>& hash, std::size_t count = 20);
    // Convert.ToHexString(SHA1.HashData(data), 0, 6).
    static std::string ShortHex(ByteSpan data) { return ToHex(Hash(data), 6); }
};

}  // namespace Base
