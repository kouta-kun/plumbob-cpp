#include "SimsEngine/Simulation/ManageInventoryPrimitive.hpp"

#include <string>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/AvatarInventory.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult ManageInventoryPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    SimulationWorld& world = *context.World;
    XObject* meAsObject = context.Me;
    StackFrame& frame = *context.Frame;
    const auto flags = static_cast<std::uint16_t>(operand[2] | operand[3] << 8);
    auto& temporaries = meAsObject->Temporaries;
    const auto temporary = [&temporaries](int index) -> std::int16_t& {
        return temporaries.at(static_cast<std::size_t>(index));
    };

    auto* owner = dynamic_cast<XPerson*>(((flags >> 13) & 1) == 0
                                             ? meAsObject
                                             : world.ObjectByStackObject(meAsObject, temporary(4)));
    if (owner == nullptr) throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);

    const int rawTypeField = operand[4] | operand[5] << 8 | operand[6] << 16 | operand[7] << 24;
    const auto ResolveTypeField = [&]() -> int {
        if (rawTypeField != 0) return rawTypeField;
        XObject* stack = world.ObjectByStackObject(meAsObject, frame.StackObject);
        if (stack == nullptr)
            throw Base::InvalidOperationException(
                "Manage Inventory needs the stack object's type animation key, but object " +
                std::to_string(frame.StackObject) + " is not on the lot.");
        const auto typeRecord = stack->TypeRecord;
        if (typeRecord == nullptr)
            throw Base::InvalidOperationException("Manage Inventory needs the animation key of object " +
                                                  std::to_string(stack->Id) + "'s type, but it has no type record.");
        return typeRecord->AnimationKey != 0 ? typeRecord->AnimationKey : typeRecord->Key;
    };

    const std::int16_t neighborId = (*owner)[PersonData::NeighborId];
    const std::shared_ptr<AvatarInventory> inventory = world.NeighborInventory(neighborId);
    const auto one = static_cast<std::int16_t>(1);
    switch (operand[0]) {
        case 0: {
            const int typeField = ResolveTypeField();
            const std::int16_t count = (flags & 2) == 0 ? one : temporary((flags >> 2) & 3);
            if (!inventory->Add(operand[1], typeField, count)) return PrimitiveResult::False;
            break;
        }
        case 1: {
            const int typeField = ResolveTypeField();
            const std::int16_t count = (flags & 2) == 0 ? one : temporary((flags >> 2) & 3);
            if (!inventory->Remove(operand[1], typeField, count)) return PrimitiveResult::False;
            break;
        }
        case 2: {
            const std::int16_t count = (flags & 2) == 0 ? one : temporary((flags >> 2) & 3);
            if (!inventory->Adjust(temporary((flags >> 8) & 3), count)) return PrimitiveResult::False;
            break;
        }
        case 3: {
            const int typeField = ResolveTypeField();
            std::int16_t at = 0;
            const std::int16_t count = inventory->FindIndex(operand[1], typeField, at);
            if (count == 0) return PrimitiveResult::False;
            temporary((flags >> 5) & 3) = count;
            temporary((flags >> 11) & 3) = at;
            break;
        }
        case 4: {
            const int keyIndex = (flags >> 8) & 3;
            std::int16_t cursor = temporary(keyIndex);
            const int key2 = (flags & 1) == 0 ? 0 : ResolveTypeField();
            const std::int16_t count = inventory->FindNext(operand[1], cursor, key2);
            temporary((flags >> 5) & 3) = count;
            temporary((flags >> 11) & 3) = cursor;
            if (cursor == -1) return PrimitiveResult::False;
            break;
        }
        case 5:
        case 6: {
            const int key = operand[0] == 5 ? 1 : 3;
            const std::int16_t index = temporary(0);
            std::shared_ptr<NeighborState> target;
            if (index >= 1 && index <= static_cast<int>(world.NeighborWalkOrder.size()))
                target = world.NeighborWalkOrder[static_cast<std::size_t>(index - 1)];
            if (target == nullptr) target = world.Neighbors.GetValueOrDefault(index);
            if (target == nullptr) return PrimitiveResult::False;
            inventory->FilterOut(key);
            if (!inventory->Add(key, target->TypeRecordKey, 1)) return PrimitiveResult::False;
            break;
        }
        default:
            break;
    }

    inventory->MarkChanged();
    world.RaiseNeighborInventoryChanged(neighborId, *inventory);
    return PrimitiveResult::True;
}

}  // namespace SimsEngine::Simulation
