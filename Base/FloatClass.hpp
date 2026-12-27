#pragma once

#include <bit>
#include <cmath>
#include <cstdint>

// std::isnan, std::isinf and std::isfinite for the engine. The PS2's FPU has no NaN or infinity, so its compiler turns
// std::isnan of a float into false and std::isfinite into true, whatever the bits are; a NaN that was stored as "not
// set yet" then reads as a huge number. These look at a float's bits. Doubles are done in software there and are right.
namespace Base {

template <class T>
bool IsNaN(T value) {
    if constexpr (sizeof(T) == sizeof(std::uint32_t) && std::is_floating_point_v<T>)
        return (std::bit_cast<std::uint32_t>(value) & 0x7fffffffu) > 0x7f800000u;
    else
        return std::isnan(value);
}

template <class T>
bool IsInf(T value) {
    if constexpr (sizeof(T) == sizeof(std::uint32_t) && std::is_floating_point_v<T>)
        return (std::bit_cast<std::uint32_t>(value) & 0x7fffffffu) == 0x7f800000u;
    else
        return std::isinf(value);
}

template <class T>
bool IsFinite(T value) {
    if constexpr (sizeof(T) == sizeof(std::uint32_t) && std::is_floating_point_v<T>)
        return (std::bit_cast<std::uint32_t>(value) & 0x7f800000u) != 0x7f800000u;
    else
        return std::isfinite(value);
}

}  // namespace Base
