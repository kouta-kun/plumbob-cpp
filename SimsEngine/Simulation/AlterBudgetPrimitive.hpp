#pragma once

#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"

namespace SimsEngine::Simulation {

class AlterBudgetPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context, Base::ByteSpan operand);

private:
    static constexpr std::uint8_t JustTest = 1;
    static constexpr std::uint8_t Negate = 2;
    static constexpr std::uint8_t MaximumExpenseType = 8;
    static DataOwner Owner(std::uint8_t scope, std::uint8_t owner);
};

}  // namespace SimsEngine::Simulation
