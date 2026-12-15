#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "Base/Memory.hpp"

// SHA256.HashData and IncrementalHash(SHA256).
namespace Base {

class Sha256 {
public:
    Sha256();
    void Append(ByteSpan data);
    void Append(std::string_view text) { Append(ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size())); }
    // Finishes the hash and restarts it (GetHashAndReset).
    std::array<std::uint8_t, 32> Finish();

    static std::array<std::uint8_t, 32> Hash(ByteSpan data);
    // Convert.ToHexString: uppercase.
    static std::string ToHex(const std::array<std::uint8_t, 32>& hash);

private:
    void Block(const std::uint8_t* chunk);
    void Reset();

    std::array<std::uint32_t, 8> state_{};
    std::array<std::uint8_t, 64> buffer_{};
    std::size_t buffered_ = 0;
    std::uint64_t length_ = 0;
};

}  // namespace Base
