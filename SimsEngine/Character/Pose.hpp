#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Numerics.hpp"
#include "SimsEngine/Formats/AnimationCurves.hpp"
#include "SimsEngine/Formats/CharacterData.hpp"

namespace SimsEngine::Character {

struct BonePose {
    std::string Name;
    std::string Parent;
    bool Animated = false;
    Base::Vector3 LocalTranslation;
    Base::Quaternion LocalRotation;
    Base::Vector3 WorldTranslation;
    Base::Quaternion WorldRotation;
    friend bool operator==(const BonePose&, const BonePose&) = default;
};

// IReadOnlyList<BonePose>: shared, since the bind pose is cached and a destination array is handed back.
using PoseList = std::shared_ptr<const std::vector<BonePose>>;
// BonePose[]? destination: filled and returned when its size is the bone count.
using PoseBuffer = std::shared_ptr<std::vector<BonePose>>;

struct LocomotionFadeResult {
    float TargetWeight = 0;
    int DurationMilliseconds = 0;
    friend bool operator==(const LocomotionFadeResult&, const LocomotionFadeResult&) = default;
};

struct LocomotionStrideResult {
    float MarkerOneStride = 0;
    float MarkerTwoStride = 0;
};

class Pose {
public:
    static float AdvanceHeadAdjustment(float current, float baselineDirection, float targetDirection, bool seeking);
    static float AdvanceHeadAdjustment(float current, float baselineDirection, float targetDirection, bool seeking,
                                       bool& hitLimit);
    static float HeadDirection(Base::Vector2 origin, Base::Vector2 point, float previous);
    static PoseList ApplyHeadAdjustment(const Formats::Skeleton& skeleton, const PoseList& pose, float adjustment,
                                        const PoseBuffer& destination = nullptr);
    static float LocomotionStrideAtPhase(float phase, float markerOnePhase, float markerTwoPhase, float markerOneStride,
                                         float markerTwoStride);
    static Base::Vector3 RegistrationTranslation(const BonePose& bone, const std::optional<std::string>& suffix);
    static Base::Quaternion BoneMatrixRotation(Base::Quaternion storedWorldRotation);
    static float FramesToNextLocomotionMarker(float phase, float markerOnePhase, float markerTwoPhase, int frameCount);
    static std::optional<LocomotionFadeResult> LocomotionFade(float distance, float stride, float phase,
                                                              float markerOnePhase, float markerTwoPhase,
                                                              float skillDurationMilliseconds, float walkingScale);
    static LocomotionStrideResult LocomotionStrides(const Formats::Skeleton& skeleton,
                                                    const Formats::Animation& animation,
                                                    const Formats::AnimationCurves& curves, float markerOneFrame,
                                                    const std::string& markerOneBone, float markerTwoFrame,
                                                    const std::string& markerTwoBone);
    static PoseList BindPose(const Formats::Skeleton& skeleton);
    static std::shared_ptr<const Base::Dictionary<std::string, int>> BoneIndices(const Formats::Skeleton& skeleton);
    static PoseList Sample(const Formats::Skeleton& skeleton, const Formats::Animation& animation,
                           const Formats::AnimationCurves& curves, double frame, const PoseList& basePose = nullptr,
                           float practiceWeight = 1.0f, bool loop = false, bool interpolateFrame = true,
                           bool allowUnblendedOverride = true, const PoseBuffer& destination = nullptr);
};

}  // namespace SimsEngine::Character
