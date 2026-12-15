#include "SimsEngine/Simulation/CreateObjectInstancePrimitive.hpp"

#include <algorithm>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult CreateObjectInstancePrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* me = context.Me;
    StackFrame& frame = *context.Frame;
    ISimulationHost* host = world.Host;
    const bool native = world.ObjectFactory || host == nullptr;
    const std::uint8_t mode = operand[4];
    const std::uint8_t flags = operand[5];
    XObject* tableStackObject = me->ObjectTableEntry(frame.StackObject);

    int guidKey = 0;
    if ((flags & 4) == 0) {
        guidKey = operand[0] | operand[1] << 8 | operand[2] << 16 | operand[3] << 24;
    } else {
        guidKey = world.StackObjectCreateKey(frame.StackObject);
        if (guidKey == 0) return PrimitiveResult::False;
    }

    const ObjectPosition position = me->Position;
    int level = position.Height;
    std::int16_t room = NoRoomConstraint;
    XObject* relativeTo = nullptr;
    int method = 0;
    int facing = NoFacing;
    int x = 0;
    int y = 0;
    switch (mode) {
        case 0: {
            const auto offset = LotGeometry::FootprintOffset((*me)[ObjectData::Direction]);
            x = position.X + offset.first;
            y = position.Y + offset.second;
            break;
        }
        case 1:
            x = position.X;
            y = position.Y;
            relativeTo = me;
            break;
        case 2:
            x = position.X;
            y = position.Y;
            relativeTo = me;
            break;
        case 3: {
            if (tableStackObject == nullptr) return PrimitiveResult::False;
            const auto offset = LotGeometry::FootprintOffset((*tableStackObject)[ObjectData::Direction]);
            x = tableStackObject->Position.X + offset.first;
            y = tableStackObject->Position.Y + offset.second;
            level = tableStackObject->Position.Height;
            room = tableStackObject->RoomWord84();
            break;
        }
        case 4: {
            if (tableStackObject == nullptr) return PrimitiveResult::False;
            x = tableStackObject->Position.X;
            y = tableStackObject->Position.Y;
            level = tableStackObject->Position.Height;
            room = tableStackObject->RoomWord84();
            relativeTo = tableStackObject;
            break;
        }
        case 5:
            x = position.X;
            y = position.Y;
            break;
        case 6:
            x = -16;
            y = -16;
            level = 1;
            break;
        case 7: {
            if (frame.Parameters.empty()) throw SimulationException(SimulationError::StackNumberOutOfRange);
            XObject* parameterObject = me->ObjectTableEntry(frame.Parameters[0]);
            if (parameterObject == nullptr) return PrimitiveResult::False;
            x = parameterObject->Position.X;
            y = parameterObject->Position.Y;
            level = parameterObject->Position.Height;
            break;
        }
        case 8: {
            const auto index = static_cast<std::int8_t>(operand[6]);
            if (index < 0 || index >= static_cast<int>(frame.Locals.size()))
                throw SimulationException(SimulationError::StackNumberOutOfRange);
            XObject* target = me->ObjectTableEntry(frame.Locals[static_cast<std::size_t>(index)]);
            if (target == nullptr) return PrimitiveResult::False;
            x = target->Position.X;
            y = target->Position.Y;
            level = target->Position.Height;
            break;
        }
        case 9: {
            const std::int16_t step = Variables::Get(
                context, DataOwner::Local, static_cast<std::int16_t>(static_cast<std::int8_t>(operand[6])));
            const std::int16_t direction = (*me)[ObjectData::Direction];
            int ox = 0;
            int oy = 0;
            switch (((direction + step) % 8) & 7) {
                case 0: oy = -16; break;
                case 2: ox = 16; break;
                case 4: oy = 16; break;
                case 6: ox = -16; break;
                default: break;
            }
            x = position.X + ox;
            y = position.Y + oy;
            facing = (direction + 4 + step) % 8;
            break;
        }
        case 10:
            x = position.X;
            y = position.Y;
            relativeTo = me;
            method = 2;
            break;
        case 0xb:
            x = position.X;
            y = position.Y;
            relativeTo = me;
            method = 3;
            break;
        case 0xc:
        case 0xd:
        case 0xe: {
            if (tableStackObject == nullptr) return PrimitiveResult::False;
            x = tableStackObject->Position.X;
            y = tableStackObject->Position.Y;
            level = tableStackObject->Position.Height;
            room = tableStackObject->RoomWord84();
            relativeTo = tableStackObject;
            method = mode - 10;
            break;
        }
        default:
            x = 0;
            y = 0;
            break;
    }

    const bool inMyHand = mode == 2;
    const bool place = mode != 2 && mode != 6;
    const int tileX = x >> 4;
    const int tileY = y >> 4;
    const auto tileHasObject = [&](std::optional<int> key) {
        return native ? world.TileHasObject(tileX, tileY, level, key) : host->TileHasObject(tileX, tileY, level, key);
    };
    if (((flags & 1) != 0 || (!native && (flags & 2) != 0)) && !inMyHand && tileHasObject(guidKey))
        return PrimitiveResult::False;
    if ((flags & 8) != 0 && !inMyHand && tileHasObject(std::nullopt)) return PrimitiveResult::False;
    if (place) {
        const int lotSize = LotGeometry::LotDimension;
        if (tileX <= 0 || tileY <= 0 || tileX >= lotSize - 1 || tileY >= lotSize - 1) return PrimitiveResult::False;
    }
    if ((flags & 0x40) != 0) {
        room = NoRoomConstraint;
        facing = NoFacing;
    }
    if (place && room != NoRoomConstraint &&
        (native ? world.RoomAtTile(tileX, tileY, level) != room : host->RoomAtTile(tileX, tileY, level) != room))
        return PrimitiveResult::False;
    if (facing != NoFacing && (native ? !world.FacingClear(tileX, tileY, level, facing)
                                      : !host->FacingClear(tileX, tileY, level, facing)))
        return PrimitiveResult::False;

    std::optional<std::vector<XObject*>> createdGroup;
    if (native && world.ObjectGroupFactory) createdGroup = world.ObjectGroupFactory(guidKey);
    if (createdGroup && createdGroup->empty()) return PrimitiveResult::False;
    XObject* created = nullptr;
    if (createdGroup)
        created = (*createdGroup)[0];
    else if (world.ObjectFactory)
        created = world.ObjectFactory(guidKey);
    else if (host != nullptr)
        created = host->CreateObjectInstance(guidKey);
    if (created == nullptr) return PrimitiveResult::False;
    if (!createdGroup) {
        world.Add(created);
        auto* createdPerson = dynamic_cast<XPerson*>(created);
        if (native && createdPerson != nullptr) {
            world.InitializeCreatedPerson(createdPerson);
            world.InitializeCreatedObject(createdPerson);
            world.InitializeCreatedPerson(createdPerson);
            if (!world.NeighborInteractionManagerTypeKeys.empty() &&
                std::all_of(world.WalkOrder.begin(), world.WalkOrder.end(), [](XObject* item) {
                    return dynamic_cast<XPerson*>(item) == nullptr || item->TypeRecord != nullptr;
                })) {
                world.RefreshNeighborInteractionManager();
            }
        } else if (native) {
            world.InitializeCreatedObject(created);
        } else {
            world.ClockManager.SetTickEnabled(created, true);
        }
    }
    world.SetObjectPosition(created, ObjectPosition{x, y, level});

    if (created->Definition.at(static_cast<std::size_t>(Formats::ObjdField::Type)) == XPerson::PersonType) {
        if (auto* person = dynamic_cast<XPerson*>(created)) {
            if (host != nullptr) host->InitCreatedPerson(person);
        }
    }

    if (inMyHand) {
        (*created)[ObjectData::Direction] = static_cast<std::int16_t>((*me)[ObjectData::Direction] & 7);
    } else if ((flags & 0x20) != 0 && tableStackObject != nullptr) {
        if (dynamic_cast<XPerson*>(created) != nullptr) {
            (*created)[ObjectData::Direction] = (*tableStackObject)[ObjectData::Direction];
        } else if (createdGroup) {
            world.FaceCreatedObject(created, *createdGroup,
                                    static_cast<std::int16_t>((*tableStackObject)[ObjectData::Direction] & 6));
            if (host != nullptr) host->RotateCreatedObject(created);
        } else {
            (*created)[ObjectData::Direction] =
                static_cast<std::int16_t>((*tableStackObject)[ObjectData::Direction] & 6);
            if (host != nullptr) host->RotateCreatedObject(created);
        }
    }

    const auto masterId = static_cast<std::size_t>(Formats::ObjdField::MasterId);
    if (created->Definition.at(masterId) != 0 &&
        (SimulationWorld::HasFunction(created, 8) || (!native && SimulationWorld::HasFunction(me, 8)))) {
        x = (x & ~7) | 8;
        y = (y & ~7) | 8;
        if (!inMyHand) world.SetObjectPosition(created, ObjectPosition{x, y, level});
    }

    const auto discard = [&] {
        if (host != nullptr) host->DiscardObject(created);
        if (!createdGroup)
            world.Remove(created->Id);
        else
            world.RemoveCreatedObjectGroup(created);
    };

    if (place) {
        const ObjectPosition at{x, y, level};
        const bool canPlace = !native ? host->CanPlaceCreated(created, at, relativeTo, method)
                              : relativeTo != nullptr
                                  ? world.CanPlaceRelativeObject(created, at, relativeTo, method)
                                  : world.CanPlaceCreatedObject(created, at, nullptr, context.Stack);
        if (world.CaptureExecutionTrace) {
            const std::optional<std::string> location = world.CurrentExecutionLocation();
            world.ObjectCreationTrace.push_back(ObjectCreationDiagnostic{
                me->Id, created->Id, guidKey, mode, flags, location, at,
                relativeTo != nullptr ? relativeTo->ClockManagerIndex : static_cast<std::int16_t>(0), canPlace});
        }
        if (!canPlace) {
            discard();
            return PrimitiveResult::False;
        }
        if (native && relativeTo != nullptr) {
            if (method + 1 > 0x7fff)
                throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
            world.PlaceObject(created, at, context.Stack, relativeTo, static_cast<std::int16_t>(method + 1));
        } else if (native) {
            world.PlaceObject(created, at, context.Stack);
        } else {
            host->PlaceCreated(created, at, relativeTo, method);
        }

        if (native && created->Definition.at(masterId) != 0 && SimulationWorld::HasFunction(created, 8))
            RunDynamicMultiTileCallback(world, created);
    } else if (world.CaptureExecutionTrace) {
        const std::optional<std::string> location = world.CurrentExecutionLocation();
        world.ObjectCreationTrace.push_back(ObjectCreationDiagnostic{
            me->Id, created->Id, guidKey, mode, flags, location, ObjectPosition{x, y, level},
            relativeTo != nullptr ? relativeTo->ClockManagerIndex : static_cast<std::int16_t>(0), std::nullopt});
    }

    if (inMyHand && !world.PlaceCreatedObjectInHand(me, created)) {
        discard();
        return PrimitiveResult::False;
    }

    if ((flags & 4) != 0) {
        auto* arrived = dynamic_cast<XPerson*>(created);
        if (arrived != nullptr && (*arrived)[PersonData::PersonType] != 0) {
            if (native)
                world.ArriveCreatedPerson(arrived);
            else if (host != nullptr)
                host->ArriveCreatedPerson(arrived);
        }
    }

    if ((flags & 2) != 0 && (flags & 0x10) != 0)
        throw SimulationException(SimulationError::MoreThanOnePassingValueSpecified);
    std::shared_ptr<TreeStack> createdStack;
    if ((flags & 2) != 0 || (flags & 0x10) != 0)
        createdStack = world.SavedExecutionStacks.GetValueOrDefault(created->Id);
    if (createdStack != nullptr && !createdStack->Frames.empty()) {
        std::shared_ptr<StackFrame> targetFrame = createdStack->Frames[0];
        for (const auto& candidate : createdStack->Frames) {
            if (candidate->TreeId != -1) {
                targetFrame = candidate;
                break;
            }
        }
        const std::int16_t passedValue = (flags & 2) != 0 ? me->StackObjectKey() : me->Temporaries.at(0);
        if (!targetFrame->Parameters.empty())
            targetFrame->Parameters[0] = passedValue;
        else if (!targetFrame->Locals.empty())
            targetFrame->Locals[0] = passedValue;
        if ((flags & 2) != 0) {
            targetFrame->StackObject = frame.StackObject;
            createdStack->Frames[0]->StackObject = frame.StackObject;
        }
        TreeRunner::SaveFrames(created, *createdStack);
    } else if ((flags & 2) != 0 && !frame.Parameters.empty()) {
        TreeStack* stack = context.Stack;
        if (stack == nullptr)
            throw Base::InvalidOperationException(
                "Create Object flag 0x02 needs the active tree stack to update its first frame's stack-object field.");
        frame.Parameters[0] = me->StackObjectKey();
        if (!stack->Frames.empty()) stack->Frames[0]->StackObject = me->StackObjectKey();
    } else if ((flags & 0x10) != 0 && !frame.Parameters.empty()) {
        frame.Parameters[0] = me->Temporaries.at(0);
    }

    frame.StackObject = created->StackObjectKey();
    return PrimitiveResult::True;
}

void CreateObjectInstancePrimitive::RunDynamicMultiTileCallback(SimulationWorld& world, XObject* created) {
    std::optional<int> typeKey;
    if (created->TypeRecord != nullptr) typeKey = created->TypeRecord->Key;
    if (typeKey) {
        for (std::int16_t dir = 0; dir < 8; dir += 2) {
            const auto [ox, oy] = LotGeometry::FootprintOffset(dir);
            const int adjTileX = (created->Position.X + ox) >> 4;
            const int adjTileY = (created->Position.Y + oy) >> 4;
            for (XObject* other : world.WalkOrder) {
                if (other == created || other->TypeRecord == nullptr || other->TypeRecord->Key != *typeKey) continue;
                if (other->Position.Height != created->Position.Height || (other->Position.X >> 4) != adjTileX ||
                    (other->Position.Y >> 4) != adjTileY)
                    continue;
                JoinMultiTileChains(world, other, created);
            }
        }
    }

    const std::vector<XObject*> members = world.MultiTileMembers(created);
    Base::HashSet<std::int16_t> memberSet;
    for (const XObject* m : members) memberSet.Add(m->Id);
    for (XObject* member : members) {
        const std::int16_t tree = SimulationWorld::FunctionTreeId(member, 8);
        if (tree == 0 || member->TypeRecord == nullptr) continue;
        const std::shared_ptr<const ITreeTable> scope = member->TypeRecord->BehaviorScope;
        if (scope == nullptr) continue;
        int mask = 0;
        for (int step = 0; step < 8; step++) {
            const auto [ox, oy] = LotGeometry::FootprintOffset(
                static_cast<std::int16_t>(((*member)[ObjectData::Direction] + step) % 8));
            const int checkTileX = (member->Position.X + ox) >> 4;
            const int checkTileY = (member->Position.Y + oy) >> 4;
            if (std::any_of(world.WalkOrder.begin(), world.WalkOrder.end(), [&](const XObject* other) {
                    return memberSet.Contains(other->Id) && other->Position.Height == member->Position.Height &&
                           (other->Position.X >> 4) == checkTileX && (other->Position.Y >> 4) == checkTileY;
                })) {
                mask |= 1 << step;
            }
        }
        const std::array<std::int16_t, 4> parameters{static_cast<std::int16_t>(mask), 0, 0, 0};
        TreeRunner::RunWithParameters(world, member, scope, tree, 0, parameters);
    }
}

void CreateObjectInstancePrimitive::JoinMultiTileChains(SimulationWorld& world, XObject* first, XObject* second) {
    const auto lead = [&world](XObject* item) {
        if (item->MultiTileMasterId == 0) return item;
        XObject* master = world.ObjectById(item->MultiTileMasterId);
        return master != nullptr ? master : item;
    };
    XObject* lead1 = lead(first);
    XObject* lead2 = lead(second);
    if (lead1 == lead2) return;

    XObject* tail = first;
    Base::HashSet<std::int16_t> visited;
    while (tail->MultiTileNextId != 0 && visited.Add(tail->Id)) {
        XObject* next = world.ObjectById(tail->MultiTileNextId);
        if (next == nullptr) break;
        tail = next;
    }
    tail->MultiTileNextId = lead2->Id;

    XObject* current = lead2;
    visited.Clear();
    while (current != nullptr && visited.Add(current->Id)) {
        current->MultiTileMasterId = lead1->Id;
        current = current->MultiTileNextId == 0 ? nullptr : world.ObjectById(current->MultiTileNextId);
    }
}

}  // namespace SimsEngine::Simulation
