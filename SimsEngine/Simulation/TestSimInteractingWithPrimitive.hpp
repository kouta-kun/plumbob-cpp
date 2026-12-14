#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class TestSimInteractingWithPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::uint8_t OtherPersonMode = 1;
    static std::vector<XObject*> OtherPerson(const TreeContext& context, Base::ByteSpan operand);
    static XPerson* Person(const TreeContext& context);
};

}  // namespace SimsEngine::Simulation
