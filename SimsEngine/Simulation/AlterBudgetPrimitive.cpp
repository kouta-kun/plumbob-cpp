#include "SimsEngine/Simulation/AlterBudgetPrimitive.hpp"

#include "SimsEngine/Simulation/IFamilyBudget.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/Variables.hpp"

namespace SimsEngine::Simulation {

PrimitiveResult AlterBudgetPrimitive::Execute(const TreeContext& context, Base::ByteSpan operand) {
    const DataOwner owner = Owner(operand[0], operand[1]);
    const auto data = static_cast<std::int16_t>(operand[2] | operand[3] << 8);
    const std::uint8_t flags = operand[4];
    const std::uint8_t expenseType = operand[6];
    if (expenseType > MaximumExpenseType) throw SimulationException(SimulationError::BadExpenseTypeSpecified);
    const std::int16_t value = Variables::Get(context, owner, data);
    const int amount = (flags & Negate) != 0 ? -static_cast<int>(value) : value;
    IFamilyBudget& budget = context.World->RequireFamilyBudget();
    const int funds = budget.ReadFamilyBudget();
    if (amount >= 0 && funds < amount) return PrimitiveResult::False;
    if ((flags & JustTest) == 0) budget.AlterFamilyBudget(expenseType, amount);
    return PrimitiveResult::True;
}

DataOwner AlterBudgetPrimitive::Owner(std::uint8_t scope, std::uint8_t owner) {
    switch (scope) {
        case 0: return DataOwner::Literal;
        case 1: return DataOwner::Parameter;
        case 2: return DataOwner::Local;
        default: return static_cast<DataOwner>(owner);
    }
}

}  // namespace SimsEngine::Simulation
