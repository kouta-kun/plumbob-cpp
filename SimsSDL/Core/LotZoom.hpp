#pragma once

// LotZoom and LotZoomExtensions, from Core/ScenePicking.cs.
#include <algorithm>

namespace SimsSDL {

enum class LotZoom { Farthest = 0, Far = 1, Medium = 2, Near = 3, Closer = 4, Closest = 5 };

inline constexpr LotZoom GameplayDefaultZoom = LotZoom::Far;

inline float Factor(LotZoom zoom) {
    switch (zoom) {
        case LotZoom::Farthest: return 0.33f;
        case LotZoom::Far: return 0.5f;
        case LotZoom::Near: return 2.0f;
        case LotZoom::Closer: return 3.0f;
        case LotZoom::Closest: return 4.0f;
        default: return 1.0f;
    }
}

inline LotZoom AssetZoom(LotZoom zoom) {
    if (zoom <= LotZoom::Far) return LotZoom::Far;
    return zoom == LotZoom::Medium ? LotZoom::Medium : LotZoom::Near;
}

inline float SoundGain(LotZoom zoom) { return 1.0f / static_cast<float>(4 - static_cast<int>(AssetZoom(zoom))); }

inline LotZoom Stepped(LotZoom zoom, int steps) {
    return static_cast<LotZoom>(std::clamp(static_cast<int>(zoom) + steps, 0, static_cast<int>(LotZoom::Closest)));
}

}  // namespace SimsSDL
