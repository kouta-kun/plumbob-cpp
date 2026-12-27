#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

#include "Base/FloatClass.hpp"
#include "Base/Exceptions.hpp"

// What .NET does implicitly and C++ does not: bounds checks, saturating float-to-int conversion, and Math.Min/Max
// on floats. No C# counterpart.
namespace SimsEngine::World::LotSupport {

// span[index]
template <typename Container>
decltype(auto) At(Container&& items, std::int64_t index) {
    if (index < 0 || index >= static_cast<std::int64_t>(std::size(items)))
        throw Base::IndexOutOfRangeException("Index was outside the bounds of the array.");
    return items[static_cast<std::size_t>(index)];
}

// AsSpan(start, length)
template <typename T>
std::span<T> Slice(std::span<T> items, std::int64_t start, std::int64_t length) {
    if (start < 0 || length < 0 || start + length > static_cast<std::int64_t>(items.size()))
        throw Base::ArgumentOutOfRangeException("Specified argument was out of the range of valid values.");
    return items.subspan(static_cast<std::size_t>(start), static_cast<std::size_t>(length));
}

// (int) of a float or double: saturates, and NaN is 0.
inline std::int32_t ToInt32(double value) {
    if (Base::IsNaN(value)) return 0;
    if (value >= 2147483647.0) return std::numeric_limits<std::int32_t>::max();
    if (value <= -2147483648.0) return std::numeric_limits<std::int32_t>::min();
    return static_cast<std::int32_t>(value);
}

// MathF.Max / MathF.Min: NaN wins, and +0 is above -0.
inline float Max(float a, float b) {
    if (Base::IsNaN(a)) return a;
    if (Base::IsNaN(b)) return b;
    if (a == b) return std::signbit(a) ? b : a;
    return a > b ? a : b;
}
inline float Min(float a, float b) {
    if (Base::IsNaN(a)) return a;
    if (Base::IsNaN(b)) return b;
    if (a == b) return std::signbit(a) ? a : b;
    return a < b ? a : b;
}

}  // namespace SimsEngine::World::LotSupport
