#include "SimsEngine/Simulation/SetToNextPrimitive.hpp"

#include <algorithm>
#include <string>

#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/Simulation/SimulationCareerHost.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

namespace {

// checked((short)value)
std::int16_t CheckedShort(int value) {
    if (value > 0x7fff || value < -0x8000)
        throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<std::int16_t>(value);
}

}  // namespace

std::optional<std::int16_t> SetToNextPrimitive::FirstFrameWord(StackFrame& frame) {
    if (!frame.Parameters.empty()) return frame.Parameters[0];
    if (!frame.Locals.empty()) return frame.Locals[0];
    return std::nullopt;
}

PrimitiveResult SetToNextPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    StackFrame& frame = *context.Frame;
    const std::uint8_t flags = operand[4];
    const DataOwner owner = (flags & 0x80) != 0 ? static_cast<DataOwner>(operand[5]) : DataOwner::StackObjectId;
    const std::int16_t data = (flags & 0x80) != 0 ? static_cast<std::int16_t>(operand[7]) : static_cast<std::int16_t>(0);
    const int mode = flags & 0x7f;
    const Variable target = Variables::Reference(context, owner, data);
    if (!target.IsShort()) throw SimulationException(SimulationError::ExpressionAttemptingToWriteInAReadOnlyArea);
    if (mode == 1) return WalkPersons(world, target);
    const int guid = operand[0] | operand[1] << 8 | operand[2] << 16 | operand[3] << 24;
    const auto CareerHost = [&world, mode]() -> ISimulationCareerHost& {
        return world.RequireCareerHost("Set to Next mode " + std::to_string(mode));
    };
    switch (mode) {
        case 3: return LeadPart(context, target);
        case 4: return WalkOfType(world.WalkOrder, guid, target);
        case 5: return WalkNextNeighborSlot(world, target);
        case 7: return WalkGuid(world, guid, target);
        case 8: return WalkTile(world, context.Me, target);
        case 9: return WalkNearTile(world, context.Me, frame, operand[6], target);
        case 10: return WalkCareers(CareerHost(), target);
        case 11:
            if (ISimulationHost* idHost = world.Host) return WalkIdTable(idHost->GlobalIdTable(), target);
            return WalkNeighborIdTable(world, target);
        case 12: return WalkFamily(world, context.Me, target);
        case 0:
        case 2:
        case 6: return WalkDefault(world, context.Me, frame, target, mode);
        default: throw SimulationException(SimulationError::SearchTypeIsInvalid);
    }
}

XObject* SetToNextPrimitive::ResolveStackObject(SimulationWorld& world, XObject* me, std::int16_t key) {
    if (key == 0) return nullptr;
    if (me != nullptr && me->HasRequestKey) {
        XObject* found = me->ObjectTableEntry(key);
        return found != nullptr ? found : world.ObjectTableEntry(key);
    }
    XObject* byTable = me != nullptr ? me->ObjectTableEntry(key) : nullptr;
    if (byTable == nullptr) byTable = world.ObjectTableEntry(key);
    if (byTable != nullptr && byTable->HasRequestKey) return byTable;
    XObject* synthetic = world.ObjectById(key);
    return synthetic != nullptr && !synthetic->HasRequestKey ? synthetic : byTable;
}

PrimitiveResult SetToNextPrimitive::LeadPart(const TreeContext& context, Variable target) {
    XObject* current = context.World->ObjectTableEntry(target.Short());
    if (current == nullptr) current = context.World->ObjectByStackObject(context.Me, target.Short());
    if (current != nullptr && current->Definition.at(static_cast<std::size_t>(Formats::ObjdField::MasterId)) != 0) {
        const std::int16_t linkedId = current->MultiTileNextId != 0 ? current->MultiTileNextId : current->MultiTileMasterId;
        XObject* lead = nullptr;
        if (linkedId != 0) {
            lead = context.World->ObjectById(linkedId);
            if (lead == nullptr) lead = context.World->ObjectTableEntry(linkedId);
        }
        if (lead != nullptr) {
            target.SetShort(lead->StackObjectKey());
            return PrimitiveResult::True;
        }
    }
    target.SetShort(0);
    return PrimitiveResult::False;
}

PrimitiveResult SetToNextPrimitive::WalkPersons(SimulationWorld& world, Variable target) {
    const std::int16_t current = target.Short();
    int start = 0;
    const std::vector<XObject*>& order = world.WalkOrder;
    const int count = static_cast<int>(order.size());
    if (current != 0) {
        int index = -1;
        for (int position = 0; position < count; position++) {
            if (order[static_cast<std::size_t>(position)]->StackObjectKey() == current) {
                index = position;
                break;
            }
        }
        if (index < 0 || dynamic_cast<XPerson*>(order[static_cast<std::size_t>(index)]) == nullptr) {
            target.SetShort(0);
            return PrimitiveResult::False;
        }
        start = index + 1;
    }

    for (int position = start; position < count; position++) {
        if (auto* person = dynamic_cast<XPerson*>(order[static_cast<std::size_t>(position)])) {
            target.SetShort(person->StackObjectKey());
            return PrimitiveResult::True;
        }
    }
    target.SetShort(0);
    return PrimitiveResult::False;
}

PrimitiveResult SetToNextPrimitive::WalkOfType(const std::vector<XObject*>& order, int guid, Variable target) {
    const std::int16_t current = target.Short();
    bool passedCurrent = current == 0;
    for (XObject* item : order) {
        if (item->TypeRecord == nullptr || item->TypeRecord->Key != guid) continue;
        if (!passedCurrent) {
            passedCurrent = item->StackObjectKey() == current;
            continue;
        }
        target.SetShort(item->StackObjectKey());
        return target.Short() != 0 ? PrimitiveResult::True : PrimitiveResult::False;
    }
    target.SetShort(0);
    return PrimitiveResult::False;
}

PrimitiveResult SetToNextPrimitive::WalkGuid(SimulationWorld& world, int guid, Variable target) {
    if (target.Short() < 0) {
        target.SetShort(0);
        return PrimitiveResult::False;
    }
    for (int slot = static_cast<int>(target.Short()) + 1; slot <= static_cast<int>(world.NeighborWalkOrder.size());
         slot++) {
        const auto& neighbor = world.NeighborWalkOrder[static_cast<std::size_t>(slot - 1)];
        if (neighbor == nullptr || neighbor->TypeRecordKey != guid) continue;
        target.SetShort(CheckedShort(slot));
        return PrimitiveResult::True;
    }
    target.SetShort(0);
    return PrimitiveResult::False;
}

PrimitiveResult SetToNextPrimitive::WalkNextNeighborSlot(SimulationWorld& world, Variable target) {
    if (target.Short() < 0) {
        target.SetShort(0);
        return PrimitiveResult::False;
    }
    for (int slot = static_cast<int>(target.Short()) + 1; slot <= static_cast<int>(world.NeighborWalkOrder.size());
         slot++) {
        if (world.NeighborWalkOrder[static_cast<std::size_t>(slot - 1)] == nullptr) continue;
        target.SetShort(CheckedShort(slot));
        return PrimitiveResult::True;
    }
    target.SetShort(0);
    return PrimitiveResult::False;
}

PrimitiveResult SetToNextPrimitive::WalkNeighborIdTable(SimulationWorld& world, Variable target) {
    const auto& neighbors = world.NeighborWalkOrder;
    const int count = static_cast<int>(neighbors.size());
    int startSlot = 1;
    if (target.Short() != 0) {
        if (target.Short() < 1 || target.Short() > count ||
            neighbors[static_cast<std::size_t>(target.Short() - 1)] == nullptr)
            return PrimitiveResult::False;
        startSlot = target.Short() + 1;
    }
    for (int slot = startSlot; slot <= count; slot++) {
        if (neighbors[static_cast<std::size_t>(slot - 1)] == nullptr) continue;
        target.SetShort(static_cast<std::int16_t>(slot));
        return PrimitiveResult::True;
    }
    return PrimitiveResult::False;
}

PrimitiveResult SetToNextPrimitive::WalkIdTable(const std::vector<int>& table, Variable target) {
    const int count = static_cast<int>(table.size());
    int index = 0;
    if (target.Short() != 0) {
        index = -1;
        for (int i = 0; i < count; i++) {
            if (table[static_cast<std::size_t>(i)] == target.Short()) {
                index = i + 1;
                break;
            }
        }
        if (index < 0) return PrimitiveResult::False;
    }
    if (index >= count) return PrimitiveResult::False;
    target.SetShort(static_cast<std::int16_t>(table[static_cast<std::size_t>(index)]));
    return PrimitiveResult::True;
}

PrimitiveResult SetToNextPrimitive::WalkCareers(ISimulationCareerHost& host, Variable target) {
    const std::vector<int> table = host.CareerTable();
    const int count = static_cast<int>(table.size());
    int index = -1;
    for (int i = 0; i < count; i++) {
        if (table[static_cast<std::size_t>(i)] == target.Short()) {
            index = i;
            break;
        }
    }
    const int next = index + 1;
    if (next >= count) return PrimitiveResult::False;
    target.SetShort(static_cast<std::int16_t>(table[static_cast<std::size_t>(next)]));
    return PrimitiveResult::True;
}

PrimitiveResult SetToNextPrimitive::WalkDefault(SimulationWorld& world, XObject* me, StackFrame& frame, Variable target,
                                                int mode) {
    const std::vector<XObject*>& order = world.WalkOrder;
    int next = 0;
    if (target.Short() != 0) {
        XObject* resolved = ResolveStackObject(world, me, target.Short());
        const int hint = world.SetToNextWalkHint;
        int current = -1;
        if (resolved != nullptr) {
            if (hint < static_cast<int>(order.size()) && order.at(static_cast<std::size_t>(hint)) == resolved) {
                current = hint;
            } else {
                const auto found = std::find(order.begin(), order.end(), resolved);
                if (found != order.end()) current = static_cast<int>(found - order.begin());
            }
        }
        if (current < 0) return PrimitiveResult::False;
        next = current + 1;
    }
    for (int i = next; i < static_cast<int>(order.size()); i++) {
        XObject* candidate = order[static_cast<std::size_t>(i)];
        bool take = false;
        if (mode == 0) {
            take = true;
        } else if (mode == 2) {
            take = candidate->Definition.at(static_cast<std::size_t>(Formats::ObjdField::Type)) != XPerson::PersonType;
        } else {
            const std::optional<std::int16_t> word = FirstFrameWord(frame);
            take = word && (*candidate)[ObjectData::Category] == *word;
        }
        if (take) {
            world.SetToNextWalkHint = i;
            target.SetShort(candidate->StackObjectKey());
            return PrimitiveResult::True;
        }
    }
    return PrimitiveResult::False;
}

PrimitiveResult SetToNextPrimitive::WalkFamily(SimulationWorld& world, XObject* me, Variable target) {
    if (target.Short() == 0) return PrimitiveResult::False;
    auto* reference = dynamic_cast<XPerson*>(ResolveStackObject(world, me, target.Short()));
    if (reference == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
    const std::int16_t family = (*reference)[PersonData::FamilyNumber];
    const std::vector<XObject*>& order = world.WalkOrder;
    const auto position = std::find(order.begin(), order.end(), static_cast<XObject*>(reference));
    if (position == order.end()) return PrimitiveResult::False;
    const std::size_t found = static_cast<std::size_t>(position - order.begin());
    for (std::size_t step = 1; step < order.size(); step++) {
        XObject* candidate = order[(found + step) % order.size()];
        auto* person = dynamic_cast<XPerson*>(candidate);
        if (person != nullptr && (*person)[PersonData::FamilyNumber] == family) {
            target.SetShort(candidate->StackObjectKey());
            return PrimitiveResult::True;
        }
    }
    return PrimitiveResult::False;
}

PrimitiveResult SetToNextPrimitive::WalkTile(SimulationWorld& world, XObject* me, Variable target) {
    if (target.Short() == 0) return PrimitiveResult::False;
    XObject* current = ResolveStackObject(world, me, target.Short());
    if (current == nullptr || !SimulationWorld::BurnSourceOnLot(current)) return PrimitiveResult::False;
    const auto tileX = static_cast<std::int8_t>(current->Position.X >> 4);
    const auto tileY = static_cast<std::int8_t>(current->Position.Y >> 4);
    const auto level = static_cast<std::int8_t>(current->Position.Height);
    XObject* first = nullptr;
    bool seenCurrent = false;
    for (XObject* item : world.ObjectsAtTile(tileX, tileY, level)) {
        if (first == nullptr) first = item;
        if (seenCurrent) {
            target.SetShort(item->StackObjectKey());
            return PrimitiveResult::True;
        }
        if (item == current || item->StackObjectKey() == target.Short()) seenCurrent = true;
    }
    if (seenCurrent && first != nullptr) {
        target.SetShort(first->StackObjectKey());
        return PrimitiveResult::True;
    }
    return PrimitiveResult::False;
}

PrimitiveResult SetToNextPrimitive::WalkNearTile(SimulationWorld& world, XObject* me, StackFrame& frame,
                                                 std::uint8_t local, Variable target) {
    if (local >= frame.Locals.size()) throw SimulationException(SimulationError::StackNumberOutOfRange);
    XObject* anchor = ResolveStackObject(world, me, frame.Locals[local]);
    if (anchor == nullptr)
        throw SimulationException(SimulationError::ReferenceToTreeParameterWhenNoParameterExists);
    const int baseX = anchor->Position.X >> 4;
    const int baseY = anchor->Position.Y >> 4;
    const std::int16_t room = anchor->RoomWord84();
    XObject* runner = ResolveStackObject(world, me, target.Short());
    std::int8_t stepX = 0;
    std::int8_t stepY = 0;
    bool first = false;
    if (runner == nullptr) {
        stepX = 1;
        stepY = 0;
        first = true;
    } else {
        stepX = static_cast<std::int8_t>((runner->Position.X >> 4) - baseX);
        stepY = static_cast<std::int8_t>((runner->Position.Y >> 4) - baseY);
        first = false;
    }
    const int size = LotGeometry::LotDimension;
    while (true) {
        if (!first) {
            if (stepX > 0) {
                stepX = 0;
                stepY = 1;
            } else if (stepX < 0) {
                stepX = 0;
                stepY = -1;
            } else if (stepY > 0) {
                stepX = -1;
                stepY = 0;
            } else {
                return PrimitiveResult::False;
            }
        }
        first = false;
        const auto tileX = static_cast<std::uint8_t>(baseX + stepX);
        const auto tileY = static_cast<std::uint8_t>(baseY + stepY);
        if (tileX > 127 || tileY > 127 || tileX >= size || tileY >= size) continue;
        const int value = world.TileValueAt(tileX, tileY, static_cast<std::uint8_t>(anchor->Position.Height));
        if (value <= 0) continue;
        XObject* entry = me->ObjectTableEntry(static_cast<std::int16_t>(value));
        if (entry == nullptr) entry = world.ObjectTableEntry(static_cast<std::int16_t>(value));
        if (entry == nullptr || entry->RoomWord84() != room) continue;
        target.SetShort(entry->StackObjectKey());
        return PrimitiveResult::True;
    }
}

}  // namespace SimsEngine::Simulation
