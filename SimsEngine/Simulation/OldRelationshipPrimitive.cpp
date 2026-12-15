#include "SimsEngine/Simulation/OldRelationshipPrimitive.hpp"

#include "SimsEngine/Simulation/RelationshipTable.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult OldRelationshipPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const bool write = operand[0] != 0;
    const auto index = static_cast<std::int8_t>(operand[1]);
    const auto parameterIndex = static_cast<std::int8_t>(operand[2]);
    const auto mode = static_cast<std::int8_t>(operand[3]);
    const std::uint8_t flags = operand[4];
    if (mode < 0 || mode > 3) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);

    if ((flags & 2) != 0) {
        const NeighborRecordPair records = NeighborRecords(context, mode);
        return Relate(context, records.Record->Relationships, records.Target->Id, index, (flags & 1) != 0, write,
                      parameterIndex, records.Record, records.Target);
    }
    SimulationWorld& world = *context.World;
    XObject* stackObject = context.StackObject();
    XObject* a = nullptr;
    XObject* b = nullptr;
    switch (mode) {
        case 0:
            a = context.Me;
            b = stackObject;
            break;
        case 1:
            a = stackObject;
            b = context.Me;
            break;
        case 2:
            a = stackObject;
            b = world.ObjectById(FirstParameter(context));
            break;
        default:
            a = world.ObjectById(FirstParameter(context));
            b = stackObject;
            break;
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
        return Relate(context, neighbor->Relationships, targetIndex, index, (flags & 1) != 0, write, parameterIndex,
                      neighbor, targetNeighbor);
    }
    return Relate(context, a->Relationships, b->Id, index, (flags & 1) != 0, write, parameterIndex);
}

NeighborState* OldRelationshipPrimitive::ResolveNeighborSlot(SimulationWorld& world, std::int16_t key) {
    if (key >= 1 && key <= static_cast<int>(world.NeighborWalkOrder.size()))
        return world.NeighborWalkOrder[static_cast<std::size_t>(key - 1)].get();
    return world.Neighbors.GetValueOrDefault(key).get();
}

NeighborRecordPair OldRelationshipPrimitive::NeighborRecords(const TreeContext& context, std::int8_t mode) {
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
        case 2:
            a = ResolveNeighborSlot(world, stackId);
            b = ResolveNeighborSlot(world, FirstParameter(context));
            break;
        default:
            a = ResolveNeighborSlot(world, FirstParameter(context));
            b = ResolveNeighborSlot(world, stackId);
            break;
    }
    if (a == nullptr || b == nullptr) throw SimulationException(SimulationError::NoStackObjectPresentWhenRequired);
    return NeighborRecordPair{a, b};
}

PrimitiveResult OldRelationshipPrimitive::Relate(const TreeContext& context, RelationshipTable& table,
                                                 std::int16_t target, int index, bool noGrow, bool write,
                                                 int parameterIndex, NeighborState* sourceNeighbor,
                                                 NeighborState* targetNeighbor) {
    if (write && sourceNeighbor != nullptr && targetNeighbor != nullptr)
        context.World->MarkRelationshipsChanged(*sourceNeighbor, *targetNeighbor);
    if (table.Count(target) <= index) {
        if (noGrow) return PrimitiveResult::False;
        table.Resize(target, index + 1);
        if (table.Count(target) <= index) return PrimitiveResult::True;
    }
    std::vector<std::int16_t>& parameters = context.Frame->Parameters;
    if (parameterIndex < 0 || parameterIndex >= static_cast<int>(parameters.size()))
        throw SimulationException(SimulationError::StackNumberOutOfRange);
    if (write)
        table.Set(target, index, parameters[static_cast<std::size_t>(parameterIndex)]);
    else
        parameters[static_cast<std::size_t>(parameterIndex)] = static_cast<std::int16_t>(table.Get(target, index));
    return PrimitiveResult::True;
}

std::int16_t OldRelationshipPrimitive::FirstParameter(const TreeContext& context) {
    if (static_cast<int>(context.Frame->Parameters.size()) > ParameterZero)
        return context.Frame->Parameters[ParameterZero];
    throw SimulationException(SimulationError::ReferenceToTreeParameterWhenNoParameterExists);
}

}  // namespace SimsEngine::Simulation
