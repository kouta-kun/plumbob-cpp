#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class CreateObjectInstancePrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::int16_t NoRoomConstraint = -5;
    static constexpr int NoFacing = -1;
    static void RunDynamicMultiTileCallback(SimulationWorld& world, XObject* created);
    static void JoinMultiTileChains(SimulationWorld& world, XObject* first, XObject* second);
};

}  // namespace SimsEngine::Simulation
