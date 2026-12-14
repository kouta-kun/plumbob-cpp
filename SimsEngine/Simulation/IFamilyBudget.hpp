#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class IFamilyBudget {
public:
    virtual ~IFamilyBudget() = default;
    virtual int ReadFamilyBudget() = 0;
    virtual void AlterFamilyBudget(int expenseType, int amount) = 0;
    virtual void AdvanceBudgetDay() = 0;
};

}  // namespace SimsEngine::Simulation
