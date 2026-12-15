#include "SimsEngine/Simulation/LookTowardsPrimitive.hpp"

#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/RouteExecutor.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult LookTowardsPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const auto mode = static_cast<std::int16_t>(operand[0] | operand[1] << 8);
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    XPerson* person = Person(context);
    if (mode == LookAtStackObject) {
        const std::int16_t target = frame.StackObject;
        (*person)[PersonData::HeadSeekObject] = target;
        (*person)[PersonData::HeadSeekState] = static_cast<std::int16_t>(target != 0 ? 1 : 0);
        (*person)[PersonData::HeadSeekFinishAction] = 0;
        (*person)[PersonData::HeadSeekLimitAction] = 1;
        (*person)[PersonData::HeadSeekTimeout] = 0;
        return PrimitiveResult::True;
    }
    if (mode != Front && mode != Towards && mode != Away)
        throw SimulationException(SimulationError::BadParameterInLookTowardsPrimitive);
    ISimulationHost* host = world.Host;

    if (!frame.Waiting()) {
        if ((*person)[PersonData::Sitting] != 0) return PrimitiveResult::False;
        std::optional<ObjectPosition> point;
        if (mode == Front) {
            (*me)[ObjectData::RoutePreference] = 0;
        } else {
            XObject* target = world.ObjectByStackObject(me, frame.StackObject);
            if (target == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
            point = mode == Away ? Reflect(me->Position, target->Position) : target->Position;
        }
        if (host == nullptr) {
            person->LastLookTowardsPoint = point;
            const std::vector<ObjectPosition> followPoints =
                mode == Front ? BuildFrontFollowPath(world, me->Position)
                              : std::vector<ObjectPosition>{me->Position, me->Position,
                                                            ObjectPosition{point.value().X, point.value().Y,
                                                                           me->Position.Height}};
            return RouteExecutor::BeginLookTowardsFollow(world, person, frame, followPoints);
        }
        host->TurnTowards(me, point);
        frame.SetWaiting(true);
    }

    if (host == nullptr) {
        if (!person->NativeRoute || !person->NativeRoute->LookTowardsFollow ||
            person->NativeRoute->OwnerFrame.get() != &frame)
            return PrimitiveResult::True;
        return RouteExecutor::Continue(world, person, frame, context.Stack);
    }
    int status = host->TurnStatus(me);
    if (status == 0) status = 1;
    if (status != Busy && !host->TryStartTurn(me)) status = Busy;
    return status == Busy ? PrimitiveResult::Stop : PrimitiveResult::True;
}

ObjectPosition LookTowardsPrimitive::Reflect(ObjectPosition me, ObjectPosition target) {
    return ObjectPosition{2 * me.X - target.X, 2 * me.Y - target.Y, target.Height};
}

std::vector<ObjectPosition> LookTowardsPrimitive::BuildFrontFollowPath(SimulationWorld& world, ObjectPosition current) {
    const int orientation = world.LotTransformParameter & 3;
    const ObjectPosition rotated = LotGeometry::TransformSearchCenter(current, orientation);
    const ObjectPosition offset{rotated.X + 16, rotated.Y + 16, rotated.Height};
    ObjectPosition front = LotGeometry::TransformSearchCenter(offset, (4 - orientation) & 3);
    front.Height = current.Height;
    return {current, current, front};
}

XPerson* LookTowardsPrimitive::Person(const TreeContext& context) {
    if (auto* person = dynamic_cast<XPerson*>(context.Me)) return person;
    throw Base::InvalidOperationException("Object " + std::to_string(context.Me->Id) +
                                          " is not a person; FUN_0045cd1f runs for persons only.");
}

}  // namespace SimsEngine::Simulation
