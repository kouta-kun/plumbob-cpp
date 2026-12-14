#pragma once

#include <bit>
#include <cstdint>
#include <span>

#include "Base/Exceptions.hpp"
#include "Base/Memory.hpp"

// System.Buffers.Binary.BinaryPrimitives. Every access is byte by byte, so it does not depend on the host byte order.
namespace Base::BinaryPrimitives {

namespace Detail {
template <typename T>
T Read(ByteSpan source, bool bigEndian) {
    if (source.size() < sizeof(T)) throw ArgumentOutOfRangeException("not enough bytes to read");
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < sizeof(T); i++)
        value |= std::uint64_t{source[i]} << (8 * (bigEndian ? sizeof(T) - 1 - i : i));
    return static_cast<T>(value);
}
template <typename T>
void Write(std::span<std::uint8_t> destination, T value, bool bigEndian) {
    if (destination.size() < sizeof(T)) throw ArgumentOutOfRangeException("not enough room to write");
    const auto bits = static_cast<std::uint64_t>(value);
    for (std::size_t i = 0; i < sizeof(T); i++)
        destination[i] = static_cast<std::uint8_t>(bits >> (8 * (bigEndian ? sizeof(T) - 1 - i : i)));
}
}  // namespace Detail

#define BASE_BINARY(Name, Type)                                                                                      \
    inline Type Read##Name##LittleEndian(ByteSpan source) { return Detail::Read<Type>(source, false); }               \
    inline Type Read##Name##BigEndian(ByteSpan source) { return Detail::Read<Type>(source, true); }                   \
    inline void Write##Name##LittleEndian(std::span<std::uint8_t> d, Type v) { Detail::Write<Type>(d, v, false); }    \
    inline void Write##Name##BigEndian(std::span<std::uint8_t> d, Type v) { Detail::Write<Type>(d, v, true); }

BASE_BINARY(UInt16, std::uint16_t)
BASE_BINARY(Int16, std::int16_t)
BASE_BINARY(UInt32, std::uint32_t)
BASE_BINARY(Int32, std::int32_t)
BASE_BINARY(UInt64, std::uint64_t)
BASE_BINARY(Int64, std::int64_t)

#undef BASE_BINARY

inline float ReadSingleLittleEndian(ByteSpan source) {
    return std::bit_cast<float>(Detail::Read<std::uint32_t>(source, false));
}

// BitConverter.SingleToInt32Bits
inline std::int32_t SingleToInt32Bits(float value) { return std::bit_cast<std::int32_t>(value); }

inline std::uint32_t ReverseEndianness(std::uint32_t value) {
    return value >> 24 | (value >> 8 & 0xFF00) | (value << 8 & 0xFF0000) | value << 24;
}

// BitConverter.Int32BitsToSingle
inline float Int32BitsToSingle(std::int32_t value) { return std::bit_cast<float>(value); }

}  // namespace Base::BinaryPrimitives
