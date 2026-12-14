#pragma once

#include "SimsEngine/Simulation/Labels.hpp"
#include "SimsEngine/Simulation/ObjectPosition.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class GetDirectionToPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);
    static std::int16_t DirectionBetween(ObjectPosition self, ObjectPosition other);

private:
    static constexpr std::int16_t ObjectIdData = static_cast<std::int16_t>(ObjectData::ObjectId);
};

}  // namespace SimsEngine::Simulation
