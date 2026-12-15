#include "SimsEngine/Simulation/FindLocationForPrimitive.hpp"

#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/FanSeasons.hpp"
#include "SimsEngine/Simulation/FanSeasonsLocations.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult FindLocationForPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    ISimulationHost* host = world.Host;
    const bool native = world.LotRoomMaps.Count() != 0 || host == nullptr;
    const auto Host = [&]() -> ISimulationHost& { return host != nullptr ? *host : world.RequireHost(); };
    XObject* stackObject = world.ObjectByStackObject(me, frame.StackObject);
    if (stackObject == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    const std::uint8_t flags = operand[2];
    const std::uint8_t mode = operand[0];

    XObject* target = nullptr;
    int x = 16;
    int y = 16;
    int height = 1;
    if ((flags & 1) != 0) {
        const std::uint8_t local = operand[1];
        if (local >= frame.Locals.size()) throw SimulationException(SimulationError::LocalOutOfRange);
        target = world.ObjectByStackObject(me, frame.Locals[local]);
        if (target == nullptr) target = world.ObjectById(frame.Locals[local]);
        if (target == nullptr) throw SimulationException(SimulationError::CouldNotFindObjectReference);
        x = target->Position.X;
        y = target->Position.Y;
        height = target->Position.Height;
    }

    if (world.FanSeasons != nullptr && FanSeasonsLocations::Handles(mode))
        return FanSeasonsLocations::Find(world, stackObject, mode, target, context.Stack) ? PrimitiveResult::True
                                                                                          : PrimitiveResult::False;

    const auto masterId = static_cast<std::size_t>(Formats::ObjdField::MasterId);
    switch (mode) {
        case 1:
            if (native) {
                if (stackObject->Definition.at(masterId) != 0 &&
                    (stackObject->RuntimeClass == Formats::ObjectClass::MultiTileObject ||
                     stackObject->RuntimeClass == Formats::ObjectClass::Portal) &&
                    (SimulationWorld::HasFunction(stackObject, 8) || SimulationWorld::HasFunction(me, 8)))
                    world.DetachMultiTilePart(stackObject);
                for (XObject* member : world.MultiTileMembers(stackObject)) world.BeginObjectRemoval(member, 1);
                if (auto* removedPerson = dynamic_cast<XPerson*>(stackObject))
                    world.RefreshPersonPlacementCallbacksAfterMovement(removedPerson);
                return PrimitiveResult::True;
            }
            if (stackObject->Definition.at(masterId) != 0 &&
                (SimulationWorld::HasFunction(stackObject, 8) || SimulationWorld::HasFunction(me, 8)))
                Host().AlignMultitileParts(stackObject);
            Host().FinalizePlacement(stackObject);
            return PrimitiveResult::True;
        case 2: {
            XObject* place = target != nullptr ? target : me;
            const int steps =
                ((((*place)[ObjectData::Direction] + 5) % 8 - (*stackObject)[ObjectData::Direction] + 8) % 8) / 2;
            const ObjectPosition at = place->Position;
            if (native) {
                world.RotateObjectForPlacement(stackObject, steps);
                if (!world.CanPlaceObject(stackObject, at, context.Stack)) return PrimitiveResult::False;
                world.PlaceObject(stackObject, at, context.Stack);
                if (auto* placedPerson = dynamic_cast<XPerson*>(stackObject))
                    world.RefreshPersonPlacementCallbacksAfterMovement(placedPerson);
                return PrimitiveResult::True;
            }
            Host().RotateForPlacement(stackObject, steps);
            if (!Host().CanPlaceAt(stackObject, at)) return PrimitiveResult::False;
            Host().PlaceAt(stackObject, at);
            Host().FinalizePlacement(stackObject);
            return PrimitiveResult::True;
        }
        case 3:
        case 4: {
            if (target == nullptr) throw SimulationException(SimulationError::StartObjectRequired);
            std::int16_t direction = (*target)[ObjectData::Direction];
            if (mode == 4) direction = static_cast<std::int16_t>((direction + 2) % 8);
            const FindLocationParams parameters = SearchParameters(x, y, height, direction, flags, false, true);
            if (native) {
                ObjectPosition nativeFound{};
                if (!world.FindLocation(stackObject, parameters, nativeFound, context.Stack))
                    return PrimitiveResult::False;
                const ObjectPosition nativeAt{nativeFound.X, nativeFound.Y, height};
                if (!world.CanPlaceObject(stackObject, nativeAt, context.Stack)) return PrimitiveResult::False;
                world.PlaceObject(stackObject, nativeAt, context.Stack);
                if (auto* placedPerson = dynamic_cast<XPerson*>(stackObject))
                    world.RefreshPersonPlacementCallbacksAfterMovement(placedPerson);
                return PrimitiveResult::True;
            }
            ObjectPosition found{};
            if (!Host().FindLocation(stackObject, parameters, found)) return PrimitiveResult::False;
            const ObjectPosition at{found.X, found.Y, height};
            if (!Host().CanPlaceAt(stackObject, at)) return PrimitiveResult::False;
            Host().PlaceAt(stackObject, at);
            Host().FinalizePlacement(stackObject);
            return PrimitiveResult::True;
        }
        default: {
            FindLocationParams parameters =
                SearchParameters(x, y, height, -1, flags, mode == 5, target != nullptr);
            if (native) {
                ObjectPosition nativePosition{};
                bool nativeFound = false;
                for (int attempt = 0; attempt < 2; attempt++) {
                    if (world.FindLocation(stackObject, parameters, nativePosition, context.Stack)) {
                        nativeFound = true;
                        break;
                    }
                    parameters.ContinueFlag = 0;
                }
                if (!nativeFound) return PrimitiveResult::False;
                const ObjectPosition nativeAt{nativePosition.X, nativePosition.Y, height};
                if (!world.CanPlaceObject(stackObject, nativeAt, context.Stack)) return PrimitiveResult::False;
                world.PlaceObject(stackObject, nativeAt, context.Stack);
                if (auto* placedPerson = dynamic_cast<XPerson*>(stackObject))
                    world.RefreshPersonPlacementCallbacksAfterMovement(placedPerson);
                return PrimitiveResult::True;
            }
            ObjectPosition at{};
            bool found = false;
            for (int attempt = 0; attempt < 2; attempt++) {
                ObjectPosition next{};
                if (Host().FindLocation(stackObject, parameters, next)) {
                    at = ObjectPosition{next.X, next.Y, height};
                    found = true;
                    break;
                }
                parameters.ContinueFlag = 0;
            }
            if (!found) return PrimitiveResult::False;
            if (!Host().CanPlaceAt(stackObject, at)) return PrimitiveResult::False;
            Host().PlaceAt(stackObject, at);
            Host().FinishLocationSearch(stackObject);
            Host().FinalizePlacement(stackObject);
            return PrimitiveResult::True;
        }
    }
}

FindLocationParams FindLocationForPrimitive::SearchParameters(int x, int y, int height, std::int16_t direction,
                                                              std::uint8_t flags, bool randomizeCenter,
                                                              bool hasTarget) {
    FindLocationParams parameters;
    parameters.CenterX = x;
    parameters.CenterY = y;
    parameters.Height = height;
    parameters.Direction = direction;
    parameters.FlagB = static_cast<std::uint8_t>(((~flags) >> 1) & 1);
    parameters.FlagC = static_cast<std::uint8_t>((flags >> 2) & 1);
    parameters.RandomizeCenter = randomizeCenter;
    parameters.HasTarget = hasTarget;
    return parameters;
}

}  // namespace SimsEngine::Simulation
