#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class InteractionTestEvaluator {
public:
    static constexpr int Evaluated = 4;
    static constexpr int Passed = 8;
    static constexpr int Hidden = 16;
    static void Evaluate(SimulationWorld& world, XPerson* person,
                         const std::vector<std::shared_ptr<ActionQueueSlot>>& actions, bool autonomy);

private:
    static void EvaluateOne(SimulationWorld& world, XPerson* person, ActionQueueSlot& action, bool autonomy);
};

}  // namespace SimsEngine::Simulation
