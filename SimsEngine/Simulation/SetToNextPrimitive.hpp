#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

class SetToNextPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static std::optional<std::int16_t> FirstFrameWord(StackFrame& frame);
    static XObject* ResolveStackObject(SimulationWorld& world, XObject* me, std::int16_t key);
    static PrimitiveResult LeadPart(const TreeContext& context, Variable target);
    static PrimitiveResult WalkPersons(SimulationWorld& world, Variable target);
    static PrimitiveResult WalkNextNeighborSlot(SimulationWorld& world, Variable target);
    static PrimitiveResult WalkNeighborIdTable(SimulationWorld& world, Variable target);
    static PrimitiveResult WalkOfType(const std::vector<XObject*>& order, int guid, Variable target);
    static PrimitiveResult WalkGuid(SimulationWorld& world, int guid, Variable target);
    static PrimitiveResult WalkIdTable(const std::vector<int>& table, Variable target);
    static PrimitiveResult WalkCareers(ISimulationCareerHost& host, Variable target);
    static PrimitiveResult WalkDefault(SimulationWorld& world, XObject* me, StackFrame& frame, Variable target, int mode);
    static PrimitiveResult WalkFamily(SimulationWorld& world, XObject* me, Variable target);
    static PrimitiveResult WalkTile(SimulationWorld& world, XObject* me, Variable target);
    static PrimitiveResult WalkNearTile(SimulationWorld& world, XObject* me, StackFrame& frame, std::uint8_t local, Variable target);
};

}  // namespace SimsEngine::Simulation
