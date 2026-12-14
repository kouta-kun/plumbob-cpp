#pragma once

#include "SimsEngine/Simulation/RelationshipPrimitive.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class OldRelationshipPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr int ParameterZero = 0;
    static NeighborState* ResolveNeighborSlot(SimulationWorld& world, std::int16_t key);
    static NeighborRecordPair NeighborRecords(const TreeContext& context, std::int8_t mode);
    static PrimitiveResult Relate(const TreeContext& context, RelationshipTable& table, std::int16_t target, int index, bool noGrow, bool write,
                                  int parameterIndex, NeighborState* sourceNeighbor = nullptr,
                                  NeighborState* targetNeighbor = nullptr);
    static std::int16_t FirstParameter(const TreeContext& context);
};

}  // namespace SimsEngine::Simulation
