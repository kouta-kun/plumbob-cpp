#pragma once

#include "SimsEngine/Simulation/ObjectPosition.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class LookTowardsPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::int16_t LookAtStackObject = 0;
    static constexpr std::int16_t Front = 1;
    static constexpr std::int16_t Towards = 2;
    static constexpr std::int16_t Away = 3;
    static constexpr int Busy = 2;
    static ObjectPosition Reflect(ObjectPosition me, ObjectPosition target);
    static std::vector<ObjectPosition> BuildFrontFollowPath(SimulationWorld& world, ObjectPosition current);
    static XPerson* Person(const TreeContext& context);
};

}  // namespace SimsEngine::Simulation
