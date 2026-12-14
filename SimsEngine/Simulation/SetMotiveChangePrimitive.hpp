#pragma once

#include "SimsEngine/Simulation/Labels.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

struct MotiveChange {
    Simulation::Motive Motive{};
    float Rate = 0;
    float Target = 0;
    friend bool operator==(const MotiveChange&, const MotiveChange&) = default;
};

class SetMotiveChangePrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static const float RateScale;
    static std::int16_t Data(Base::ByteSpan operand, int at);
    static XPerson* Person(const TreeContext& context);
};

}  // namespace SimsEngine::Simulation
