#pragma once

#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

struct NeighborRecordPair {
    NeighborState* Record = nullptr;
    NeighborState* Target = nullptr;
};

class RelationshipPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static NeighborState* ResolveNeighborSlot(SimulationWorld& world, std::int16_t key);
    static NeighborRecordPair NeighborRecords(const TreeContext& context, std::uint8_t mode, std::uint8_t localIndex);
    static PrimitiveResult Relate(const TreeContext& context, RelationshipTable& table, std::int16_t target, int index, bool noGrow, bool write,
                                  DataOwner variableOwner, std::int16_t data, NeighborState* sourceNeighbor = nullptr,
                                  NeighborState* targetNeighbor = nullptr);
    static std::int16_t Local(const TreeContext& context, std::uint8_t index);
};

}  // namespace SimsEngine::Simulation
