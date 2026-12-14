#include "SimsEngine/Character/Pose.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <numbers>
#include <unordered_map>
#include <utility>

#include "Base/Exceptions.hpp"
#include "SimsEngine/World/LotSupport.hpp"

namespace SimsEngine::Character {

using Base::Quaternion;
using Base::Vector3;
using Formats::Animation;
using Formats::AnimationCurves;
using Formats::Bone;
using Formats::Motion;
using Formats::Skeleton;
using World::LotSupport::At;

namespace {

constexpr float Pi = std::numbers::pi_v<float>;

// System.Numerics, with .NET 9's operation order.
Vector3 Add(Vector3 a, Vector3 b) { return {a.X + b.X, a.Y + b.Y, a.Z + b.Z}; }
Vector3 Subtract(Vector3 a, Vector3 b) { return {a.X - b.X, a.Y - b.Y, a.Z - b.Z}; }
Vector3 Scale(Vector3 a, float t) { return {a.X * t, a.Y * t, a.Z * t}; }

// Quaternion.Multiply is vectorised in .NET 9; the terms are added in its order.
Quaternion Multiply(Quaternion a, Quaternion b) {
    return {b.X * a.W + b.W * a.X + b.Z * a.Y - b.Y * a.Z, b.Y * a.W - b.Z * a.X + b.W * a.Y + b.X * a.Z,
            b.Z * a.W + b.Y * a.X - b.X * a.Y + b.W * a.Z, b.W * a.W - b.X * a.X - b.Y * a.Y - b.Z * a.Z};
}

// Vector3.Transform in .NET 9: q * ((value, 1) * conjugate(q)).
Vector3 Transform(Vector3 value, Quaternion rotation) {
    const Quaternion conjugate{-rotation.X, -rotation.Y, -rotation.Z, rotation.W};
    const Quaternion result = Multiply(rotation, Multiply(Quaternion{value.X, value.Y, value.Z, 1.0f}, conjugate));
    return {result.X, result.Y, result.Z};
}

Quaternion CreateFromAxisAngle(Vector3 axis, float angle) {
    const float halfAngle = angle * 0.5f;
    const float s = std::sin(halfAngle);
    const float c = std::cos(halfAngle);
    return {axis.X * s, axis.Y * s, axis.Z * s, c};
}

constexpr Quaternion Identity{0, 0, 0, 1};

// Summed in pairs, as the vector dot product is.
float Dot(Quaternion a, Quaternion b) { return (a.X * b.X + a.Y * b.Y) + (a.Z * b.Z + a.W * b.W); }
float Length(Quaternion q) { return std::sqrt(Dot(q, q)); }
Quaternion Negate(Quaternion q) { return {-q.X, -q.Y, -q.Z, -q.W}; }
Quaternion Normalize(Quaternion q) {
    const float length = Length(q);
    return {q.X / length, q.Y / length, q.Z / length, q.W / length};
}

struct Local {
    Vector3 Translation;
    Quaternion Rotation;
    bool Animated = false;
};

struct BoneWorld {
    Vector3 Translation;
    Quaternion Rotation;
};

std::vector<Local>& LocalScratch(int count) {
    thread_local std::vector<Local> scratch;
    if (static_cast<int>(scratch.size()) < count) scratch.assign(std::max(count, 64), Local{});
    return scratch;
}

struct SkeletonLayout {
    Base::Dictionary<std::string, int> IndexByName;
    std::vector<int> ParentIndices;
    std::optional<std::vector<int>> EvalOrder;
    PoseList BindPose;
};

Quaternion FlipW(Quaternion value) { return {value.X, value.Y, value.Z, -value.W}; }

BoneWorld Compose(const BoneWorld& parent, const Local& child) {
    const Vector3 translation = Add(parent.Translation, Transform(child.Translation, parent.Rotation));
    const Quaternion rotation = FlipW(Multiply(child.Rotation, FlipW(parent.Rotation)));
    return {translation, rotation};
}

PoseList RecomposeOrdered(const std::vector<Bone>& bones, const std::vector<int>& parents,
                          const std::vector<int>& evalOrder, const std::vector<Local>& local,
                          const PoseBuffer& destination = nullptr) {
    const int count = static_cast<int>(bones.size());
    thread_local std::vector<BoneWorld> worlds;
    if (static_cast<int>(worlds.size()) < count) worlds.assign(std::max(count, 64), BoneWorld{});
    const PoseBuffer result = destination && static_cast<int>(destination->size()) == count
                                  ? destination
                                  : std::make_shared<std::vector<BonePose>>(count);
    for (const int boneIndex : evalOrder) {
        const int parentIndex = parents[boneIndex];
        const BoneWorld parentWorld = parentIndex < 0 ? BoneWorld{Vector3{}, Identity} : worlds[parentIndex];
        const BoneWorld world = Compose(parentWorld, local[boneIndex]);
        worlds[boneIndex] = world;
        const Bone& bone = bones[boneIndex];
        const Local& loc = local[boneIndex];
        (*result)[boneIndex] = BonePose{bone.Name,     bone.Parent,       loc.Animated,  loc.Translation,
                                        loc.Rotation,  world.Translation, world.Rotation};
    }
    return result;
}

std::shared_ptr<const SkeletonLayout> BuildLayout(const Skeleton& skeleton) {
    const auto& bones = skeleton.Bones;
    const int count = static_cast<int>(bones.size());
    auto layout = std::make_shared<SkeletonLayout>();
    auto& index = layout->IndexByName;
    for (int bone = 0; bone < count; bone++) index.TryAdd(bones[bone].Name, bone);

    auto& parents = layout->ParentIndices;
    parents.resize(count);
    for (int bone = 0; bone < count; bone++) parents[bone] = index.GetValueOrDefault(bones[bone].Parent, -1);

    std::vector<std::uint8_t> state(count);
    std::vector<int> order(count);
    int orderCount = 0;
    bool hasCycle = false;
    const auto visit = [&](const auto& self, int bone) -> void {
        if (state[bone] == 2) return;
        if (state[bone] == 1) {
            hasCycle = true;
            return;
        }
        state[bone] = 1;
        const int parent = parents[bone];
        if (parent >= 0) self(self, parent);
        if (hasCycle) return;
        state[bone] = 2;
        order[orderCount++] = bone;
    };
    for (int bone = 0; bone < count && !hasCycle; bone++) visit(visit, bone);

    if (hasCycle) return layout;

    std::vector<Local> bindLocal(count);
    for (int bone = 0; bone < count; bone++) bindLocal[bone] = {bones[bone].Translation, bones[bone].Rotation, false};
    layout->BindPose = RecomposeOrdered(bones, parents, order, bindLocal);
    layout->EvalOrder = std::move(order);
    return layout;
}

// The C# keys a ConditionalWeakTable on the skeleton. Skeleton has no slot here, so layouts are kept by address
// with a copy of what they were built from, which is compared on each hit.
struct CachedLayout {
    std::vector<std::pair<std::string, std::string>> Names;
    std::vector<std::uint32_t> Transforms;
    std::shared_ptr<const SkeletonLayout> Layout;
};

std::vector<std::uint32_t> TransformBits(const Bone& bone) {
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    return {bits(bone.Translation.X), bits(bone.Translation.Y), bits(bone.Translation.Z), bits(bone.Rotation.X),
            bits(bone.Rotation.Y),    bits(bone.Rotation.Z),    bits(bone.Rotation.W)};
}

bool Matches(const CachedLayout& cached, const Skeleton& skeleton) {
    if (cached.Names.size() != skeleton.Bones.size()) return false;
    for (std::size_t i = 0; i < skeleton.Bones.size(); i++) {
        const auto& bone = skeleton.Bones[i];
        if (cached.Names[i].first != bone.Name || cached.Names[i].second != bone.Parent) return false;
        const auto bits = TransformBits(bone);
        if (!std::equal(bits.begin(), bits.end(), cached.Transforms.begin() + static_cast<std::ptrdiff_t>(i * bits.size())))
            return false;
    }
    return true;
}

std::shared_ptr<const SkeletonLayout> GetLayout(const Skeleton& skeleton) {
    static std::mutex mutex;
    static std::unordered_map<const Skeleton*, CachedLayout> layouts;
    const std::lock_guard lock(mutex);
    auto& cached = layouts[&skeleton];
    if (cached.Layout && Matches(cached, skeleton)) return cached.Layout;
    auto layout = BuildLayout(skeleton);
    cached = {};
    for (const auto& bone : skeleton.Bones) {
        cached.Names.emplace_back(bone.Name, bone.Parent);
        const auto bits = TransformBits(bone);
        cached.Transforms.insert(cached.Transforms.end(), bits.begin(), bits.end());
    }
    cached.Layout = layout;
    return layout;
}

BoneWorld ComposeBone(int bone, const std::vector<int>& parents, const std::vector<Local>& local,
                   std::vector<std::optional<BoneWorld>>& worlds, std::vector<std::uint8_t>& inProgress) {
    if (worlds[bone]) return *worlds[bone];
    if (inProgress[bone]) throw Base::InvalidDataException("bone " + std::to_string(bone) + " is its own ancestor");
    inProgress[bone] = 1;
    const BoneWorld parent = parents[bone] < 0 ? BoneWorld{Vector3{}, Identity}
                                            : ComposeBone(parents[bone], parents, local, worlds, inProgress);
    const BoneWorld result = Compose(parent, local[bone]);
    inProgress[bone] = 0;
    worlds[bone] = result;
    return result;
}

PoseList Recompose(const Skeleton& skeleton, const SkeletonLayout& layout, const std::vector<Local>& local,
                   const PoseBuffer& destination = nullptr) {
    if (layout.EvalOrder)
        return RecomposeOrdered(skeleton.Bones, layout.ParentIndices, *layout.EvalOrder, local, destination);

    const auto& bones = skeleton.Bones;
    const auto& parents = layout.ParentIndices;
    const int count = static_cast<int>(bones.size());
    std::vector<std::optional<BoneWorld>> worlds(count);
    std::vector<std::uint8_t> inProgress(count);
    for (int bone = 0; bone < count; bone++) ComposeBone(bone, parents, local, worlds, inProgress);

    auto result = std::make_shared<std::vector<BonePose>>(count);
    for (int i = 0; i < count; i++) {
        const Bone& bone = bones[i];
        const BoneWorld world = *worlds[i];
        (*result)[i] = BonePose{bone.Name,        bone.Parent,       local[i].Animated, local[i].Translation,
                                local[i].Rotation, world.Translation, world.Rotation};
    }
    return result;
}

int Offset(int baseFrame, int frame, int channels, int values, const Motion& motion, const std::string& animation,
           const char* kind) {
    const std::int64_t index = std::int64_t{baseFrame} + frame;
    const std::int64_t offset = index * channels;
    if (index < 0 || offset + channels > values)
        throw Base::InvalidDataException(animation + "/" + motion.Name + ": " + kind + " frame " +
                                         std::to_string(index) + " is past the " + std::to_string(values / channels) +
                                         " frames of the curve");
    return static_cast<int>(offset);
}

Vector3 Translation(const AnimationCurves& curves, const Motion& motion, int frame, const std::string& animation) {
    const int offset = Offset(At(motion.Integers, 2), frame, 3, static_cast<int>(curves.Translations.size()), motion,
                              animation, "translation");
    return {curves.Translations[offset], curves.Translations[offset + 1], curves.Translations[offset + 2]};
}

Quaternion Rotation(const AnimationCurves& curves, const Motion& motion, int frame, const std::string& animation) {
    const int offset = Offset(At(motion.Integers, 3), frame, 4, static_cast<int>(curves.Rotations.size()), motion,
                              animation, "rotation");
    return {curves.Rotations[offset], curves.Rotations[offset + 1], curves.Rotations[offset + 2],
            curves.Rotations[offset + 3]};
}

Vector3 Lerp(Vector3 a, Vector3 b, float t) { return Add(a, Scale(Subtract(b, a), t)); }

Quaternion Blend(Quaternion a, Quaternion b, float t) {
    if (t == 0) return a;
    if (Dot(a, b) < 0) b = Negate(b);
    const Quaternion blended{a.X + (b.X - a.X) * t, a.Y + (b.Y - a.Y) * t, a.Z + (b.Z - a.Z) * t,
                             a.W + (b.W - a.W) * t};
    const float magnitude = Length(blended);
    if (std::fabs(magnitude - 1.0f) <= 1e-5f) return blended;
    return magnitude <= 1e-5f ? Identity : Normalize(blended);
}

const BonePose& Find(const std::vector<BonePose>& poses, const Base::Dictionary<std::string, int>& indices,
                     const std::string& name) {
    const int* index = indices.Find(name);
    if (!index)
        throw Base::InvalidDataException("Locomotion marker bone " + name + " is absent from the selected skeleton");
    return At(poses, *index);
}

}  // namespace

float Pose::AdvanceHeadAdjustment(float current, float baselineDirection, float targetDirection, bool seeking) {
    bool hitLimit = false;
    return AdvanceHeadAdjustment(current, baselineDirection, targetDirection, seeking, hitLimit);
}

float Pose::AdvanceHeadAdjustment(float current, float baselineDirection, float targetDirection, bool seeking,
                                  bool& hitLimit) {
    hitLimit = false;
    if (!seeking) return current * 0.8f;

    float delta = baselineDirection - targetDirection;
    while (delta < -4.0f) delta += 8.0f;
    while (delta >= 4.0f) delta -= 8.0f;
    delta = std::clamp(delta, -0.2f, 0.2f);
    const float next = current + delta;
    hitLimit = next < -1.5f || next > 1.5f;
    return std::clamp(next, -1.5f, 1.5f);
}

float Pose::HeadDirection(Base::Vector2 origin, Base::Vector2 point, float previous) {
    const float deltaX = point.X - origin.X;
    const float deltaZ = point.Y - origin.Y;
    if (deltaX * deltaX + deltaZ * deltaZ <= 0.0f) return previous;

    float direction = std::atan2(deltaZ, -deltaX) * (8.0f / (2.0f * Pi));
    direction = std::fmod(direction, 8.0f);
    if (direction < 0.0f) direction += 8.0f;
    return direction;
}

PoseList Pose::ApplyHeadAdjustment(const Skeleton& skeleton, const PoseList& pose, float adjustment,
                                   const PoseBuffer& destination) {
    if (!pose) throw Base::ArgumentNullException("pose");
    const int poseCount = static_cast<int>(pose->size());
    if (pose->size() != skeleton.Bones.size())
        throw Base::InvalidDataException("The head-adjustment pose does not match the skeleton bone count");
    const auto layout = GetLayout(skeleton);
    int headBoneId = 0;
    if (const int* found = layout->IndexByName.Find("HEAD")) {
        headBoneId = *found;
    } else {
        headBoneId = 31;
        if (poseCount <= headBoneId) return pose;
    }

    const BonePose& head = (*pose)[headBoneId];
    const Quaternion sourceRotation = head.LocalRotation;
    const float sourceBaseAngle = std::atan2(
        2.0f * (sourceRotation.X * sourceRotation.W - sourceRotation.Y * sourceRotation.Z),
        1.0f - 2.0f * (sourceRotation.X * sourceRotation.X + sourceRotation.Z * sourceRotation.Z));
    const float sourceAngle = adjustment * (Pi / 4.0f);
    const float adjustedAngle = std::clamp(sourceAngle + sourceBaseAngle, -1.2f, 1.2f) - sourceBaseAngle;
    const Quaternion sourceEuler = CreateFromAxisAngle(Vector3{1, 0, 0}, adjustedAngle);
    const Quaternion adjustedRotation = Multiply(sourceEuler, sourceRotation);

    auto& local = LocalScratch(poseCount);
    for (int index = 0; index < poseCount; index++) {
        const BonePose& bone = (*pose)[index];
        local[index] = {bone.LocalTranslation, index == headBoneId ? adjustedRotation : bone.LocalRotation,
                        bone.Animated};
    }
    return Recompose(skeleton, *layout, local, destination);
}

float Pose::LocomotionStrideAtPhase(float phase, float markerOnePhase, float markerTwoPhase, float markerOneStride,
                                    float markerTwoStride) {
    return phase < markerTwoPhase || phase >= markerOnePhase ? markerOneStride : markerTwoStride;
}

Vector3 Pose::RegistrationTranslation(const BonePose& bone, const std::optional<std::string>& suffix) {
    Vector3 offset{};
    if (suffix == "Palm")
        offset = {0.5f, 0.0f, 0.0f};
    else if (suffix == "Top")
        offset = {0.8f, 0.0f, 0.0f};
    else if (suffix == "HeadFake")
        offset = {0.8f, 0.0f, 100.0f};
    else if (suffix == "Shoulder")
        offset = {0.0f, 0.0f, 1.0f};
    return Add(bone.WorldTranslation, Transform(offset, BoneMatrixRotation(bone.WorldRotation)));
}

Quaternion Pose::BoneMatrixRotation(Quaternion storedWorldRotation) { return storedWorldRotation; }

float Pose::FramesToNextLocomotionMarker(float phase, float markerOnePhase, float markerTwoPhase, int frameCount) {
    if (frameCount <= 0) throw Base::ArgumentOutOfRangeException("frameCount");
    const float target = phase < markerTwoPhase || phase >= markerOnePhase ? markerTwoPhase : markerOnePhase;
    float phaseDelta = target - phase;
    if (phaseDelta < 0.0f) phaseDelta += 1.0f;
    return phaseDelta * static_cast<float>(frameCount);
}

std::optional<LocomotionFadeResult> Pose::LocomotionFade(float distance, float stride, float phase,
                                                         float markerOnePhase, float markerTwoPhase,
                                                         float skillDurationMilliseconds, float walkingScale) {
    if (stride <= 0.0f || distance > stride || skillDurationMilliseconds <= 0.0f || walkingScale <= 0.0f)
        return std::nullopt;

    const float targetWeight = World::LotSupport::Max(distance / stride, 0.2f);
    const float markerDuration = FramesToNextLocomotionMarker(phase, markerOnePhase, markerTwoPhase, 1);
    const int duration = World::LotSupport::ToInt32(markerDuration * skillDurationMilliseconds / walkingScale);
    return LocomotionFadeResult{targetWeight, std::max(duration, 100)};
}

LocomotionStrideResult Pose::LocomotionStrides(const Skeleton& skeleton, const Animation& animation,
                                               const AnimationCurves& curves, float markerOneFrame,
                                               const std::string& markerOneBone, float markerTwoFrame,
                                               const std::string& markerTwoBone) {
    const auto atMarkerOne = Sample(skeleton, animation, curves, markerOneFrame);
    const auto atMarkerTwo = Sample(skeleton, animation, curves, markerTwoFrame);
    const auto boneIndices = BoneIndices(skeleton);
    const float markerOneAtMarkerTwoZ = Find(*atMarkerTwo, *boneIndices, markerOneBone).WorldTranslation.Z;
    const float markerTwoAtMarkerOneZ = Find(*atMarkerOne, *boneIndices, markerTwoBone).WorldTranslation.Z;
    const float markerTwoAtMarkerTwoZ = Find(*atMarkerTwo, *boneIndices, markerTwoBone).WorldTranslation.Z;
    constexpr float unitsPerSkillUnit = 16.0f / 3.0f;
    return {unitsPerSkillUnit * (markerOneAtMarkerTwoZ - markerTwoAtMarkerOneZ),
            unitsPerSkillUnit * (markerTwoAtMarkerTwoZ - markerOneAtMarkerTwoZ)};
}

PoseList Pose::BindPose(const Skeleton& skeleton) {
    const auto layout = GetLayout(skeleton);
    if (layout->BindPose) return layout->BindPose;
    const auto& bones = skeleton.Bones;
    std::vector<Local> local(bones.size());
    for (std::size_t i = 0; i < bones.size(); i++) local[i] = {bones[i].Translation, bones[i].Rotation, false};
    return Recompose(skeleton, *layout, local);
}

std::shared_ptr<const Base::Dictionary<std::string, int>> Pose::BoneIndices(const Skeleton& skeleton) {
    const auto layout = GetLayout(skeleton);
    return {layout, &layout->IndexByName};
}

PoseList Pose::Sample(const Skeleton& skeleton, const Animation& animation, const AnimationCurves& curves, double frame,
                      const PoseList& basePose, float practiceWeight, bool loop, bool interpolateFrame,
                      bool allowUnblendedOverride, const PoseBuffer& destination) {
    const auto& bones = skeleton.Bones;
    const int boneCount = static_cast<int>(bones.size());
    if (basePose && basePose->size() != bones.size())
        throw Base::InvalidDataException("The base pose does not match the skeleton bone count");
    const auto layout = GetLayout(skeleton);
    const int length = animation.Motions.empty() ? 0 : animation.Motions[0].FrameCount;
    if (!basePose && (length <= 0 || practiceWeight <= 0.0f) && layout->BindPose) return layout->BindPose;

    auto& local = LocalScratch(boneCount);
    if (!basePose) {
        for (int i = 0; i < boneCount; i++) local[i] = {bones[i].Translation, bones[i].Rotation, false};
    } else {
        for (int i = 0; i < boneCount; i++) {
            const BonePose& basis = (*basePose)[i];
            local[i] = {basis.LocalTranslation, basis.LocalRotation, basis.Animated};
        }
    }

    const auto& index = layout->IndexByName;
    if (length > 0 && practiceWeight > 0.0f) {
        const double phaseFrame = std::clamp(frame, 0.0, static_cast<double>(loop ? length : length - 1));
        const int frameFloor = World::LotSupport::ToInt32(std::floor(phaseFrame));
        const int first = std::min(frameFloor, length - 1);
        float fraction = !interpolateFrame || frameFloor >= length
                             ? 0.0f
                             : static_cast<float>(phaseFrame - frameFloor);
        const int second = fraction <= 0 ? first : first + 1 < length ? first + 1 : loop ? 0 : first;
        if (second == first) fraction = 0.0f;
        const float weight = second == first ? 0.0f : fraction;

        for (const Motion& motion : animation.Motions) {
            const int* found = index.Find(motion.Name);
            if (!found || motion.FrameCount <= 0) continue;
            const int bone = *found;
            const int motionLast = motion.FrameCount - 1;
            const int motionFirst = std::min(first, motionLast);
            const int motionSecond = weight <= 0.0f || second == first       ? motionFirst
                                     : second == 0 && loop && first == length - 1 ? 0
                                     : first + 1 <= motionLast               ? first + 1
                                                                             : motionFirst;
            const float motionWeight = motionSecond == motionFirst ? 0.0f : weight;
            const Local current = local[bone];
            const auto& boneIntegers = bones[bone].Integers;
            const bool canBlend = boneIntegers.size() <= 2 || boneIntegers[2] != 0;
            if (!canBlend && !allowUnblendedOverride) continue;
            Vector3 sampledTranslation = current.Translation;
            if (At(motion.Integers, 2) >= 0) {
                const Vector3 from = Translation(curves, motion, motionFirst, animation.Name);
                const Vector3 to = Translation(curves, motion, motionSecond, animation.Name);
                sampledTranslation = Lerp(from, to, motionWeight);
            }
            const Vector3 translation = At(motion.Integers, 2) >= 0
                                            ? (!canBlend || practiceWeight >= 1.0f
                                                   ? sampledTranslation
                                                   : Lerp(current.Translation, sampledTranslation, practiceWeight))
                                            : current.Translation;
            Quaternion sampledRotation = current.Rotation;
            if (At(motion.Integers, 3) >= 0) {
                const Quaternion from = Rotation(curves, motion, motionFirst, animation.Name);
                const Quaternion to = Rotation(curves, motion, motionSecond, animation.Name);
                sampledRotation = Blend(from, to, motionWeight);
            }
            const Quaternion rotation =
                At(motion.Integers, 3) >= 0
                    ? (!canBlend || practiceWeight >= 1.0f ? sampledRotation
                       : practiceWeight > 0.0001f          ? Blend(current.Rotation, sampledRotation, practiceWeight)
                                                           : current.Rotation)
                    : current.Rotation;
            local[bone] = {translation, rotation, true};
        }
    }

    return Recompose(skeleton, *layout, local, destination);
}

}  // namespace SimsEngine::Character
