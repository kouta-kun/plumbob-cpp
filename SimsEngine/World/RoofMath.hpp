#pragma once

// .NET behaviour the roof geometry depends on and <cmath> does not share. No C# counterpart.
#include <cmath>
#include <cstdint>
#include <limits>

#include "Base/FloatClass.hpp"
#include "Base/Exceptions.hpp"

namespace SimsEngine::World::RoofMath {

// MathF.Min and MathF.Max: NaN wins, and -0 is less than +0.
inline float Min(float a, float b) {
    if (a != b) {
        if (!Base::IsNaN(a)) return a < b ? a : b;
        return a;
    }
    return std::signbit(a) ? a : b;
}

inline float Max(float a, float b) {
    if (a != b) {
        if (!Base::IsNaN(a)) return b < a ? a : b;
        return a;
    }
    return std::signbit(b) ? a : b;
}

// (int) of a float: .NET 9 saturates, and NaN is 0.
inline int ToInt32(float value) {
    if (Base::IsNaN(value)) return 0;
    if (value >= 2147483648.0f) return std::numeric_limits<std::int32_t>::max();
    if (value <= -2147483648.0f) return std::numeric_limits<std::int32_t>::min();
    return static_cast<int>(value);
}

// MathF.Sign
inline int Sign(float value) {
    if (value > 0) return 1;
    if (value < 0) return -1;
    if (value == 0) return 0;
    throw Base::Exception("Function does not accept floating point Not-a-Number values.");
}

// Enumerable.Min and Max over floats, which keep the first of -0 and +0. The source must not be empty.
template <typename Source, typename Selector>
float LinqMin(const Source& source, Selector selector) {
    bool first = true;
    float value = 0;
    for (const auto& item : source) {
        const float x = selector(item);
        if (first) {
            value = x;
            first = false;
        } else if (x < value) {
            value = x;
        } else if (Base::IsNaN(x)) {
            return x;
        }
        if (Base::IsNaN(value)) return value;
    }
    if (first) throw Base::InvalidOperationException("Sequence contains no elements");
    return value;
}

template <typename Source, typename Selector>
float LinqMax(const Source& source, Selector selector) {
    bool first = true;
    float value = 0;
    for (const auto& item : source) {
        const float x = selector(item);
        if (first || Base::IsNaN(value)) {
            value = x;
            first = false;
        } else if (x > value) {
            value = x;
        }
    }
    if (first) throw Base::InvalidOperationException("Sequence contains no elements");
    return value;
}

}  // namespace SimsEngine::World::RoofMath
