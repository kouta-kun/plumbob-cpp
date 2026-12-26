#pragma once

#include <cmath>

namespace SimsSDL {

// std::pow with its last few results kept, for the gamma conversions that run on every draw with the same few tints:
// without double hardware (and for powf on the PS2) each call costs far more than the search. For the render thread
// only, hence no locking and no thread_local (which is emulated, and locks, on the PS2).
template <typename T>
T CachedPow(T base, T exponent) {
    struct Entry {
        T Base = 0, Exponent = 0, Result = 0;
        bool Used = false;
    };
    static Entry entries[8];
    static unsigned next = 0;
    for (const Entry& entry : entries)
        if (entry.Used && entry.Base == base && entry.Exponent == exponent) return entry.Result;
    const T result = std::pow(base, exponent);
    entries[next++ % 8] = {base, exponent, result, true};
    return result;
}

}  // namespace SimsSDL
