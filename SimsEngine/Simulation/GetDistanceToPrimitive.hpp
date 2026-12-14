#pragma once

#include "SimsEngine/Simulation/Labels.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class GetDistanceToPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);
    static double DistanceBetween(XObject* self, XObject* other);

private:
    static constexpr int TemporaryCount = 8;
    static constexpr std::int16_t ObjectIdData = static_cast<std::int16_t>(ObjectData::ObjectId);
    static std::int16_t Ftol16(double value);
};

}  // namespace SimsEngine::Simulation
