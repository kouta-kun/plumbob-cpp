#include "Base/Format.hpp"
#include "Base/FloatClass.hpp"
#include "SimsEngine/Simulation/RouteExecutor.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <set>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Character/AvatarDirection.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/PersonInteractionStack.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"

namespace SimsEngine::Simulation {

namespace {

namespace LotSupport = World::LotSupport;
using Character::AvatarDirection;
using Formats::ObjdField;

constexpr float Pi = std::numbers::pi_v<float>;

// float.ToString() for the route costs: the shortest round-trip digits, without an exponent.
std::string CostText(float value) {
    std::array<char, 64> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::fixed);
    return std::string(buffer.data(), result.ptr);
}

}  // namespace

bool RouteExecutor::TryBeginRouteTurnRoot(SimulationWorld& world, XPerson* person) {
    if (person->AnimatorControlState != 3 || !person->NativeRoute || person->NativeRoute->MotionTargetX == INT_MIN ||
        person->NativeRoute->MotionTargetY == INT_MIN || !Base::IsFinite(person->AnimatorWalkingScale) ||
        person->AnimatorWalkingScale <= 0.0f)
        return false;
    RouteState route = *person->NativeRoute;

    float rootX = person->AnimatorRootX.value_or(route.MotionX);
    float rootY = person->AnimatorRootY.value_or(route.MotionY);
    if (!Base::IsFinite(rootX) || !Base::IsFinite(rootY)) return false;
    if (route.TransitionTargetX && route.TransitionTargetY) {
        const float transitionX = *route.TransitionTargetX;
        const float transitionY = *route.TransitionTargetY;
        person->AnimatorRootX = transitionX;
        person->AnimatorRootY = transitionY;
        route.MotionX = transitionX;
        route.MotionY = transitionY;
        person->NativeRoute = std::move(route);
        return false;
    }
    auto stepTargetX = static_cast<float>(route.MotionTargetX);
    auto stepTargetY = static_cast<float>(route.MotionTargetY);
    if (route.AnimatorFollowState == 1) {
        const RouteLookahead lookahead = ResolveRouteLookahead(world, person, route, rootX, rootY);
        if (lookahead.AdvancedCursor) {
            route = lookahead.Route;
            person->NativeRoute = route;
        }
        stepTargetX = lookahead.TargetX;
        stepTargetY = lookahead.TargetY;
    }
    const float dx = static_cast<float>(route.MotionTargetX) - rootX;
    const float dy = static_cast<float>(route.MotionTargetY) - rootY;
    const float distance = std::sqrt(dx * dx + dy * dy);
    const float aimDx = stepTargetX - rootX;
    const float aimDy = stepTargetY - rootY;
    const float aimDistance = std::sqrt(aimDx * aimDx + aimDy * aimDy);
    const bool specialBody = person->AnimatorBodyStringMode > 1;
    const float maximumDistance = specialBody ? 3.1f / 12.0f : 3.1f;
    const float snapDistance = specialBody ? 0.5f / 5.0f : 0.5f;

    const float currentDirection =
        person->AnimatorRootDirection.value_or(static_cast<float>((*person)[ObjectData::Direction]));
    float targetDirection = 0;
    if (aimDistance <= 0.000001f && route.MotionTargetIsDestination)
        targetDirection = HasExplicitArrivalHeading(route)
                              ? ArrivalHeading(route)
                              : static_cast<float>(QuantizeRootDirection(currentDirection));
    else
        targetDirection = AvatarDirection::Toward(aimDx, aimDy);
    float headingError = targetDirection - currentDirection;
    while (headingError >= 4.0f) headingError -= 8.0f;
    while (headingError < -4.0f) headingError += 8.0f;
    if (distance <= 0.000001f && std::fabs(headingError) <= 0.000001f) return false;
    const float angleThreshold = (specialBody ? 0.0625f : 0.25f) / person->AnimatorWalkingScale;
    if (std::fabs(headingError) >= angleThreshold ||
        (!route.LookTowardsHeading && route.AnimatorFollowState != 1 && distance >= maximumDistance))
        return TryBeginRouteBodyTurn(world, person, route, rootX, rootY, targetDirection, currentDirection,
                                     headingError);
    if (distance >= maximumDistance) return false;

    if (route.AnimatorFollowState == -1 && route.MotionTargetIsDestination && distance < snapDistance) {
        person->AnimatorRootX = static_cast<float>(route.MotionTargetX);
        person->AnimatorRootY = static_cast<float>(route.MotionTargetY);
        person->AnimatorRootDirection = targetDirection;
        (*person)[ObjectData::Direction] = AvatarDirection::ToObjectDirection(targetDirection);
        route.MotionX = static_cast<float>(route.MotionTargetX);
        route.MotionY = static_cast<float>(route.MotionTargetY);
        person->NativeRoute = std::move(route);
        return false;
    }

    const float facingAngle = AvatarDirection::LotFacingAngle(targetDirection);
    const float cosFacing = std::cos(facingAngle);
    const float sinFacing = std::sin(facingAngle);
    const float localDx = -dx * sinFacing + dy * cosFacing;
    const float localDz = dx * cosFacing + dy * sinFacing;
    const std::int16_t skill = StandingTurnAnimationForVector(localDx, localDz);
    const auto clip = ResolveWalkAnimation(world, person, skill);
    const auto samples = clip ? clip->StandardRootMotionSamples() : nullptr;
    if (!samples || samples->size() <= 1) return false;

    if (distance < snapDistance) {
        rootX = static_cast<float>(route.MotionTargetX);
        rootY = static_cast<float>(route.MotionTargetY);
        person->AnimatorRootX = rootX;
        person->AnimatorRootY = rootY;
    }

    const float practiceDirection = currentDirection + headingError;
    const StepOffset stepLocal = StandingAdjustLocalStepFtiles(*clip, person->AnimatorBodyScale);
    const float offsetLength =
        std::sqrt(stepLocal.LocalX * stepLocal.LocalX + stepLocal.LocalZ * stepLocal.LocalZ);
    const float practiceWeight = distance < 0.1f ? 0.5f
                                 : offsetLength <= 0.0001f || distance >= offsetLength
                                     ? 1.0f
                                     : std::clamp(distance / offsetLength, 0.5f, 1.0f);
    const RootPoint adjustedTarget = TurnRootTarget(
        static_cast<float>(route.MotionTargetX), static_cast<float>(route.MotionTargetY), facingAngle,
        stepLocal.LocalX * practiceWeight, stepLocal.LocalZ * practiceWeight);
    const float playbackScale = person->AnimatorWalkingScale;
    route.MotionAnimationIndex = skill;
    route.MotionDirection = QuantizeRootDirection(targetDirection);
    route.MotionFrame = 0.0f;
    route.MotionPracticeFrame = 0.0f;
    route.MotionPlaybackScale = playbackScale;
    route.MotionX = rootX;
    route.MotionY = rootY;
    route.TurnRootOriginX = rootX;
    route.TurnRootOriginY = rootY;
    route.TurnRootTargetX = adjustedTarget.X;
    route.TurnRootTargetY = adjustedTarget.Y;
    route.TurnRootSavedDirection = targetDirection;
    route.TurnRootPracticeScale = playbackScale;
    route.TurnRootStartDirection = currentDirection;
    route.TurnRootPracticeDirection = practiceDirection;
    person->NativeRoute = std::move(route);
    world.StopCurrentAnimation(person);
    person->AnimatorControlState = 5;
    ShowWalkSkill(world, person, clip, 0.0f, static_cast<int>(samples->size()));
    if (person->AnimationPlayback) person->AnimationPlayback->PracticeWeight = practiceWeight;
    return true;
}

bool RouteExecutor::TryBeginRouteBodyTurn(SimulationWorld& world, XPerson* person, const RouteState& original,
                                          float rootX, float rootY, float targetDirection, float currentDirection,
                                          float headingError) {
    const BodyTurnSkill turn = BodyTurnSkillForHeadingError(headingError);

    const auto clip = ResolveWalkAnimation(world, person, turn.Skill);
    const auto samples = clip ? clip->StandardRootMotionSamples() : nullptr;
    if (!samples || samples->size() <= 1) return false;
    const float practiceDirection = currentDirection + headingError - turn.Correction;
    const bool turnInPlace =
        original.LookTowardsHeading ||
        (original.AnimatorFollowState == 1 && original.MotionPath && original.MotionPath->size() > 1);
    const float turnTargetX = turnInPlace ? rootX : static_cast<float>(original.MotionTargetX);
    const float turnTargetY = turnInPlace ? rootY : static_cast<float>(original.MotionTargetY);
    RouteState route = original;
    route.MotionAnimationIndex = turn.Skill;
    route.MotionDirection = QuantizeRootDirection(targetDirection);
    route.MotionFrame = 0.0f;
    route.MotionPracticeFrame = 0.0f;
    route.MotionPlaybackScale = person->AnimatorWalkingScale;
    route.MotionX = rootX;
    route.MotionY = rootY;
    route.TurnRootOriginX = rootX;
    route.TurnRootOriginY = rootY;
    route.TurnRootTargetX = turnTargetX;
    route.TurnRootTargetY = turnTargetY;
    route.TurnRootSavedDirection = targetDirection;
    route.TurnRootPracticeScale = person->AnimatorWalkingScale;
    route.TurnRootStartDirection = currentDirection;
    route.TurnRootPracticeDirection = practiceDirection;
    person->NativeRoute = std::move(route);
    world.StopCurrentAnimation(person);
    person->AnimatorControlState = 4;
    ShowWalkSkill(world, person, clip, 0.0f, static_cast<int>(samples->size()));
    return true;
}

RouteExecutor::BodyTurnSkill RouteExecutor::BodyTurnSkillForHeadingError(float headingError) {
    if (headingError < -3.0f) return {5, -4.0f};
    if (headingError > 3.0f) return {4, 4.0f};
    if (headingError >= -0.5f && headingError <= 0.5f) return {10, 0.0f};
    if (headingError > 0.5f && headingError <= 1.5f) return {8, 1.0f};
    if (headingError > 1.5f && headingError <= 3.0f) return {6, 2.0f};
    if (headingError < -0.5f && headingError >= -1.5f) return {9, -1.0f};
    if (headingError < -1.5f && headingError >= -3.0f) return {7, -2.0f};
    return {10, 0.0f};
}

std::int16_t RouteExecutor::StandingTurnAnimationForVector(float deltaX, float deltaY) {
    int sector = LotSupport::ToInt32(std::floor(std::atan2(deltaY, deltaX) * (4.0f / Pi) + 0.5f));
    sector = (sector % 8 + 8) % 8;
    switch (sector) {
        case 0: return 15;
        case 1: return 13;
        case 2: return 11;
        case 3: return 12;
        case 4: return 14;
        case 5: return 16;
        case 6: return 18;
        default: return 17;
    }
}

void RouteExecutor::TickRouteTurnRootInterpolation(SimulationWorld& world, XPerson* person) {
    const int controlState = person->AnimatorControlState;
    if ((controlState != 4 && controlState != 5) || !person->NativeRoute) return;
    RouteState route = *person->NativeRoute;
    if ((controlState == 5 && (route.MotionAnimationIndex < 11 || route.MotionAnimationIndex > 18)) ||
        !route.TurnRootOriginX || !route.TurnRootOriginY || !route.TurnRootTargetX || !route.TurnRootTargetY)
        return;
    const float originX = *route.TurnRootOriginX;
    const float originY = *route.TurnRootOriginY;
    const float targetX = *route.TurnRootTargetX;
    const float targetY = *route.TurnRootTargetY;
    person->AnimatorGaitEntryState = 0;
    if (!person->AnimatorPoolTile) person->AnimatorPoolTransitionState = 0;
    const auto turnClip = ResolveWalkAnimation(world, person, route.MotionAnimationIndex);
    const auto samples = turnClip ? turnClip->StandardRootMotionSamples() : nullptr;
    const int sampleCount = samples ? static_cast<int>(samples->size()) : 0;
    if (sampleCount <= 0) return;
    const bool arrivalTurn = route.AnimatorFollowState == -1;
    if (arrivalTurn && !world.AvatarAnimationRootOnly && turnClip->DurationMilliseconds > 0.0f) {
        const float elapsedMils =
            person->AnimationPlayback && person->AnimationPlayback->LastPracticeApplyMils
                ? static_cast<float>(person->AnimatorMilliseconds - *person->AnimationPlayback->LastPracticeApplyMils)
                : AnimatorTickMilliseconds;
        const float turnScale = route.TurnRootPracticeScale.value_or(person->AnimatorWalkingScale);
        const float advanced = LotSupport::Min(
            static_cast<float>(sampleCount),
            route.MotionPracticeFrame +
                static_cast<float>(sampleCount) * elapsedMils * turnScale / turnClip->DurationMilliseconds);
        route.MotionFrame = advanced;
        route.MotionPracticeFrame = advanced;
        person->NativeRoute = route;
        ShowWalkSkill(world, person, turnClip, advanced, sampleCount);
    }
    const float phase = route.MotionPracticeFrame / static_cast<float>(sampleCount);
    if (phase >= 1.0f) {
        const float settledX = controlState == 5 && route.MotionTargetX != INT_MIN
                                   ? static_cast<float>(route.MotionTargetX)
                                   : targetX;
        const float settledY = controlState == 5 && route.MotionTargetY != INT_MIN
                                   ? static_cast<float>(route.MotionTargetY)
                                   : targetY;
        person->AnimatorRootX = settledX;
        person->AnimatorRootY = settledY;
        if (controlState == 5 && person->AnimationPlayback) person->AnimationPlayback->PracticeWeight = 0.0f;
        world.StopCurrentAnimation(person);
        if (controlState == 4) {
            person->LastAnimationPlayback = nullptr;
            person->AnimatorDiscontinuityPending = route.AnimatorFollowState == 1;
        }
        person->AnimatorControlState = 3;
        if (route.TurnRootSavedDirection) {
            const float savedDirection = *route.TurnRootSavedDirection;
            person->AnimatorRootDirection = savedDirection;
            (*person)[ObjectData::Direction] = QuantizeRootDirection(savedDirection);
        }
        const bool arrivedAtDestination =
            route.AnimatorFollowState == 1 && !route.EndFollowPending && route.MotionTargetIsDestination &&
            !route.TransitionTargetX && !person->AnimatorPoolTile &&
            std::fabs(settledX - static_cast<float>(route.MotionTargetX)) <= 0.0001f &&
            std::fabs(settledY - static_cast<float>(route.MotionTargetY)) <= 0.0001f;
        if (arrivedAtDestination && route.LookTowardsFollow) {
            person->AnimatorRootDirection = static_cast<float>(route.ArrivalFacing);
            (*person)[ObjectData::Direction] = QuantizeRootDirection(static_cast<float>(route.ArrivalFacing));
        }
        RouteState settled = route;
        settled.AnimatorFollowState = arrivedAtDestination ? -1 : route.AnimatorFollowState;
        settled.LocomotionFadeEndMils = arrivedAtDestination ? 0 : route.LocomotionFadeEndMils;
        settled.MotionX = settledX;
        settled.MotionY = settledY;
        settled.MotionAnimationIndex = -1;
        settled.MotionFrame = 0.0f;
        settled.MotionPracticeFrame = 0.0f;
        settled.TurnRootOriginX.reset();
        settled.TurnRootOriginY.reset();
        settled.TurnRootTargetX.reset();
        settled.TurnRootTargetY.reset();
        settled.TurnRootSavedDirection.reset();
        settled.TurnRootPracticeScale.reset();
        settled.TurnRootStartDirection.reset();
        settled.TurnRootPracticeDirection.reset();
        person->NativeRoute = std::move(settled);
        if (arrivedAtDestination) {
            person->AnimatorLocomotionFadeGate = 0;
            person->AnimatorPoolTransitionState = 0;
        } else if (route.AnimatorFollowState == 1) {
            world.ApplyAnimatorRouteEntryGate(person, false);
        }
        return;
    }
    const float rootX = originX + (targetX - originX) * phase;
    const float rootY = originY + (targetY - originY) * phase;
    person->AnimatorRootX = rootX;
    person->AnimatorRootY = rootY;
    if ((controlState == 4 || controlState == 5) && route.TurnRootStartDirection && route.TurnRootPracticeDirection) {
        const float startDirection = *route.TurnRootStartDirection;
        const float heading = startDirection + (*route.TurnRootPracticeDirection - startDirection) * phase;
        person->AnimatorRootDirection = heading;
        (*person)[ObjectData::Direction] = QuantizeRootDirection(heading);
    }
    route.MotionX = rootX;
    route.MotionY = rootY;
    person->NativeRoute = std::move(route);
}

RouteExecutor::RouteLookahead RouteExecutor::ResolveRouteLookahead(SimulationWorld& world, XPerson* person,
                                                                   const RouteState& original, float rootX,
                                                                   float rootY) {
    if (original.LookTowardsHeading || original.AnimatorFollowState == -1)
        return RouteLookahead{original, -1, static_cast<float>(original.MotionTargetX),
                              static_cast<float>(original.MotionTargetY), false, false};

    RouteState route = original;
    const RoutePath motionPath = route.MotionPath;
    const int pathCount = motionPath ? static_cast<int>(motionPath->size()) : 0;
    int activeTargetIndex = route.MotionTargetPathIndex;
    if (pathCount > 1 && (activeTargetIndex < 1 || activeTargetIndex >= pathCount)) {
        for (int index = 1; index < pathCount; index++) {
            const RouteWaypoint& point = (*motionPath)[static_cast<std::size_t>(index)];
            if (point.X != route.MotionTargetX || point.Y != route.MotionTargetY) continue;
            activeTargetIndex = index;
            break;
        }
    }
    int activeSegmentIndex =
        pathCount > 1 && activeTargetIndex >= 1 && activeTargetIndex < pathCount ? activeTargetIndex - 1 : -1;

    auto targetX = static_cast<float>(route.MotionTargetX);
    auto targetY = static_cast<float>(route.MotionTargetY);
    bool progressReachedSegmentEnd = false;
    bool advancedProgressCursor = false;
    if (motionPath && activeSegmentIndex >= 0) {
        const Path& progressPath = *motionPath;
        const auto at = [&](int index) -> const RouteWaypoint& {
            return progressPath[static_cast<std::size_t>(index)];
        };
        const auto strideSkill =
            ResolveWalkAnimation(world, person, (*person)[ObjectData::WalkStyle] == 1 ? 21 : 20);
        const float halfStride = (strideSkill ? strideSkill->StandardDistance : 0.0f) * (8.0f / 3.0f);
        ProgressTarget progressTarget =
            FindRouteProgressTarget(at(activeSegmentIndex), at(activeTargetIndex), rootX, rootY, halfStride);
        while (progressTarget.ReachedSegmentEnd && activeTargetIndex + 1 < pathCount) {
            activeTargetIndex++;
            activeSegmentIndex++;
            advancedProgressCursor = true;
            const RouteWaypoint& nextTarget = at(activeTargetIndex);
            route.MotionTargetPathIndex = activeTargetIndex;
            route.MotionTargetTileX = nextTarget.TileX;
            route.MotionTargetTileY = nextTarget.TileY;
            route.MotionTargetX = nextTarget.X;
            route.MotionTargetY = nextTarget.Y;
            route.MotionTargetIsDestination = nextTarget.IsDestination;
            progressTarget =
                FindRouteProgressTarget(at(activeSegmentIndex), at(activeTargetIndex), rootX, rootY, halfStride);
        }
        targetX = progressTarget.X;
        targetY = progressTarget.Y;
        progressReachedSegmentEnd = progressTarget.ReachedSegmentEnd;
    }

    return RouteLookahead{std::move(route), activeSegmentIndex, targetX, targetY, progressReachedSegmentEnd,
                          advancedProgressCursor};
}

void RouteExecutor::TickRouteRootMovement(SimulationWorld& world, XPerson* person, TreeStack* stack) {
    if (person->AnimatorControlState != 3 && person->AnimatorControlState != 9 && person->AnimatorControlState != 10)
        return;
    if (!person->NativeRoute || person->NativeRoute->MotionTargetX == INT_MIN ||
        person->NativeRoute->MotionTargetY == INT_MIN)
        return;
    RouteState route = *person->NativeRoute;
    if (route.TransitionTargetX || route.AnimatorFollowState == -1 || route.AnimatorFollowState == 2) return;
    const float rootX = person->AnimatorRootX.value_or(route.MotionX);
    const float rootY = person->AnimatorRootY.value_or(route.MotionY);
    if (!Base::IsFinite(rootX) || !Base::IsFinite(rootY)) return;
    const auto clip = ResolveWalkAnimation(world, person, route.MotionAnimationIndex);
    if (!clip || clip->DurationMilliseconds <= 0.0f || person->AnimatorWalkingScale <= 0.0f) return;

    const RoutePath motionPath = route.MotionPath;
    const int pathCount = motionPath ? static_cast<int>(motionPath->size()) : 0;
    const RouteLookahead lookahead = ResolveRouteLookahead(world, person, route, rootX, rootY);
    route = lookahead.Route;
    const int activeSegmentIndex = lookahead.ActiveSegmentIndex;
    const int activeTargetIndex = activeSegmentIndex + 1;
    const float targetX = lookahead.TargetX;
    const float targetY = lookahead.TargetY;
    const bool advancedProgressCursor = lookahead.AdvancedCursor;

    const float step = RouteStepDistance(clip->StandardDistance, clip->DurationMilliseconds,
                                         person->AnimatorWalkingScale, AnimatorTickMilliseconds);
    float stepX = 0;
    float stepY = 0;
    bool arrival = false;
    if (person->AnimatorPoolTile && IsRoutePreferenceArrival(person, route, rootX, rootY)) {
        person->AnimatorRouteTransitionState = 1;
        if (person->AnimatorPoolTransitionState == 0) {
            person->AnimatorControlState = 3;
            route.AnimatorFollowState = -1;
            route.TransitionTargetX = rootX;
            route.TransitionTargetY = rootY;
            route.MotionX = rootX;
            route.MotionY = rootY;
            person->NativeRoute = std::move(route);
            return;
        }
        world.StartPoolSwimExitPractice(person);
        const float exitDirection = ArrivalHeading(route);
        route.PoolSwimExitPending = true;
        route.PoolSwimExitRootX = static_cast<float>(route.MotionTargetX);
        route.PoolSwimExitRootY = static_cast<float>(route.MotionTargetY);
        route.PoolSwimExitDirection = exitDirection;
        route.TransitionTargetX = static_cast<float>(route.MotionTargetX);
        route.TransitionTargetY = static_cast<float>(route.MotionTargetY);
        person->NativeRoute = std::move(route);
        return;
    }
    if (IsRoutePreferenceArrival(person, route, rootX, rootY)) {
        person->AnimatorRouteTransitionState = 1;
        person->AnimatorLocomotionFadeGate = 1;
        person->AnimatorControlState = 3;
        route.AnimatorFollowState = -1;
        route.TransitionTargetX = rootX;
        route.TransitionTargetY = rootY;
        route.MotionX = rootX;
        route.MotionY = rootY;
        if (!person->AnimationPlayback) {
            person->NativeRoute = std::move(route);
            return;
        }
        person->AnimatorPoolTransitionState = 1;
        const float storedX = person->AnimatorProjectedRootStepX;
        const float storedY = person->AnimatorProjectedRootStepY;
        const float storedLength = std::sqrt(storedX * storedX + storedY * storedY);
        stepX = storedLength > 1e-6f ? storedX * step / storedLength : 0.0f;
        stepY = storedLength > 1e-6f ? storedY * step / storedLength : 0.0f;
        arrival = true;
    } else {
        const float deltaX = targetX - rootX;
        const float deltaY = targetY - rootY;
        if (std::fabs(deltaX * deltaX + deltaY * deltaY) <= 1e-6f) {
            person->NativeRoute = std::move(route);
            return;
        }
        const float distance = std::sqrt(deltaX * deltaX + deltaY * deltaY);
        const bool finalDestinationSegment =
            route.MotionTargetIsDestination && (!motionPath || activeTargetIndex >= pathCount - 1);
        const float effectiveStep = finalDestinationSegment ? LotSupport::Min(step, distance) : step;
        stepX = distance > 0.0f ? deltaX * effectiveStep / distance : 0.0f;
        stepY = distance > 0.0f ? deltaY * effectiveStep / distance : 0.0f;
    }
    person->AnimatorProjectedRootStepX = stepX;
    person->AnimatorProjectedRootStepY = stepY;
    const float nextRootX = rootX + stepX;
    const float nextRootY = rootY + stepY;
    const int tileX = TickRootIntegerCoordinate(nextRootX);
    const int tileY = TickRootIntegerCoordinate(nextRootY);
    const auto nearest =
        motionPath && activeSegmentIndex >= 0
            ? FindNearestRouteSegment(*motionPath, tileX, tileY, activeSegmentIndex, activeSegmentIndex)
            : std::nullopt;
    const ObjectPosition nextPosition = nearest
                                            ? ObjectPosition{nearest->X, nearest->Y, person->Position.Height}
                                            : ObjectPosition{tileX, tileY, person->Position.Height};
    ObjectPosition canPlacePosition = nextPosition;
    if (canPlacePosition.Height == 0) canPlacePosition.Height = 1;
    XObject* anchor = route.AnchorObjectId != 0 ? world.ObjectById(route.AnchorObjectId) : nullptr;
    const bool isSnapTile = route.Slot->SnapTargetSlot >= 0 && anchor != nullptr &&
                            (canPlacePosition.X >> 4 == route.Destination.X >> 4 &&
                             canPlacePosition.Y >> 4 == route.Destination.Y >> 4);
    const bool stepAccepted = isSnapTile
                                  ? CanPlaceArrival(world, person, anchor, *route.Slot, canPlacePosition, stack)
                                  : world.CanPlaceObject(person, canPlacePosition, stack);
    if (!stepAccepted) {
        route.AnimatorFollowState = 3;
        route.FollowPlacementRejected = true;
        route.MotionX = rootX;
        route.MotionY = rootY;
        person->NativeRoute = std::move(route);
        return;
    }

    world.PlaceObject(person, nextPosition, stack);
    world.RefreshPersonRoomStateAfterMovement(person);
    person->AnimatorRootX = nextRootX;
    person->AnimatorRootY = nextRootY;
    RouteState nextRoute = route;
    nextRoute.MotionX = nextRootX;
    nextRoute.MotionY = nextRootY;
    if (arrival) {
        person->NativeRoute = std::move(nextRoute);
        return;
    }
    if (!advancedProgressCursor && motionPath && nearest && nearest->SegmentIndex >= 0 && activeTargetIndex >= 1 &&
        activeTargetIndex < pathCount) {
        const RouteWaypoint& start = (*motionPath)[static_cast<std::size_t>(activeTargetIndex - 1)];
        const RouteWaypoint& end = (*motionPath)[static_cast<std::size_t>(activeTargetIndex)];
        const int segmentX = end.X - start.X;
        const int segmentY = end.Y - start.Y;
        const bool pastEndpoint =
            static_cast<double>(nextRootX - static_cast<float>(end.X)) * static_cast<double>(segmentX) +
                static_cast<double>(nextRootY - static_cast<float>(end.Y)) * static_cast<double>(segmentY) >=
            0.0;
        const int nextTargetIndex = activeTargetIndex + 1;
        if (pastEndpoint && nextTargetIndex < pathCount) {
            const RouteWaypoint& target = (*motionPath)[static_cast<std::size_t>(nextTargetIndex)];
            nextRoute.MotionTargetPathIndex = nextTargetIndex;
            nextRoute.MotionTargetTileX = target.TileX;
            nextRoute.MotionTargetTileY = target.TileY;
            nextRoute.MotionTargetX = target.X;
            nextRoute.MotionTargetY = target.Y;
            nextRoute.MotionTargetIsDestination = target.IsDestination;
        }
    }
    person->NativeRoute = std::move(nextRoute);
}

bool RouteExecutor::IsRoutePreferenceArrival(XPerson* person, const RouteState& route, float rootX, float rootY) {
    if ((*person)[ObjectData::RoutePreference] == 0) return false;
    if (route.MotionPath && route.MotionPath->size() > 1 && !route.MotionTargetIsDestination) return false;
    if (person->AnimatorRouteTransitionState != 0) return true;
    const float remaining = std::sqrt(std::pow(static_cast<float>(route.MotionTargetX) - rootX, 2.0f) +
                                      std::pow(static_cast<float>(route.MotionTargetY) - rootY, 2.0f));
    return remaining < ((*person)[ObjectData::WalkStyle] == 1 ? 4.5f : 3.0f);
}

RouteExecutor::ProgressTarget RouteExecutor::FindRouteProgressTarget(const RouteWaypoint& start,
                                                                     const RouteWaypoint& end, float rootX,
                                                                     float rootY, float halfStride) {
    const double segmentX = static_cast<double>(end.X) - start.X;
    const double segmentY = static_cast<double>(end.Y) - start.Y;
    const double lengthSquared = segmentX * segmentX + segmentY * segmentY;
    if (lengthSquared <= 0.0)
        return ProgressTarget{static_cast<float>(end.X), static_cast<float>(end.Y), true};

    const double length = std::sqrt(lengthSquared);
    double progress = (static_cast<double>(rootX - static_cast<float>(start.X)) * segmentX +
                       static_cast<double>(rootY - static_cast<float>(start.Y)) * segmentY) /
                      lengthSquared;
    progress = std::clamp(progress, 0.0, 1.0);
    const double sampleStep = 1.0 / length;
    const float thresholdSquared = LotSupport::Max(0.0f, halfStride) * LotSupport::Max(0.0f, halfStride);
    for (double sampleProgress = progress;; sampleProgress = std::min(1.0, sampleProgress + sampleStep)) {
        const auto candidateX = static_cast<float>(
            FTileIntegerCoordinate(static_cast<float>(start.X + segmentX * sampleProgress)));
        const auto candidateY = static_cast<float>(
            FTileIntegerCoordinate(static_cast<float>(start.Y + segmentY * sampleProgress)));
        const float offsetX = candidateX - rootX;
        const float offsetY = candidateY - rootY;
        if (offsetX * offsetX + offsetY * offsetY >= thresholdSquared || sampleProgress >= 1.0)
            return ProgressTarget{candidateX, candidateY, sampleProgress >= 1.0};
    }
}

std::int16_t RouteExecutor::DirectionToWaypoint(TilePoint from, TilePoint to) {
    const int deltaY = to.Y - from.Y;
    const int deltaX = to.X - from.X;
    const int absY = std::abs(deltaY);
    const int absX = std::abs(deltaX);
    int direction = 0;
    if (absX * 2 < absY)
        direction = 4;
    else
        direction = absX <= absY * 2 ? 3 : 2;
    if (deltaX < 0) {
        if (direction == 2)
            direction = 6;
        else if (direction == 3)
            direction = 5;
    }
    if (deltaY < 0) {
        if (direction == 3)
            direction = 1;
        else if (direction == 4)
            direction = 0;
        else if (direction == 5)
            direction = 7;
    }
    return static_cast<std::int16_t>(direction & 7);
}

std::int16_t RouteExecutor::QuantizeRootDirection(float direction) {
    return AvatarDirection::ToObjectDirection(direction);
}

void RouteExecutor::InitializeRoutePortalCosts(SimulationWorld& world, XPerson* person, const RouteState& route) {
    if (route.OpenedPortalId != 0 || (route.UsedPortalIds && !route.UsedPortalIds->empty())) return;
    world.InitializePortalRouteCosts(person);
}

void RouteExecutor::ClearRoute(XPerson* person) {
    if (person->NativeRouteParents.empty()) {
        if (person->NativeRoute && !person->NativeRoute->LookTowardsFollow &&
            (*person)[PersonData::MultipleRoutes] == 0)
            (*person)[PersonData::RoutingComplete] = 1;
        (*person)[ObjectData::RoutePreference] = 0;
        person->NativeRoute.reset();
        return;
    }
    person->NativeRoute = std::move(person->NativeRouteParents.back());
    person->NativeRouteParents.pop_back();
}

PrimitiveResult RouteExecutor::EndFollowAndClearRoute(SimulationWorld& world, XPerson* person,
                                                      const RouteState& original, StackFrame& frame, TreeStack* stack,
                                                      std::int16_t failureReason) {
    if (!original.LookTowardsFollow) (*person)[PersonData::RouteResult] = failureReason;
    RouteState route = original;
    route.EndFollowPending = true;
    route.EndFollowOnArrival = false;
    route.FailureReason = failureReason;
    person->NativeRoute = route;
    if (route.AnimatorFollowState == 1 || route.AnimatorFollowState == -1) {
        frame.SetWaiting(true);
        return PrimitiveResult::Stop;
    }

    CompleteEndFollow(world, person, route);
    if (route.LookTowardsFollow) {
        ClearRoute(person);
        frame.SetWaiting(false);
        return PrimitiveResult::True;
    }
    return FinishRouteFailure(world, person, route, frame, stack, failureReason);
}

PrimitiveResult RouteExecutor::FailRouteBeforeStart(SimulationWorld& world, XPerson* person, XObject* anchor,
                                                    const std::shared_ptr<RoutingSlotRequest>& slot,
                                                    StackFrame& frame, TreeStack* stack, std::int16_t failureReason) {
    (*person)[PersonData::RouteResult] = failureReason;
    int callerDepth = -1;
    if ((slot->Flags & 0x4000) != 0 && stack != nullptr &&
        TryPushRouteFailureFeedback(world, person, anchor, frame, *stack, failureReason, callerDepth)) {
        if (person->NativeRoute && person->NativeRoute->OwnerFrame.get() != &frame) {
            const RouteState parent = *person->NativeRoute;
            person->NativeRouteParents.push_back(parent);
        }
        RouteState route;
        route.AnchorObjectId = anchor->Id;
        route.Destination = anchor->Position;
        route.Slot = slot;
        route.OwnerFrame = frame.shared_from_this();
        route.AnimatorFollowState = 0;
        route.PendingFailureFeedbackDepth = callerDepth;
        route.FailureReason = failureReason;
        route.AwaitingBeginFollow = true;
        person->NativeRoute = std::move(route);
        frame.SetWaiting(true);
        return PrimitiveResult::Again;
    }
    return PrimitiveResult::False;
}

PrimitiveResult RouteExecutor::FinishRouteFailure(SimulationWorld& world, XPerson* person, const RouteState& original,
                                                  StackFrame& frame, TreeStack* stack, std::int16_t failureReason) {
    // `original` may be a reference to the person's own route, which changes below.
    const RouteState route = original;
    (*person)[PersonData::RouteResult] = failureReason;
    if (!route.LookTowardsFollow && !route.DirectPositionRequest && (route.Slot->Flags & 0x4000) != 0 &&
        stack != nullptr) {
        XObject* anchor = world.ObjectById(route.AnchorObjectId);
        int callerDepth = -1;
        if (anchor != nullptr &&
            TryPushRouteFailureFeedback(world, person, anchor, frame, *stack, failureReason, callerDepth)) {
            RouteState feedback = route;
            feedback.PendingFailureFeedbackDepth = callerDepth;
            feedback.FailureReason = failureReason;
            feedback.EndFollowPending = false;
            feedback.AwaitingBeginFollow = true;
            person->NativeRoute = std::move(feedback);
            frame.SetWaiting(true);
            return PrimitiveResult::Again;
        }
    }
    ClearRoute(person);
    frame.SetWaiting(false);
    return route.LookTowardsFollow ? PrimitiveResult::True : PrimitiveResult::False;
}

bool RouteExecutor::TryPushRouteFailureFeedback(SimulationWorld& world, XPerson* person, XObject* anchor,
                                                StackFrame& frame, TreeStack& stack, std::int16_t failureReason,
                                                int& callerDepth) {
    callerDepth = -1;
    std::shared_ptr<const ITreeTable> resolvedScope;
    std::int16_t resolvedTreeId = 0;
    std::int16_t resolvedCodeOwner = 0;
    const auto tryScope = [&](const std::shared_ptr<const ITreeTable>& table) {
        const auto scope = std::dynamic_pointer_cast<const Content::BehaviorScope>(table);
        if (!scope) return false;
        const std::int16_t tree = scope->FindNamedTree("Route failure feedback");
        if (tree == 0) return false;
        resolvedScope = table;
        resolvedTreeId = tree;
        return true;
    };
    if (anchor->TypeRecord && tryScope(anchor->TypeRecord->BehaviorScope)) {
        resolvedCodeOwner = world.ResolveCodeOwner(anchor, resolvedScope);
    } else if (person->TypeRecord && tryScope(person->TypeRecord->BehaviorScope)) {
        resolvedCodeOwner = world.ResolveCodeOwner(person, resolvedScope);
    } else if (tryScope(frame.Table)) {
        resolvedCodeOwner = frame.CodeOwner;
    }

    if (!resolvedScope || resolvedTreeId == 0) return false;

    callerDepth = static_cast<int>(stack.Frames.size());
    const std::int16_t blockerId = (*person)[ObjectData::PrimitiveResultId];
    const std::int16_t stackObjectKey = anchor->StackObjectKey();
    const std::array<std::int16_t, 4> parameters{failureReason, blockerId, 0, 0};
    return PersonInteractionStack::Push(person, anchor, stack, resolvedScope, resolvedTreeId, stackObjectKey,
                                        parameters, false, resolvedCodeOwner);
}

void RouteExecutor::CompleteEndFollow(SimulationWorld& world, XPerson* person, const RouteState& original) {
    // `original` may be a reference to the person's own route, which changes below.
    RouteState route = original;
    if (!route.LookTowardsFollow && !route.AwaitingBeginFollow && world.PlaySoundEvent)
        world.PlaySoundEvent("end_route", person->Id, false, false);
    person->AnimatorControlState = 3;
    const float rootX = Base::IsFinite(route.MotionX) ? route.MotionX : static_cast<float>(person->Position.X);
    const float rootY = Base::IsFinite(route.MotionY) ? route.MotionY : static_cast<float>(person->Position.Y);
    const float rootDir =
        person->AnimatorRootDirection.value_or(static_cast<float>((*person)[ObjectData::Direction]));
    const std::int16_t discreteDirection = QuantizeRootDirection(rootDir);
    (*person)[ObjectData::Direction] = discreteDirection;
    person->AnimatorRootDirection = static_cast<float>(discreteDirection);
    person->AnimatorRootX = rootX;
    person->AnimatorRootY = rootY;
    route.AnimatorFollowState = 0;
    route.EndFollowPending = false;
    route.MotionX = rootX;
    route.MotionY = rootY;
    route.TransitionTargetX = rootX;
    route.TransitionTargetY = rootY;
    route.MotionTargetPathIndex = -1;
    person->NativeRoute = std::move(route);
}

void RouteExecutor::Trace(SimulationWorld& world, XPerson* person, std::int16_t anchorId, ObjectPosition destination,
                          const std::string& phase, const std::optional<std::string>& failure) {
    if (world.CaptureExecutionTrace)
        world.NativeRouteTrace.push_back(
            SimulationNativeRouteTrace{person->Id, anchorId, destination, phase, failure});
}

bool RouteExecutor::StartPortalFunction(SimulationWorld& world, XPerson* person, XObject* portal, TreeStack& stack,
                                        StackFrame& caller, const RouteState& original,
                                        std::optional<std::string>& failure) {
    // Resolves portal crossing tree 0x0f from the selected portal's definition rather than its linked
    // multi-tile parts.
    const std::int16_t treeId = SimulationWorld::FunctionTreeId(portal, 0x0f);
    if (treeId == 0) {
        failure = "selected portal has no function 0x0f";
        return false;
    }
    const auto scope = portal->TypeRecord ? portal->TypeRecord->BehaviorScope : nullptr;
    if (!scope) {
        failure = Base::format("selected portal {} has no behavior scope", portal->Id);
        return false;
    }
    // Taken before the push: the C# record is unaffected by anything the push does to the person.
    RouteState route = original;
    const int callerDepth = static_cast<int>(stack.Frames.size());
    const std::int16_t stackObjectKey = portal->StackObjectKey();
    const std::int16_t codeOwner = world.ResolveCodeOwner(portal, scope);
    if (!PersonInteractionStack::Push(person, portal, stack, scope, treeId, stackObjectKey, false, codeOwner)) {
        failure = Base::format("function tree {} on selected portal {} could not be pushed", treeId, portal->Id);
        return false;
    }
    failure.reset();
    if (!route.AwaitingBeginFollow) {
        // Halt route locomotion so portal animations do not stall on active gait or turn states.
        if (person->AnimationPlayback && person->AnimationPlayback->RouteDriven) world.StopCurrentAnimation(person);
        person->AnimatorControlState = 3;
        const float rootX = Base::IsFinite(route.MotionX) ? route.MotionX : static_cast<float>(person->Position.X);
        const float rootY = Base::IsFinite(route.MotionY) ? route.MotionY : static_cast<float>(person->Position.Y);
        const std::int16_t discreteDirection = QuantizeRootDirection(
            person->AnimatorRootDirection.value_or(static_cast<float>((*person)[ObjectData::Direction])));
        (*person)[ObjectData::Direction] = discreteDirection;
        person->AnimatorRootDirection = static_cast<float>(discreteDirection);
        person->AnimatorRootX = rootX;
        person->AnimatorRootY = rootY;
        route.AnimatorFollowState = 0;
        route.EndFollowPending = false;
        route.MotionAnimationIndex = -1;
        route.MotionFrame = 0.0f;
        route.MotionPracticeFrame = 0.0f;
        route.MotionX = rootX;
        route.MotionY = rootY;
    }
    const auto function = PortalFunction(world, portal);
    XObject* routeCostFunctionObject = function ? function->FunctionObject : portal;
    RecordPortalRouteCostAfterSelection(world, person, portal, routeCostFunctionObject);
    route.PendingPortalId = portal->Id;
    route.PendingPortalFunctionObjectId = routeCostFunctionObject->Id;
    route.PortalCallerDepth = callerDepth;
    person->NativeRoute = std::move(route);
    caller.SetWaiting(true);
    return true;
}

void RouteExecutor::MarkPortalRouteCostUsed(SimulationWorld& world, std::int16_t portalId,
                                            std::int16_t functionObjectId, std::int16_t routeId) {
    if (routeId <= 0) return;
    if (XObject* portal = world.ObjectById(portalId)) portal->SetPortalRouteCost(routeId, UsedPortalRouteCost);
    if (XObject* function = world.ObjectById(functionObjectId))
        function->SetPortalRouteCost(routeId, UsedPortalRouteCost);
}

std::optional<RouteExecutor::PortalFunctionRef> RouteExecutor::PortalFunction(SimulationWorld& world,
                                                                              XObject* portal) {
    const auto definition = [](const XObject* item, ObjdField field) {
        return LotSupport::At(item->Definition, static_cast<int>(field));
    };
    const bool matchInteractionGroup = definition(portal, ObjdField::BuildModeType) == 1;
    std::set<std::int16_t> visited;
    std::int16_t nextId =
        matchInteractionGroup ? (portal->MultiTileMasterId == 0 ? portal->Id : portal->MultiTileMasterId)
                              : (portal->MultiTileNextId != 0 ? portal->MultiTileNextId : portal->MultiTileMasterId);
    const std::int16_t firstId = nextId;
    while (nextId != 0 && visited.insert(nextId).second) {
        XObject* current = world.ObjectById(nextId);
        if (current == nullptr) return std::nullopt;
        if (current->RuntimeClass != Formats::ObjectClass::Portal &&
            current->RuntimeClass != Formats::ObjectClass::MultiTileObject)
            return std::nullopt;
        if (matchInteractionGroup &&
            (current->Id == portal->Id || definition(current, ObjdField::InteractionGroup) !=
                                              definition(portal, ObjdField::InteractionGroup))) {
            nextId = current->MultiTileNextId;
            if (nextId == firstId) return std::nullopt;
            continue;
        }
        if (!matchInteractionGroup && current->Id == portal->Id) return std::nullopt;
        const std::int16_t treeId = SimulationWorld::FunctionTreeId(current, 0x0f);
        if (treeId != 0)
            return PortalFunctionRef{current, current->TypeRecord ? current->TypeRecord->BehaviorScope : nullptr,
                                     treeId};
        nextId = current->MultiTileNextId != 0 || matchInteractionGroup ? current->MultiTileNextId
                                                                        : current->MultiTileMasterId;
        if (nextId == firstId) return std::nullopt;
    }
    return std::nullopt;
}

void RouteExecutor::RecordPortalRouteCostAfterSelection(SimulationWorld& world, XPerson* person, XObject* portal,
                                                        XObject* functionObject) {
    const std::int16_t routeId = (*person)[ObjectData::RouteId];
    if (routeId <= 0) return;
    const float cost = portal->PortalRouteCostAt(routeId);
    if (cost >= MinRoomRankPortalCost && cost <= MaxRoomRankPortalCost) {
        portal->SetPortalRouteCost(routeId, UsedPortalRouteCost);
        functionObject->SetPortalRouteCost(routeId, UsedPortalRouteCost);
        return;
    }

    // Sims.exe parity: compares cached RoomWord84 rather than dynamic room map queries.
    const std::int16_t room = portal->RoomWord84();
    float greatestRoomCost = MinRoomRankPortalCost;
    for (XObject* candidate : Portals(world)) {
        if (candidate->RoomWord84() != room) continue;
        const float candidateCost = candidate->PortalRouteCostAt(routeId);
        if (candidateCost >= MinRoomRankPortalCost && candidateCost <= MaxRoomRankPortalCost &&
            greatestRoomCost <= candidateCost)
            greatestRoomCost = candidateCost;
    }
    if (cost != UsedPortalRouteCost) {
        portal->SetPortalRouteCost(routeId, greatestRoomCost);
        functionObject->SetPortalRouteCost(routeId, greatestRoomCost);
    }
}

XObject* RouteExecutor::PortalForStep(SimulationWorld& world, XPerson* person, XObject* destination,
                                      std::uint16_t currentRoom, std::uint16_t destinationRoom,
                                      const Base::HashSet<std::int16_t>* excludedPortalIds,
                                      std::optional<ObjectPosition> destinationPosition) {
    return SelectPortalForDestination(world, person, destination, currentRoom, destinationRoom, excludedPortalIds,
                                      true, destinationPosition);
}

bool RouteExecutor::HasPortalForStep(SimulationWorld& world, int level, std::uint16_t fromRoom, std::uint16_t toRoom,
                                     TilePoint from, TilePoint to) {
    return !PortalCandidatesForStep(world, fromRoom, toRoom, from, to, std::nullopt, level).empty();
}

std::vector<XObject*> RouteExecutor::PortalCandidatesForStep(SimulationWorld& world, std::uint16_t fromRoom,
                                                             std::uint16_t, TilePoint from, TilePoint to,
                                                             std::optional<std::int16_t> currentRoomWord,
                                                             std::optional<int> level) {
    std::vector<XObject*> candidates;
    if (std::abs(from.X - to.X) + std::abs(from.Y - to.Y) != 1) return candidates;
    const bool verticalCrossing = from.X == to.X;
    const std::uint16_t sourceCurrentRoom = currentRoomWord && *currentRoomWord != -5
                                                ? static_cast<std::uint16_t>(*currentRoomWord)
                                                : fromRoom;
    for (XObject* portal : Portals(world)) {
        if (level && portal->Position.Height != *level) continue;
        const TilePoint tile{portal->Position.X >> 4, portal->Position.Y >> 4};
        if (tile != from && tile != to) continue;
        const std::uint16_t portalRoom = portal->RoomWord84() != -5
                                             ? static_cast<std::uint16_t>(portal->RoomWord84())
                                             : RoomKeyAt(world, portal->Position);
        if (!PortalIsEligibleFromCurrentRoom(portalRoom, sourceCurrentRoom)) continue;
        if (verticalCrossing ? (*portal)[ObjectData::Direction] % 4 == 0 : (*portal)[ObjectData::Direction] % 4 == 2)
            candidates.push_back(portal);
    }
    return candidates;
}

float RouteExecutor::PortalTransitionDistanceCost(XObject* from, XObject* to) {
    if (to->TypeRecord && to->TypeRecord->ObjectType == 7) return XObject::UnallocatedPortalRouteCost;
    return PortalTransitionDistanceCost(from, to->Position);
}

float RouteExecutor::PortalTransitionDistanceCost(XObject* from, ObjectPosition to) {
    const float dx = static_cast<float>(from->Position.X) - static_cast<float>(to.X);
    const float dy = static_cast<float>(from->Position.Y) - static_cast<float>(to.Y);
    const float dz = static_cast<float>(LotGeometry::ElevationDelta(from->Position.Height, to.Height)) * 20.0f;
    return std::sqrt((dx * dx + dy * dy) * (1.0f / 256.0f) + dz * dz);
}

float RouteExecutor::ProjectPortalRouteDistance(SimulationWorld& world, XObject* origin, XObject* target) {
    ProjectPortalRoutes(world, origin);
    const std::int16_t routeId = (*origin)[ObjectData::RouteId];
    if (routeId > 0 && target->RuntimeClass == Formats::ObjectClass::Portal &&
        SimulationWorld::FunctionTreeId(target, 0x0f) != 0 && !target->PortalRouteCosts.ContainsKey(routeId)) {
        world.InitializePortalRouteCosts(origin);
        origin->SetPortalRouteCost(routeId, XObject::UninitializedPortalRouteCost);
        ProjectPortalRoutes(world, origin);
    }
    return routeId > 0 ? target->PortalRouteCostAt(routeId) : XObject::UnallocatedPortalRouteCost;
}

void RouteExecutor::ProjectPortalRoutes(SimulationWorld& world, XObject* origin) {
    std::int16_t routeId = (*origin)[ObjectData::RouteId];
    if (routeId == 0 || !origin->PortalRouteCosts.ContainsKey(routeId)) {
        routeId = world.InitializePortalRouteCosts(origin);
        if (routeId > 0 && !origin->PortalRouteCosts.ContainsKey(routeId))
            origin->SetPortalRouteCost(routeId, XObject::UninitializedPortalRouteCost);
    }
    if (routeId <= 0) return;
    if (origin->PortalRouteCostAt(routeId) != XObject::UninitializedPortalRouteCost) return;

    const std::vector<XObject*> portals = Portals(world);
    for (XObject* portal : portals) portal->SetPortalRouteCost(routeId, UnreachablePortalRouteCost);
    origin->SetPortalRouteCost(routeId, 0.0f);
    std::set<std::int16_t> settled;
    while (true) {
        XObject* current = nullptr;
        float currentCost = UnreachablePortalRouteCost;
        for (XObject* portal : portals) {
            if (settled.contains(portal->Id)) continue;
            const float cost = portal->PortalRouteCostAt(routeId);
            if (cost >= currentCost) continue;
            current = portal;
            currentCost = cost;
        }
        if (current == nullptr) break;
        settled.insert(current->Id);
        const auto function = PortalFunction(world, current);
        XObject* linkedFunction = function ? function->FunctionObject : nullptr;
        for (XObject* candidate : portals) {
            if (settled.contains(candidate->Id) ||
                (candidate->RoomWord84() != current->RoomWord84() && candidate != linkedFunction))
                continue;
            const float priorCost = candidate->PortalRouteCostAt(routeId);
            const float projected = currentCost + PortalTransitionDistanceCost(current, candidate) + 1.0f;
            if (projected < priorCost) candidate->SetPortalRouteCost(routeId, projected);
        }
    }
}

XObject* RouteExecutor::SelectPortalForDestination(SimulationWorld& world, XPerson* person, XObject* destination,
                                                   std::uint16_t currentRoom, std::uint16_t destinationRoom,
                                                   const Base::HashSet<std::int16_t>* excludedPortalIds,
                                                   bool recordTrace,
                                                   std::optional<ObjectPosition> destinationPosition) {
    const std::int16_t routeId = (*person)[ObjectData::RouteId];
    if (routeId == 0) return nullptr;
    const std::vector<XObject*> portals = Portals(world);
    for (XObject* sourcePortal : portals) {
        if (PortalRoomKey(sourcePortal) != currentRoom) continue;
        const float bestCost = sourcePortal->PortalRouteCostAt(routeId);
        if (sourcePortal->PortalRouteCosts.ContainsKey(routeId) && bestCost != XObject::UninitializedPortalRouteCost)
            continue;
        sourcePortal->SetPortalRouteCost(routeId, UnreachablePortalRouteCost);
        const float sourceDistance = PortalTransitionDistanceCost(person, sourcePortal);
        for (XObject* destinationPortal : portals) {
            if (PortalRoomKey(destinationPortal) != destinationRoom) continue;
            const float projectedCost = ProjectPortalRouteDistance(world, sourcePortal, destinationPortal);
            if (projectedCost == UnreachablePortalRouteCost) continue;
            const auto function = PortalFunction(world, sourcePortal);
            XObject* functionObject = function ? function->FunctionObject : sourcePortal;
            if (ProjectPortalRouteDistance(world, functionObject, destinationPortal) > projectedCost) continue;
            const float destinationDistance =
                destinationPosition ? PortalTransitionDistanceCost(destinationPortal, *destinationPosition)
                                    : PortalTransitionDistanceCost(destinationPortal, destination);
            const float projected = LotSupport::Min(1000.0f, destinationDistance + projectedCost + sourceDistance);
            if (projected < sourcePortal->PortalRouteCostAt(routeId))
                sourcePortal->SetPortalRouteCost(routeId, projected);
        }
    }

    std::vector<XObject*> candidates;
    for (XObject* portal : portals)
        if (PortalRoomKey(portal) == currentRoom &&
            (excludedPortalIds == nullptr || !excludedPortalIds->Contains(portal->Id)))
            candidates.push_back(portal);
    XObject* selected = SelectPreRankedPortal(candidates, routeId);
    if (recordTrace && world.CaptureExecutionTrace) {
        std::string details;
        for (std::size_t i = 0; i < candidates.size(); i++) {
            XObject* portal = candidates[i];
            const std::string name =
                portal->TypeRecord && portal->TypeRecord->Name ? *portal->TypeRecord->Name : std::string("?");
            const std::uint16_t room = PortalRoomKey(portal);
            const std::string cost = CostText(portal->PortalRouteCostAt(routeId));
            const auto function = PortalFunction(world, portal);
            if (i != 0) details += ";";
            details += Base::format("{}:{}:room={}:cost={}:fn={}", portal->Id, name, room, cost,
                                   function ? function->FunctionObject->Id : std::int16_t{0});
        }
        world.NativeRouteTrace.push_back(SimulationNativeRouteTrace{
            person->Id, destination->Id, destination->Position, "portal-ranking",
            Base::format("route={};source={};destination={};selected={};candidates={}", routeId, currentRoom,
                        destinationRoom, selected != nullptr ? selected->Id : std::int16_t{0}, details)});
    }
    return selected;
}

// Compares stored room attributes directly to prevent dynamic map queries from resolving sentinel room
// values into valid rooms.
std::uint16_t RouteExecutor::PortalRoomKey(const XObject* item) {
    return static_cast<std::uint16_t>(item->RoomWord84());
}

XObject* RouteExecutor::SelectPreRankedPortal(const std::vector<XObject*>& candidates, std::int16_t routeId) {
    if (candidates.empty()) return nullptr;
    if (routeId == 0) return nullptr;
    std::vector<XObject*> eligible;
    for (XObject* candidate : candidates) {
        const float cost = candidate->PortalRouteCostAt(routeId);
        if (cost != UnreachablePortalRouteCost && cost != UsedPortalRouteCost) eligible.push_back(candidate);
    }
    if (eligible.empty()) return nullptr;
    XObject* selected = eligible[0];
    float selectedCost = selected->PortalRouteCostAt(routeId);
    for (std::size_t index = 1; index < eligible.size(); index++) {
        XObject* candidate = eligible[index];
        const float cost = candidate->PortalRouteCostAt(routeId);
        if (cost >= selectedCost) continue;
        selected = candidate;
        selectedCost = cost;
    }
    return selected;
}

std::int16_t RouteExecutor::RelativeArrivalFacing(SimulationWorld& world, XPerson* person, XObject* anchor,
                                                  const RoutingSlotRequest& slot, ObjectPosition destination,
                                                  std::optional<std::int16_t> routeSearchDirection) {
    const std::int16_t anchorDirection =
        (slot.Flags & 0x200) != 0 ? std::int16_t{0} : (*anchor)[ObjectData::Direction];
    if ((slot.Flags & 0xff) == 0) {
        if (slot.Facing == -1 || slot.Facing == -2) {
            const ObjectPosition exactAnchorOrigin = RouteAnchorOrigin(world, anchor, slot);
            const std::int16_t faceTowardAnchor =
                (destination.X == exactAnchorOrigin.X && destination.Y == exactAnchorOrigin.Y)
                    ? anchorDirection
                    : DirectionToWaypoint(TilePoint{destination.X, destination.Y},
                                          TilePoint{exactAnchorOrigin.X, exactAnchorOrigin.Y});
            return slot.Facing == -1 ? static_cast<std::int16_t>((faceTowardAnchor + 4) & 7) : faceTowardAnchor;
        }
        if (slot.Facing >= 0 && slot.Facing <= 7)
            return static_cast<std::int16_t>((anchorDirection + slot.Facing) & 7);
        if (slot.Facing == -3) return (*person)[ObjectData::Direction];
        return static_cast<std::int16_t>((anchorDirection + 4) & 7);
    }

    const ObjectPosition anchorOrigin = RouteAnchorOrigin(world, anchor, slot);
    const ObjectPosition center = LotGeometry::SlotPosition(anchorOrigin, anchorDirection, slot.X, slot.Y);
    const std::int16_t side =
        DirectionToWaypoint(TilePoint{center.X, center.Y}, TilePoint{destination.X, destination.Y});
    const std::int16_t searchDirection = routeSearchDirection.value_or(side);

    switch (slot.Facing) {
        case -1: return searchDirection;
        case -2:
            return (destination.X == anchorOrigin.X && destination.Y == anchorOrigin.Y)
                       ? static_cast<std::int16_t>((anchorDirection + 4) & 7)
                       : DirectionToWaypoint(TilePoint{destination.X, destination.Y},
                                             TilePoint{anchorOrigin.X, anchorOrigin.Y});
        case -3: return (*person)[ObjectData::Direction];
        default: return static_cast<std::int16_t>((anchorDirection + slot.Facing) & 7);
    }
}

ObjectPosition RouteExecutor::RouteAnchorOrigin(SimulationWorld& world, XObject* anchor,
                                                const RoutingSlotRequest& slot) {
    if ((slot.Flags & 0x00010000) == 0) return anchor->Position;

    XObject* lead = anchor;
    if (anchor->MultiTileMasterId != 0) {
        if (XObject* master = world.ObjectById(anchor->MultiTileMasterId)) lead = master;
    }
    std::int64_t sumX = 0;
    std::int64_t sumY = 0;
    int count = 0;
    std::set<std::int16_t> visited;
    for (XObject* member = lead; member != nullptr && visited.insert(member->Id).second;
         member = member->MultiTileNextId == 0 ? nullptr : world.ObjectById(member->MultiTileNextId)) {
        sumX += member->Position.X;
        sumY += member->Position.Y;
        count++;
    }
    return count == 0 ? anchor->Position
                      : ObjectPosition{static_cast<int>(sumX / count), static_cast<int>(sumY / count),
                                       anchor->Position.Height};
}

std::int16_t RouteExecutor::CandidateValidationDirection(XPerson* person, XObject* anchor,
                                                         const RoutingSlotRequest& slot) {
    if ((slot.Flags & 0x1000) == 0) return (*person)[ObjectData::Direction];
    int direction = 0;
    while (direction < 7 && (slot.Flags & (1u << direction)) == 0) direction++;
    return static_cast<std::int16_t>(((*anchor)[ObjectData::Direction] + direction) & 7);
}

}  // namespace SimsEngine::Simulation
