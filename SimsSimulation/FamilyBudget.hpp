#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Simulation/IFamilyBudget.hpp"

namespace SimsEngine::Simulation {
class SimulationWorld;
}

namespace SimsSimulation {

class FamilyBudget : public SimsEngine::Simulation::IFamilyBudget {
public:
    FamilyBudget(SimsEngine::Simulation::SimulationWorld& world, std::optional<SimsEngine::Formats::Family> family,
                 std::optional<std::uint16_t> familyChunkId);

    std::optional<std::uint16_t> FamilyChunkId() const { return familyChunkId_; }
    const std::optional<std::vector<int>>& RestrictedActivePersonKeys() const { return activePersonKeysOverride_; }
    const std::optional<SimsEngine::Formats::Family>& ActiveFamily() const { return family_; }
    void SetActiveFamily(std::optional<SimsEngine::Formats::Family> value);

    // A null or empty list lifts the restriction.
    void RestrictActivePersonKeys(const std::optional<std::vector<int>>& keys);

    int ReadFamilyBudget() override;
    void AlterFamilyBudget(int expenseType, int amount) override;
    void AdvanceBudgetDay() override;

private:
    static constexpr int BudgetModifiedNotice = 0xda;

    void SyncActivePersonKeys();
    void SaveCurrentBudgetDay();

    std::array<int, 9> expenseTotals_{};
    SimsEngine::Simulation::SimulationWorld& world_;
    std::optional<SimsEngine::Formats::Family> family_;
    std::optional<std::vector<int>> activePersonKeysOverride_;
    std::optional<std::uint16_t> familyChunkId_;
};

}  // namespace SimsSimulation
