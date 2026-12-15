#include "SimsEngine/Simulation/RelationshipPrimitive.hpp"

#include "SimsEngine/Simulation/RelationshipTable.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult RelationshipPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const std::uint8_t index = operand[0];
    const std::uint8_t mode = operand[1];
    const std::uint8_t flags = operand[2];
    const std::uint8_t localIndex = operand[3];
    const auto variableOwner = static_cast<DataOwner>(operand[4]);
    const auto data = static_cast<std::int16_t>(operand[6] | operand[7] << 8);
    const bool noGrow = (flags & 1) != 0;
    const bool write = (flags & 4) != 0;
    if (mode > 3) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);

    if ((flags & 2) != 0) {
        const NeighborRecordPair records = NeighborRecords(context, mode, localIndex);
        return Relate(context, records.Record->Relationships, records.Target->Id, index, noGrow, write, variableOwner,
                      data, records.Record, records.Target);
    }
    SimulationWorld& world = *context.World;
    XObject* a = nullptr;
    XObject* b = nullptr;
    switch (mode) {
        case 0:
            a = context.Me;
            b = world.ClockManager.ObjectAt(context.Frame->StackObject);
            break;
        case 1:
            a = world.ClockManager.ObjectAt(context.Frame->StackObject);
            b = context.Me;
            break;
        case 2: {
            const std::int16_t local = Local(context, localIndex);
            b = world.ClockManager.ObjectAt(local);
            a = world.ClockManager.ObjectAt(context.Frame->StackObject);
            break;
        }
        default: {
            const std::int16_t local = Local(context, localIndex);
            a = world.ClockManager.ObjectAt(local);
            b = world.ClockManager.ObjectAt(context.Frame->StackObject);
            break;
        }
    }
    if (a == nullptr || b == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    if (RelationshipOperands::IsPersonType(a) && RelationshipOperands::IsPersonType(b)) {
        NeighborState* neighbor =
            ResolveNeighborSlot(world, (*RelationshipOperands::Person(a))[PersonData::NeighborId]);
        if (neighbor == nullptr) throw SimulationException(SimulationError::NeighborNotFound);
        const std::int16_t targetIndex = (*RelationshipOperands::Person(b))[PersonData::NeighborId];
        NeighborState* targetNeighbor = nullptr;
        if (write) {
            targetNeighbor = ResolveNeighborSlot(world, targetIndex);
            if (targetNeighbor == nullptr) throw SimulationException(SimulationError::NeighborNotFound);
        }
        return Relate(context, neighbor->Relationships, targetIndex, index, noGrow, write, variableOwner, data,
                      neighbor, targetNeighbor);
    }
    return Relate(context, a->Relationships, b->Id, index, noGrow, write, variableOwner, data);
}

NeighborState* RelationshipPrimitive::ResolveNeighborSlot(SimulationWorld& world, std::int16_t key) {
    if (key >= 1 && key <= static_cast<int>(world.NeighborWalkOrder.size()))
        return world.NeighborWalkOrder[static_cast<std::size_t>(key - 1)].get();
    return world.Neighbors.GetValueOrDefault(key).get();
}

NeighborRecordPair RelationshipPrimitive::NeighborRecords(const TreeContext& context, std::uint8_t mode,
                                                          std::uint8_t localIndex) {
    SimulationWorld& world = *context.World;
    const std::int16_t stackId = context.Frame->StackObject;
    NeighborState* a = nullptr;
    NeighborState* b = nullptr;
    switch (mode) {
        case 0: {
            XPerson* me = RelationshipOperands::Person(context.Me);
            a = ResolveNeighborSlot(world, (*me)[PersonData::NeighborId]);
            b = ResolveNeighborSlot(world, stackId);
            break;
        }
        case 1: {
            XPerson* me = RelationshipOperands::Person(context.Me);
            a = ResolveNeighborSlot(world, stackId);
            b = ResolveNeighborSlot(world, (*me)[PersonData::NeighborId]);
            break;
        }
        case 2: {
            a = ResolveNeighborSlot(world, stackId);
            b = ResolveNeighborSlot(world, Local(context, localIndex));
            break;
        }
        default: {
            a = ResolveNeighborSlot(world, Local(context, localIndex));
            b = ResolveNeighborSlot(world, stackId);
            break;
        }
    }
    if (a == nullptr || b == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    return NeighborRecordPair{a, b};
}

PrimitiveResult RelationshipPrimitive::Relate(const TreeContext& context, RelationshipTable& table,
                                              std::int16_t target, int index, bool noGrow, bool write,
                                              DataOwner variableOwner, std::int16_t data, NeighborState* sourceNeighbor,
                                              NeighborState* targetNeighbor) {
    if (write && sourceNeighbor != nullptr && targetNeighbor != nullptr)
        context.World->MarkRelationshipsChanged(*sourceNeighbor, *targetNeighbor);
    if (table.Count(target) <= index) {
        if (noGrow) return PrimitiveResult::False;
        table.Resize(target, index + 1);
        if (table.Count(target) <= index) return PrimitiveResult::True;
    }
    const Variable variable = Variables::Reference(context, variableOwner, data);
    if (write) {
        table.Set(target, index, variable.Value());
        return PrimitiveResult::True;
    }
    if (!variable.IsShort()) throw SimulationException(SimulationError::ExpressionAttemptingToWriteInAReadOnlyArea);
    variable.SetShort(static_cast<std::int16_t>(table.Get(target, index)));
    return PrimitiveResult::True;
}

std::int16_t RelationshipPrimitive::Local(const TreeContext& context, std::uint8_t index) {
    if (index < context.Frame->Locals.size()) return context.Frame->Locals[index];
    throw SimulationException(SimulationError::LocalOutOfRange);
}

}  // namespace SimsEngine::Simulation
