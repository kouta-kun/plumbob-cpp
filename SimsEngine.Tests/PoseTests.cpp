#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Character/AvatarDirection.hpp"
#include "SimsEngine/Character/Pose.hpp"

using namespace SimsEngine::Character;
using namespace SimsEngine::Formats;
using Base::Quaternion;
using Base::Vector3;

namespace {
constexpr float Pi = std::numbers::pi_v<float>;
constexpr float Half = 0.70710678f;
const Quaternion QuarterTurnZ{0, 0, Half, Half};
const Quaternion Identity{0, 0, 0, 1};

// Assert.Equal(expected, actual, precision: 5)
bool Near5(float expected, float actual) {
    const auto round = [](double value) { return std::nearbyint(value * 1e5) / 1e5; };
    return round(expected) == round(actual);
}

Bone MakeBone(const std::string& name, const std::string& parent, Vector3 translation, Quaternion rotation = Identity) {
    return Bone{name, parent, {}, translation, rotation, {0, 0, name == "ROOT" ? 0 : 1}, {0, 0}};
}

Skeleton WithBones(std::vector<Bone> bones) { return Skeleton{"dog", std::move(bones)}; }

Skeleton Dog() {
    return WithBones({MakeBone("ROOT", "NULL", {1, 0, 0}), MakeBone("PELVIS", "ROOT", {0, 2, 0}),
                      MakeBone("HEAD", "PELVIS", {0, 0, 3})});
}

Motion MakeMotion(const std::string& name, int frames, int translationBase = 0, int rotationBase = 0) {
    return Motion{name, frames, 0.0f, {0, 0, translationBase, rotationBase}, {}, {}};
}

Animation MakeAnimation(int translationCount, int rotationCount, std::vector<Motion> motions = {}) {
    return Animation{"walk", "xskill-walk", {0.0f, 0.0f}, 0, translationCount, rotationCount, std::move(motions)};
}

void AssertVector(Vector3 expected, Vector3 actual) {
    const float x = expected.X - actual.X, y = expected.Y - actual.Y, z = expected.Z - actual.Z;
    CHECK(std::sqrt(x * x + y * y + z * z) < 1e-5f);
}

float PlainDot(Quaternion a, Quaternion b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z + a.W * b.W; }

void AssertRotation(Quaternion expected, Quaternion actual) {
    const float dot = std::fabs(PlainDot(expected, actual)) /
                      (std::sqrt(PlainDot(expected, expected)) * std::sqrt(PlainDot(actual, actual)));
    CHECK(dot > 1 - 1e-5f);
}

BonePose Named(const PoseList& poses, const std::string& name) {
    const auto matches = [&](const BonePose& pose) { return pose.Name == name; };
    REQUIRE(std::count_if(poses->begin(), poses->end(), matches) == 1);
    return *std::find_if(poses->begin(), poses->end(), matches);
}
}  // namespace

TEST_SUITE("PoseTests") {
    TEST_CASE("HeadAdjustmentFollowsSourceWrapStepClampAndDecay") {
        struct Row { float current, baseline, target; bool seeking; float expected; };
        for (const auto& r : {Row{0.f, 0.1f, 0.f, true, 0.1f}, Row{0.f, 0.f, 7.9f, true, 0.1f},
                              Row{0.f, 7.9f, 0.f, true, -0.1f}, Row{1.45f, 0.2f, 0.f, true, 1.5f},
                              Row{-1.45f, 0.f, 0.2f, true, -1.5f}, Row{1.f, 0.f, 0.f, false, 0.8f}})
            CHECK(Near5(r.expected, Pose::AdvanceHeadAdjustment(r.current, r.baseline, r.target, r.seeking)));
    }

    TEST_CASE("HeadDirectionUsesSourceEightWayAngle") {
        const float rows[][3] = {{-1, 0, 0}, {0, 1, 2}, {1, 0, 4}, {0, -1, 6}};
        for (const auto& r : rows) CHECK(Near5(r[2], Pose::HeadDirection({0, 0}, {r[0], r[1]}, 1.25f)));
    }

    TEST_CASE("HeadDirectionRetainsStoredValueForCoincidentPoints") {
        CHECK(Pose::HeadDirection({1, 1}, {1, 1}, 3.25f) == 3.25f);
    }

    TEST_CASE("HeadAdjustmentRotatesSkeletonBoneId31AndClampsSourceEuler") {
        for (const auto& [adjustment, expectedAngle] : {std::pair{1.f, 0.3926991f}, std::pair{2.f, 0.6f}}) {
            Skeleton skeleton{"head-adjust-test", {}};
            for (int index = 0; index < 32; index++)
                skeleton.Bones.push_back(Bone{"bone-" + std::to_string(index), "", {}, {}, {0, 0, 0, -1}, {}, {}});
            const auto pose = Pose::Sample(skeleton, Animation{"bind", "", {}, 0, 0, 0, {}}, AnimationCurves{}, 0);

            const auto adjusted = Pose::ApplyHeadAdjustment(skeleton, pose, adjustment);

            CHECK((*adjusted)[31].LocalRotation ==
                  Quaternion{-std::sin(expectedAngle), 0, 0, -std::cos(expectedAngle)});
            CHECK((*adjusted)[30].LocalRotation == (*pose)[30].LocalRotation);
            CHECK((*adjusted)[31].LocalTranslation == (*pose)[31].LocalTranslation);
        }
    }

    TEST_CASE("SavedDirectionIndexTurnsTheAvatarThroughAllEightFacings") {
        const float expected[] = {0.f,        0.7853982f, 1.5707963f, 2.3561945f,
                                  3.1415927f, 3.9269908f, 4.7123890f, 5.4977870f};
        for (std::int16_t direction = 0; direction < 8; direction++)
            CHECK(Near5(expected[direction], AvatarDirection::Angle(direction)));
    }

    TEST_CASE("SavedDirectionWrapsLikeThePersonDirectionValue") {
        CHECK(Near5(5.4977870f, AvatarDirection::Angle(std::int16_t{-1})));
        CHECK(Near5(0.f, AvatarDirection::Angle(std::int16_t{8})));
    }

    TEST_CASE("AnimatorDirectionKeepsFractionalRootFacing") {
        CHECK(Near5(5.25f * (Pi / 4), AvatarDirection::Angle(5.25f)));
        CHECK(Near5(0.25f * (Pi / 4), AvatarDirection::Angle(-7.75f)));
    }

    TEST_CASE("AttachedAnimatorInheritsParentsFractionalRootHeading") {
        const float parentRoot = AvatarDirection::RootDirection(1.25f, 6, 0.5f);
        CHECK(parentRoot == 1.75f);
        CHECK(AvatarDirection::RootDirection(4.5f, 3, -0.25f, parentRoot) == parentRoot);
        CHECK(AvatarDirection::RootDirection(std::nullopt, 3, 0.25f) == 3.25f);
    }

    TEST_CASE("RegistrationSuffixUsesTheAuthoredVitaBoyBoneOffset") {
        struct Row { const char* suffix; float x, y, z; };
        for (const auto& r : {Row{"Palm", 1.5f, 2, 3}, Row{"Top", 1.8f, 2, 3}, Row{"HeadFake", 1.8f, 2, 103},
                              Row{"Shoulder", 1, 2, 4}, Row{"unknown", 1, 2, 3}}) {
            const BonePose bone{"HEAD", "PELVIS", false, {}, Identity, {1, 2, 3}, Identity};
            AssertVector({r.x, r.y, r.z}, Pose::RegistrationTranslation(bone, r.suffix));
        }
    }

    TEST_CASE("RegistrationSuffixTranslationFollowsThePosedBoneRotation") {
        const BonePose bone{"HEAD", "PELVIS", false, {}, Identity, {1, 2, 3}, QuarterTurnZ};
        AssertVector({1, 2.8f, 3}, Pose::RegistrationTranslation(bone, "Top"));
    }

    TEST_CASE("BoneMatrixUsesMacVertexPipelineMatrixOrder") {
        const Quaternion storedWorldRotation{0, 0, Half, -Half};
        // Vector3.Transform(UnitX, rotation), seen through the "Palm" offset of half a unit along X.
        const BonePose bone{"HEAD", "", false, {}, Identity, {}, Pose::BoneMatrixRotation(storedWorldRotation)};
        const auto moved = Pose::RegistrationTranslation(bone, "Palm");
        AssertVector({0, -1, 0}, {moved.X * 2, moved.Y * 2, moved.Z * 2});
    }

    TEST_CASE("RouteVectorUsesTheEightAnimatorDirectionSectors") {
        const float rows[][3] = {{0, -1, 0}, {1, -1, 1}, {1, 0, 2}, {1, 1, 3},
                                 {0, 1, 4},  {-1, 1, 5}, {-1, 0, 6}, {-1, -1, 7}};
        for (const auto& r : rows) CHECK(Near5(r[2], AvatarDirection::Toward(r[0], r[1])));
    }

    TEST_CASE("AnimatorDirectionApproachesAlongTheWrappedShortestDelta") {
        CHECK(Near5(0.1f, AvatarDirection::Approach(7.9f, 0.1f, 0.2f)));
        CHECK(Near5(7.8f, AvatarDirection::Approach(0.f, 4.f, 0.2f)));
    }

    TEST_CASE("AnimatorDirectionReportsWhetherTheSourceTurnLimitClamped") {
        struct Row { float current, target, step; bool expected; };
        for (const auto& r : {Row{0.f, 0.1f, 0.2f, false}, Row{0.f, 0.3f, 0.2f, true}, Row{7.9f, 0.1f, 0.2f, false},
                              Row{7.7f, 0.1f, 0.2f, true}}) {
            bool clamped = false;
            AvatarDirection::Approach(r.current, r.target, r.step, clamped);
            CHECK(clamped == r.expected);
        }
    }

    TEST_CASE("UnanimatedBonesKeepTheBindPoseAndComposeWithTheirParents") {
        const auto animation = MakeAnimation(1, 1, {MakeMotion("ROOT", 1)});
        const AnimationCurves curves{{5, 0, 0}, {0, 0, Half, Half}};

        const auto poses = Pose::Sample(Dog(), animation, curves, 0);

        const auto root = Named(poses, "ROOT");
        CHECK(root.Animated);
        AssertVector({5, 0, 0}, root.LocalTranslation);
        AssertRotation(QuarterTurnZ, root.LocalRotation);
        AssertVector({5, 0, 0}, root.WorldTranslation);
        AssertRotation({0, 0, -Half, Half}, root.WorldRotation);

        const auto pelvis = Named(poses, "PELVIS");
        CHECK_FALSE(pelvis.Animated);
        AssertVector({0, 2, 0}, pelvis.LocalTranslation);
        AssertRotation(Identity, pelvis.LocalRotation);
        AssertVector({7, 0, 0}, pelvis.WorldTranslation);
        AssertRotation({0, 0, -Half, Half}, pelvis.WorldRotation);

        const auto head = Named(poses, "HEAD");
        CHECK_FALSE(head.Animated);
        AssertVector({7, 0, 3}, head.WorldTranslation);
        AssertRotation({0, 0, -Half, Half}, head.WorldRotation);
    }

    TEST_CASE("LocomotionStridesUseTheTwoSourceMarkerBoneZDifferences") {
        const auto skeleton = WithBones({MakeBone("MARKER_ONE", "NULL", {}), MakeBone("MARKER_TWO", "NULL", {})});
        const auto animation =
            MakeAnimation(4, 0, {MakeMotion("MARKER_ONE", 2, 0, -1), MakeMotion("MARKER_TWO", 2, 2, -1)});
        const AnimationCurves curves{{0, 0, 10, 0, 0, 20, 0, 0, 3, 0, 0, 7}, {}};

        const auto strides = Pose::LocomotionStrides(skeleton, animation, curves, 0, "MARKER_ONE", 1, "MARKER_TWO");

        CHECK(Near5((20.f - 3.f) * (16.f / 3.f), strides.MarkerOneStride));
        CHECK(Near5((7.f - 20.f) * (16.f / 3.f), strides.MarkerTwoStride));
    }

    TEST_CASE("LocomotionStrideSelectionUsesTheSourceMarkerInterval") {
        const float rows[][4] = {{0.1f, 0.6f, 0.2f, 170}, {0.2f, 0.6f, 0.2f, 174}, {0.59f, 0.6f, 0.2f, 174},
                                 {0.6f, 0.6f, 0.2f, 170}, {0.9f, 0.6f, 0.2f, 170}};
        for (const auto& r : rows) CHECK(Pose::LocomotionStrideAtPhase(r[0], r[1], r[2], 170, 174) == r[3]);
    }

    TEST_CASE("LocomotionPacingTargetsTheNextSourceMarkerAndWraps") {
        const float rows[][2] = {{0.1f, 1}, {0.2f, 4}, {0.6f, 6}, {0.9f, 3}};
        for (const auto& r : rows) CHECK(Near5(r[1], Pose::FramesToNextLocomotionMarker(r[0], 0.6f, 0.2f, 10)));
    }

    TEST_CASE("LocomotionFadeUsesSourceWeightAndMarkerDeadline") {
        struct Row { float phase, distance, stride, duration, scale, weight; int milliseconds; };
        for (const auto& r : {Row{0.5f, 50, 100, 1000, 2, 0.5f, 100}, Row{0.3f, 10, 100, 1000, 2, 0.2f, 104},
                              Row{0.1f, 100, 100, 2000, 1, 1, 200}}) {
            const auto fade = Pose::LocomotionFade(r.distance, r.stride, r.phase, 0.51f, 0.2f, r.duration, r.scale);
            CHECK(fade == LocomotionFadeResult{r.weight, r.milliseconds});
        }
    }

    TEST_CASE("LocomotionFadeDoesNotStartOutsideTheSelectedStride") {
        CHECK_FALSE(Pose::LocomotionFade(100.01f, 100, 0.4f, 0.6f, 0.2f, 1000, 1).has_value());
    }

    TEST_CASE("EachMotionReadsItsOwnTranslationAndRotationBase") {
        const AnimationCurves curves{{0, 0, 0, 1, 0, 0, 2, 0, 0, 3, 0, 0},
                                     {0, 0, 0, 1, 0, 0, Half, Half, 0, 0, 0, 1, 0, 0, 0, 1}};
        const auto animation = MakeAnimation(4, 4, {MakeMotion("PELVIS", 2, 2, 1)});

        const auto first = Named(Pose::Sample(Dog(), animation, curves, 0), "PELVIS");
        AssertVector({2, 0, 0}, first.LocalTranslation);
        AssertRotation(QuarterTurnZ, first.LocalRotation);

        const auto second = Named(Pose::Sample(Dog(), animation, curves, 1), "PELVIS");
        AssertVector({3, 0, 0}, second.LocalTranslation);
        AssertRotation(Identity, second.LocalRotation);
    }

    TEST_CASE("SecondaryAnimationLayersOverPrimaryPoseAndRecomputesWorldBones") {
        const auto skeleton = Dog();
        const auto primary = Pose::Sample(skeleton, MakeAnimation(1, 0, {Motion{"ROOT", 1, 0, {0, 0, 0, -1}, {}, {}}}),
                                          AnimationCurves{{5, 0, 0}, {}}, 0);
        const Animation carry{"carry", "carry", {0, 0}, 0, 0, 1, {Motion{"HEAD", 1, 0, {0, 0, -1, 0}, {}, {}}}};

        const auto layered = Pose::Sample(skeleton, carry, AnimationCurves{{}, {0, 0, Half, Half}}, 0, primary);

        AssertVector({5, 0, 0}, Named(layered, "ROOT").LocalTranslation);
        AssertRotation(QuarterTurnZ, Named(layered, "HEAD").LocalRotation);
        AssertVector({5, 2, 3}, Named(layered, "HEAD").WorldTranslation);
        AssertRotation({0, 0, -Half, Half}, Named(layered, "HEAD").WorldRotation);
    }

    TEST_CASE("PracticeWeightBlendsItsTracksIntoTheAlreadyAppliedPose") {
        const auto skeleton = Dog();
        const std::vector<Motion> motions = {Motion{"ROOT", 1, 0, {0, 0, 0, -1}, {}, {}},
                                             Motion{"PELVIS", 1, 0, {0, 0, 1, -1}, {}, {}}};
        const auto basis =
            Pose::Sample(skeleton, MakeAnimation(2, 0, motions), AnimationCurves{{5, 0, 0, 5, 0, 0}, {}}, 0);
        const auto overlay = MakeAnimation(2, 0, motions);

        const AnimationCurves curves{{9, 0, 0, 9, 0, 0}, {}};
        const auto halfPose = Pose::Sample(skeleton, overlay, curves, 0, basis, 0.5f);
        const auto zeroPose = Pose::Sample(skeleton, overlay, curves, 0, basis, 0.0f);

        AssertVector({7, 0, 0}, Named(halfPose, "PELVIS").LocalTranslation);
        AssertVector({9, 0, 0}, Named(halfPose, "ROOT").LocalTranslation);
        AssertVector({5, 0, 0}, Named(zeroPose, "PELVIS").LocalTranslation);
        AssertVector({5, 0, 0}, Named(zeroPose, "ROOT").LocalTranslation);
    }

    TEST_CASE("AMotionWithoutTranslationChannelKeepsTheBoneTranslation") {
        const auto animation = MakeAnimation(1, 1, {MakeMotion("PELVIS", 1, -1, 0)});
        const AnimationCurves curves{{9, 0, 0}, {0, 0, Half, Half}};

        const auto pelvis = Named(Pose::Sample(Dog(), animation, curves, 0), "PELVIS");
        AssertVector({0, 2, 0}, pelvis.LocalTranslation);
        AssertRotation(QuarterTurnZ, pelvis.LocalRotation);
    }

    TEST_CASE("FramesClampToTheFirstMotionsFrameCount") {
        const auto animation = MakeAnimation(2, 2, {MakeMotion("ROOT", 2)});
        const AnimationCurves curves{{0, 0, 0, 7, 0, 0}, {0, 0, 0, 1, 0, 0, 0, 1}};

        AssertVector({7, 0, 0}, Named(Pose::Sample(Dog(), animation, curves, 9), "ROOT").LocalTranslation);
        AssertVector({0, 0, 0}, Named(Pose::Sample(Dog(), animation, curves, -4), "ROOT").LocalTranslation);
    }

    TEST_CASE("FractionalFramesBlendTranslationLinearlyAndRotationAlongTheShortArc") {
        const auto animation = MakeAnimation(2, 2, {MakeMotion("ROOT", 2)});
        const AnimationCurves curves{{0, 0, 0, 2, 0, 0}, {0, 0, 0, 1, 0, 0, Half, Half}};

        const auto halfway = Named(Pose::Sample(Dog(), animation, curves, 0.5), "ROOT");
        AssertVector({1, 0, 0}, halfway.LocalTranslation);
        AssertRotation({0, 0, std::sin(Pi / 8), std::cos(Pi / 8)}, halfway.LocalRotation);

        AssertVector({2, 0, 0}, Named(Pose::Sample(Dog(), animation, curves, 1.5), "ROOT").LocalTranslation);
    }

    TEST_CASE("SuppressedFrameInterpolationUsesTheCurrentIntegerFrame") {
        const auto animation = MakeAnimation(2, 0, {MakeMotion("ROOT", 2, 0, -1)});
        const AnimationCurves curves{{4, 0, 0, 8, 0, 0}, {}};

        const auto pose = Named(Pose::Sample(Dog(), animation, curves, 0.5, nullptr, 1.0f, false, false), "ROOT");

        AssertVector({4, 0, 0}, pose.LocalTranslation);
    }

    TEST_CASE("LoopingPoseInterpolatesFromItsLastFrameBackToFrameZero") {
        const auto animation = MakeAnimation(2, 0, {MakeMotion("ROOT", 2, 0, -1)});
        const AnimationCurves curves{{4, 0, 0, 8, 0, 0}, {}};

        const auto seam = Named(Pose::Sample(Dog(), animation, curves, 1.5, nullptr, 1.0f, true), "ROOT");
        const auto exactEndpoint = Named(Pose::Sample(Dog(), animation, curves, 2, nullptr, 1.0f, true), "ROOT");

        AssertVector({6, 0, 0}, seam.LocalTranslation);
        AssertVector({8, 0, 0}, exactEndpoint.LocalTranslation);
    }

    TEST_CASE("TheShorterArcIsUsedWhenTheKeysAreOnOppositeHemispheres") {
        const auto animation = MakeAnimation(2, 2, {MakeMotion("ROOT", 2)});
        const AnimationCurves curves{{0, 0, 0, 0, 0, 0}, {0, 0, 0, 1, 0, 0, -Half, -Half}};

        const auto halfway = Named(Pose::Sample(Dog(), animation, curves, 0.5), "ROOT");
        AssertRotation({0, 0, std::sin(Pi / 8), std::cos(Pi / 8)}, halfway.LocalRotation);
    }

    TEST_CASE("QuaternionBlendPreservesResultsWithinTheSourceUnitMagnitudeTolerance") {
        constexpr float w = 1.000005f;
        const auto animation = MakeAnimation(0, 1, {MakeMotion("ROOT", 1, -1)});
        const AnimationCurves curves{{}, {0, 0, 0, w}};

        const auto rotation = Named(Pose::Sample(Dog(), animation, curves, 0), "ROOT").LocalRotation;

        CHECK(rotation.W == w);
    }

    TEST_CASE("QuaternionBlendUsesIdentityForAResultBelowTheSourceMagnitudeTolerance") {
        const auto animation = MakeAnimation(0, 2, {MakeMotion("ROOT", 2, -1)});
        const AnimationCurves curves{{}, {0, 0, 0, 0.000005f, 0, 0, 0, 0.000005f}};

        const auto rotation = Named(Pose::Sample(Dog(), animation, curves, 0.5), "ROOT").LocalRotation;

        CHECK(rotation == Identity);
    }

    TEST_CASE("MotionsNamingNoBoneAreIgnoredAndNamesMatchExactly") {
        const auto animation = MakeAnimation(1, 1, {MakeMotion("pelvis", 1)});
        const AnimationCurves curves{{9, 0, 0}, {0, 0, 0, 1}};

        const auto poses = Pose::Sample(Dog(), animation, curves, 0);

        for (const auto& pose : *poses) CHECK_FALSE(pose.Animated);
        AssertVector({0, 2, 0}, Named(poses, "PELVIS").LocalTranslation);
    }

    TEST_CASE("ParentsAfterChildrenComposeTheSameWorldTransform") {
        const auto animation = MakeAnimation(1, 1, {MakeMotion("ROOT", 1)});
        const AnimationCurves curves{{5, 0, 0}, {0, 0, Half, Half}};
        const auto inOrder = Pose::Sample(Dog(), animation, curves, 0);

        const auto reversed = WithBones({MakeBone("HEAD", "PELVIS", {0, 0, 3}), MakeBone("PELVIS", "ROOT", {0, 2, 0}),
                                         MakeBone("ROOT", "NULL", {1, 0, 0})});
        const auto poses = Pose::Sample(reversed, animation, curves, 0);

        for (const auto* name : {"ROOT", "PELVIS", "HEAD"}) {
            AssertVector(Named(inOrder, name).WorldTranslation, Named(poses, name).WorldTranslation);
            AssertRotation(Named(inOrder, name).WorldRotation, Named(poses, name).WorldRotation);
        }
    }

    TEST_CASE("ABoneWhoseParentIsMissingIsARoot") {
        const Skeleton skeleton{"dog", {MakeBone("LOOSE", "MISSING", {1, 2, 3})}};
        const auto animation = MakeAnimation(0, 0);

        const auto pose = Pose::Sample(skeleton, animation, AnimationCurves{}, 0);
        REQUIRE(pose->size() == 1);
        AssertVector({1, 2, 3}, (*pose)[0].WorldTranslation);
    }

    TEST_CASE("NoMotionsGivesTheBindPoseComposed") {
        const auto animation = MakeAnimation(0, 0);

        const auto poses = Pose::Sample(Dog(), animation, AnimationCurves{}, 3);

        for (const auto& pose : *poses) CHECK_FALSE(pose.Animated);
        AssertVector({1, 0, 0}, Named(poses, "ROOT").WorldTranslation);
        AssertVector({1, 2, 0}, Named(poses, "PELVIS").WorldTranslation);
        AssertVector({1, 2, 3}, Named(poses, "HEAD").WorldTranslation);
    }

    TEST_CASE("AMotionReadingPastTheCurveArrayIsAnError") {
        const auto animation = MakeAnimation(1, 2, {MakeMotion("ROOT", 2)});
        const AnimationCurves curves{{0, 0, 0}, {0, 0, 0, 1, 0, 0, 0, 1}};

        CHECK_THROWS_WITH_AS(Pose::Sample(Dog(), animation, curves, 1), doctest::Contains("translation frame 1"),
                             Base::InvalidDataException);
    }

    TEST_CASE("ParentCyclesAreAnError") {
        const Skeleton skeleton{"dog", {MakeBone("ROOT", "PELVIS", {}), MakeBone("PELVIS", "ROOT", {})}};

        CHECK_THROWS_AS(Pose::Sample(skeleton, MakeAnimation(0, 0), AnimationCurves{}, 0), Base::InvalidDataException);
    }
}
