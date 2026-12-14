#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Simulation/TreeStack.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

class GosubFoundActionPrimitive {
public:
    static PrimitiveResult Execute(const TreeContext& context);

private:
    static constexpr int FoundActionPriority = 2;
    static std::optional<FoundAction> FindKey(const std::vector<FoundAction>& table, std::int16_t key);
    static XPerson* Person(const TreeContext& context);
};

}  // namespace SimsEngine::Simulation
