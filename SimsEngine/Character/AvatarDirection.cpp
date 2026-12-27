#include "Base/FloatClass.hpp"
#include "SimsEngine/Character/AvatarDirection.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "Base/Exceptions.hpp"
#include "SimsEngine/World/LotSupport.hpp"

namespace SimsEngine::Character {

namespace {
constexpr float Pi = std::numbers::pi_v<float>;
}

float AvatarDirection::Angle(std::int16_t direction) { return Angle(static_cast<float>(direction)); }

float AvatarDirection::RootDirection(std::optional<float> animatorDirection, std::int16_t objectDirection,
                                     float displacementDirection, std::optional<float> inheritedRootDirection) {
    if (inheritedRootDirection && Base::IsFinite(*inheritedRootDirection)) return *inheritedRootDirection;
    const float direction = animatorDirection && Base::IsFinite(*animatorDirection)
                                ? *animatorDirection
                                : static_cast<float>(objectDirection);
    return direction + displacementDirection;
}

float AvatarDirection::Angle(float direction) {
    const float wrapped = Wrap(direction);
    return wrapped * (Pi / 4);
}

float AvatarDirection::LotFacingAngle(float direction) { return Angle(direction + 6.0f); }

float AvatarDirection::Approach(float current, float target, float maximumStep) {
    bool clamped = false;
    return Approach(current, target, maximumStep, clamped);
}

float AvatarDirection::Approach(float current, float target, float maximumStep, bool& clamped) {
    float delta = target - current;
    while (delta >= 4.0f) delta -= 8.0f;
    while (delta < -4.0f) delta += 8.0f;
    clamped = std::fabs(delta) > maximumStep;
    if (-maximumStep > maximumStep) throw Base::ArgumentException("'min' cannot be greater than max.");
    return Wrap(current + std::clamp(delta, -maximumStep, maximumStep));
}

float AvatarDirection::Toward(float deltaX, float deltaY) {
    const float direction = std::atan2(deltaY, deltaX) * (4.0f / Pi) + 2.0f;
    return Wrap(direction);
}

std::int16_t AvatarDirection::ToObjectDirection(float direction) {
    if (!Base::IsFinite(direction)) return 0;
    const int value = World::LotSupport::ToInt32(std::floor(direction + 0.5f));
    return static_cast<std::int16_t>((value % 8 + 8) % 8);
}

float AvatarDirection::Wrap(float direction) { return direction - std::floor(direction / 8.0f) * 8.0f; }

float AvatarDirection::ShortestDelta(float from, float to) {
    float delta = to - from;
    while (delta >= 4.0f) delta -= 8.0f;
    while (delta < -4.0f) delta += 8.0f;
    return delta;
}

}  // namespace SimsEngine::Character
