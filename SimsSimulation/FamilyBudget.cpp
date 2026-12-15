#include "SimsSimulation/FamilyBudget.hpp"

#include <algorithm>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Formats/SimulationState.hpp"
#include "SimsEngine/Simulation/Labels.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"

namespace SimsSimulation {

using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;

FamilyBudget::FamilyBudget(SimulationWorld& world, std::optional<Family> family, std::optional<std::uint16_t> familyChunkId)
    : world_(world), familyChunkId_(familyChunkId) {
    SetActiveFamily(std::move(family));
    if (family_) {
        world_[SimulationGlobal::BudgetMod10000] = static_cast<std::int16_t>(family_->Budget() % 10000);
        world_[SimulationGlobal::BudgetDiv10000] = static_cast<std::int16_t>(family_->Budget() / 10000);
    }
    if (const auto saved = world_.SavedSimulationState; saved && !saved->BudgetDays().empty()) {
        const auto& values = saved->BudgetDays()[0].Values;
        for (std::size_t index = 0; index < std::min<std::size_t>(8, values.size()); index++) expenseTotals_[index] = values[index];
    }
    if (const auto saved = world_.SavedSimulationState; saved && saved->Version() >= 0x26 && saved->BudgetDays().size() != 6)
        SaveCurrentBudgetDay();
}

void FamilyBudget::SetActiveFamily(std::optional<Family> value) {
    family_ = std::move(value);
    SyncActivePersonKeys();
}

void FamilyBudget::RestrictActivePersonKeys(const std::optional<std::vector<int>>& keys) {
    activePersonKeysOverride_ = keys && !keys->empty() ? keys : std::nullopt;
    SyncActivePersonKeys();
}

void FamilyBudget::SyncActivePersonKeys() {
    world_.ActivePersonRecordKeys.clear();
    world_.ActivePersonManagerPresent = family_.has_value();
    if (!world_.ActivePersonManagerPresent) return;
    if (activePersonKeysOverride_ && !activePersonKeysOverride_->empty()) {
        world_.ActivePersonRecordKeys.insert(world_.ActivePersonRecordKeys.end(), activePersonKeysOverride_->begin(),
                                             activePersonKeysOverride_->end());
    } else {
        for (const auto member : family_->Members()) world_.ActivePersonRecordKeys.push_back(static_cast<int>(member));
    }
}

int FamilyBudget::ReadFamilyBudget() {
    if (world_[SimulationGlobal::SimlessBuildMode] == 1) return 999999;
    return family_ ? family_->Budget() : 0;
}

void FamilyBudget::AlterFamilyBudget(int expenseType, int amount) {
    if (static_cast<unsigned>(expenseType) >= expenseTotals_.size()) throw Base::ArgumentOutOfRangeException("expenseType");
    if (world_[SimulationGlobal::SimlessBuildMode] == 1 || !family_) return;
    family_ = family_->WithBudget(static_cast<int>(static_cast<std::uint32_t>(family_->Budget()) - static_cast<std::uint32_t>(amount)));
    expenseTotals_[static_cast<std::size_t>(expenseType)] = static_cast<int>(
        static_cast<std::uint32_t>(expenseTotals_[static_cast<std::size_t>(expenseType)]) + static_cast<std::uint32_t>(amount));
    SaveCurrentBudgetDay();
    world_[SimulationGlobal::BudgetMod10000] = static_cast<std::int16_t>(family_->Budget() % 10000);
    world_[SimulationGlobal::BudgetDiv10000] = static_cast<std::int16_t>(family_->Budget() / 10000);
    world_.DispatchNotice(BudgetModifiedNotice, family_->Budget());
}

void FamilyBudget::AdvanceBudgetDay() {
    const auto saved = world_.SavedSimulationState;
    if (!saved) return;
    std::vector<BudgetDay> days(6);
    days[0] = BudgetDay{true, std::vector<std::int32_t>(8)};
    for (std::size_t index = 1; index < days.size(); index++) {
        if (index - 1 < saved->BudgetDays().size()) days[index] = saved->BudgetDays()[index - 1];
        else if (index == 1) days[index] = BudgetDay{true, std::vector<std::int32_t>(expenseTotals_.begin(), expenseTotals_.begin() + 8)};
        else days[index] = BudgetDay{true, std::vector<std::int32_t>(8)};
    }
    expenseTotals_.fill(0);
    world_.ReplaceSavedBudgetDays(days);
}

void FamilyBudget::SaveCurrentBudgetDay() {
    const auto saved = world_.SavedSimulationState;
    if (!saved) return;
    std::vector<BudgetDay> days(6);
    days[0] = BudgetDay{true, std::vector<std::int32_t>(expenseTotals_.begin(), expenseTotals_.begin() + 8)};
    for (std::size_t index = 1; index < days.size(); index++)
        days[index] = index < saved->BudgetDays().size() ? saved->BudgetDays()[index] : BudgetDay{true, std::vector<std::int32_t>(8)};
    world_.ReplaceSavedBudgetDays(days);
}

}  // namespace SimsSimulation
