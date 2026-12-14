#pragma once

#include <cstdint>
#include <optional>

namespace SimsEngine::Character {

class AvatarDirection {
public:
    static float Angle(std::int16_t direction);
    static float RootDirection(std::optional<float> animatorDirection, std::int16_t objectDirection,
                               float displacementDirection, std::optional<float> inheritedRootDirection = std::nullopt);
    static float Angle(float direction);

    // Lot-space Y-axis rotation: rotating local +Z by (dir + 6) * pi/4 maps 0->(0,-1), 2->(+1,0), 4->(0,+1), 6->(-1,0).
    static float LotFacingAngle(float direction);

    static float Approach(float current, float target, float maximumStep);
    static float Approach(float current, float target, float maximumStep, bool& clamped);

    // Lot-space octants: direction 0 = -Y, 2 = +X.
    static float Toward(float deltaX, float deltaY);

    static std::int16_t ToObjectDirection(float direction);
    static float Wrap(float direction);
    static float ShortestDelta(float from, float to);
};

}  // namespace SimsEngine::Character
