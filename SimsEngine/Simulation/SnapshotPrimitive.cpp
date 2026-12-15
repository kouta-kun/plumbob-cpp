#include "SimsEngine/Simulation/SnapshotPrimitive.hpp"

#include <optional>

#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/RouteExecutor.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/SnapshotExecutor.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult SnapshotPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    XObject* stackObject = context.StackObject();
    if (stackObject == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    const auto mode = static_cast<std::int16_t>(operand[2] | operand[3] << 8);
    const std::uint8_t flags = operand[4];
    XObject* target = nullptr;
    ObjectPosition position{};
    int snapTargetSlot = -1;
    bool snapTargetFlag = false;
    int directionMask = (*me)[ObjectData::Direction] & 7;
    const auto apply = [&](const SlotProjection& projection) {
        target = projection.Target;
        position = projection.Position;
        snapTargetSlot = projection.SnapTargetSlot;
        snapTargetFlag = projection.SnapTargetFlag;
        directionMask = projection.Direction;
    };
    switch (mode) {
        case StackObjectMode:
            target = stackObject;
            position = stackObject->Position;
            snapTargetSlot = 0;
            break;
        case FrontMode: {
            target = nullptr;
            const auto offset = LotGeometry::FootprintOffset((*stackObject)[ObjectData::Direction]);
            position = ObjectPosition{stackObject->Position.X + offset.first, stackObject->Position.Y + offset.second,
                                      stackObject->Position.Height};
            break;
        }
        case 0: {
            const auto parameterIndex = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
            if (parameterIndex < 0 || parameterIndex >= static_cast<int>(context.Frame->Parameters.size()))
                throw SimulationException(SimulationError::StackNumberOutOfRange);
            const std::int16_t slotIndex = context.Frame->Parameters[static_cast<std::size_t>(parameterIndex)];
            if (slotIndex < 0 || slotIndex >= static_cast<int>(stackObject->RoutingSlots.size()))
                throw SimulationException(SimulationError::SlotNumberOutOfRange);
            apply(ProjectSlot(world, me, stackObject, *stackObject->RoutingSlots[static_cast<std::size_t>(slotIndex)]));
            break;
        }
        case 3: {
            const auto slotIndex = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
            if (slotIndex < 0 || slotIndex >= static_cast<int>(stackObject->RoutingSlots.size()))
                throw SimulationException(SimulationError::SlotNumberOutOfRange);
            apply(ProjectSlot(world, me, stackObject, *stackObject->RoutingSlots[static_cast<std::size_t>(slotIndex)]));
            break;
        }
        case 4: {
            const auto slotIndex = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
            if (ISimulationHost* slotHost = world.Host) {
                if (slotIndex < 0 || slotIndex >= slotHost->LotRoutingSlotCount(stackObject))
                    throw SimulationException(SimulationError::SlotNumberOutOfRange);
                apply(ProjectSlot(world, me, stackObject, *slotHost->LotRoutingSlotAt(stackObject, slotIndex)));
                break;
            }
            if (slotIndex < 0 || slotIndex >= static_cast<int>(world.LotRoutingSlots.size()))
                throw SimulationException(SimulationError::SlotNumberOutOfRange);
            apply(ProjectSlot(world, me, stackObject, *world.LotRoutingSlots[static_cast<std::size_t>(slotIndex)]));
            break;
        }
        default:
            throw SimulationException(SimulationError::InvalidSnappingModeSpecified);
    }
    std::optional<SnapshotOffset> relative;
    if ((flags & DifferenceFlag) != 0)
        relative = SnapshotOffset{me->Position.Y - position.Y, me->Position.X - position.X,
                                  (*me)[ObjectData::Direction] - directionMask};
    if (ISimulationHost* host = world.Host)
        return host->RunSnapshot(me, target, position, snapTargetSlot, snapTargetFlag, directionMask,
                                 (flags & SlotFlag) != 0, relative);
    const Displacements displacement =
        ComputeAnimatorDisplacements(me, target, position, snapTargetSlot, directionMask, flags);
    world.ResetPlacementFailure();
    const PrimitiveResult result =
        target != nullptr
            ? SnapshotExecutor::PlaceInFootprintSlot(world, me, target, snapTargetSlot, directionMask, snapTargetFlag,
                                                     (flags & SlotFlag) != 0, context.Stack)
            : SnapshotExecutor::PlaceAtFreePosition(world, me, position, directionMask, snapTargetFlag, context.Stack);
    if (result == PrimitiveResult::True) {
        if (auto* person = dynamic_cast<XPerson*>(me))
            person->SetAnimatorDisplacements(static_cast<float>(displacement.X), static_cast<float>(displacement.Y),
                                             static_cast<float>(displacement.Direction));
    }
    return ApplyFailureTail(world, me, flags, result);
}

SnapshotPrimitive::Displacements SnapshotPrimitive::ComputeAnimatorDisplacements(XObject* me, XObject* target,
                                                                                 ObjectPosition position,
                                                                                 int snapTargetSlot, int directionMask,
                                                                                 std::uint8_t flags) {
    int dx = (flags & DifferenceFlag) != 0 ? me->Position.X - position.X : 0;
    int dy = (flags & DifferenceFlag) != 0 ? me->Position.Y - position.Y : 0;
    const int ddir = (flags & DifferenceFlag) != 0 ? (*me)[ObjectData::Direction] - directionMask : 0;
    if (target != nullptr && static_cast<std::uint32_t>(snapTargetSlot) <
                                 static_cast<std::uint32_t>(target->FootprintSlots.size())) {
        const ObjectFootprintSlot& slot = *target->FootprintSlots[static_cast<std::size_t>(snapTargetSlot)];
        int slotOffsetX = 0;
        int slotOffsetY = 0;
        switch ((*target)[ObjectData::Direction] & 7) {
            case 0:
                slotOffsetX = static_cast<int>(slot.X);
                slotOffsetY = static_cast<int>(slot.Y);
                break;
            case 2:
                slotOffsetX = static_cast<int>(-slot.Y);
                slotOffsetY = static_cast<int>(slot.X);
                break;
            case 4:
                slotOffsetX = static_cast<int>(-slot.X);
                slotOffsetY = static_cast<int>(-slot.Y);
                break;
            case 6:
                slotOffsetX = static_cast<int>(slot.Y);
                slotOffsetY = static_cast<int>(-slot.X);
                break;
            default:
                break;
        }
        dx += slotOffsetX;
        dy += slotOffsetY;
    }
    return Displacements{dx, dy, ddir};
}

PrimitiveResult SnapshotPrimitive::ApplyFailureTail(SimulationWorld& world, XObject* me, std::uint8_t flags,
                                                    PrimitiveResult result) {
    (*me)[ObjectData::PrimitiveResult] = 0;
    if (result == PrimitiveResult::True) return result;

    XObject* blocker = nullptr;
    if (world.LastPlacementBlockingObjectId != 0) {
        blocker = world.ObjectTableEntry(world.LastPlacementBlockingObjectId);
        if (blocker == nullptr) {
            for (XObject* candidate : world.WalkOrder) {
                if (candidate->ClockManagerIndex == world.LastPlacementBlockingObjectId) {
                    blocker = candidate;
                    break;
                }
            }
        }
    }
    auto* person = dynamic_cast<XPerson*>(me);
    if (person != nullptr && (flags & 2) != 0 && world.LastPlacementFailureCode == 0x0b) {
        auto* blockerPerson = dynamic_cast<XPerson*>(blocker);
        if (blockerPerson != nullptr &&
            RouteExecutor::MoveOutOfWay(world, blockerPerson,
                                        person->CurrentActionRecord != nullptr ? person->CurrentActionRecord->Threshold
                                                                               : 0))
            (*me)[ObjectData::PrimitiveResult] = 1;
    }
    if ((*me)[ObjectData::PrimitiveResult] == 0 && world.LastPlacementFailureCode == 1)
        (*me)[ObjectData::PrimitiveResult] = 2;
    (*me)[ObjectData::PrimitiveResultId] =
        blocker == nullptr ? static_cast<std::int16_t>(0) : blocker->ClockManagerIndex;
    return result;
}

SnapshotPrimitive::SlotProjection SnapshotPrimitive::ProjectSlot(SimulationWorld& world, XObject* me,
                                                                 XObject* stackObject, const RoutingSlotRequest& slot) {
    const bool snapTargetFlag = (slot.Flags & 0x800) != 0;
    std::int16_t direction = 0;
    if ((slot.Flags & 0x1000) == 0) {
        direction = (*me)[ObjectData::Direction];
    } else {
        const auto allowed = static_cast<std::uint8_t>(slot.Flags);
        int relativeDirection = 0;
        while (relativeDirection < 7 && (allowed & (1 << relativeDirection)) == 0) relativeDirection++;
        if (relativeDirection == 7) relativeDirection = 0;
        direction = static_cast<std::int16_t>((*stackObject)[ObjectData::Direction] + relativeDirection);
    }

    if (slot.SnapTargetSlot >= 0) {
        if ((world.Host == nullptr || !stackObject->FootprintSlots.empty()) &&
            static_cast<std::uint32_t>(slot.SnapTargetSlot) >=
                static_cast<std::uint32_t>(stackObject->FootprintSlots.size()))
            throw SimulationException(SimulationError::BadTargetSlotSpecifiedInRoutingSlot);
        return SlotProjection{stackObject, stackObject->Position, slot.SnapTargetSlot, snapTargetFlag, direction & 7};
    }

    return SlotProjection{nullptr,
                          LotGeometry::SlotPosition(stackObject->Position, (*stackObject)[ObjectData::Direction],
                                                    slot.X, slot.Y),
                          -1, snapTargetFlag, direction & 7};
}

}  // namespace SimsEngine::Simulation
