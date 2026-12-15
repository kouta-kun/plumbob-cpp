#include "SimsEngine/Simulation/RelationshipTable.hpp"

#include <algorithm>
#include <limits>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Simulation/Names.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {

int RelationshipTable::Count(std::int16_t target) const {
    const auto* values = entries_.Find(target);
    return values ? static_cast<int>(values->size()) : 0;
}

void RelationshipTable::Resize(std::int16_t target, int count) {
    if (!entries_.ContainsKey(target)) entries_.Add(target, {});
    entries_.Find(target)->resize(static_cast<std::size_t>(count), 0);
}

int RelationshipTable::Get(std::int16_t target, int index) { return Entry(target, index)[index]; }

void RelationshipTable::Set(std::int16_t target, int index, int value) { Entry(target, index)[index] = value; }

Base::Dictionary<int, std::vector<int>> RelationshipTable::Snapshot() const {
    Base::Dictionary<int, std::vector<int>> result;
    for (const auto& [target, values] : entries_) result.Add(target, values);
    return result;
}

std::vector<std::optional<Formats::ObjectRelationship>> RelationshipTable::WriteSavedEntries(
    const std::vector<std::optional<Formats::ObjectRelationship>>& original) const {
    std::vector<std::int16_t> remaining;
    for (const auto& [target, values] : entries_) remaining.push_back(target);
    std::vector<std::optional<Formats::ObjectRelationship>> result;
    result.reserve(original.size());
    for (const auto& entry : original) {
        if (!entry) {
            result.emplace_back(std::nullopt);
            continue;
        }
        if (entry->Value0x0C < std::numeric_limits<std::int16_t>::min() ||
            entry->Value0x0C > std::numeric_limits<std::int16_t>::max())
            throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
        const auto target = static_cast<std::int16_t>(entry->Value0x0C);
        if (const auto* values = entries_.Find(target))
            result.emplace_back(Formats::ObjectRelationship{target, *values});
        else
            result.emplace_back(std::nullopt);
        std::erase(remaining, target);
    }
    std::ranges::sort(remaining);
    for (const auto target : remaining)
        result.emplace_back(Formats::ObjectRelationship{target, *entries_.Find(target)});
    return result;
}

std::vector<int>& RelationshipTable::Entry(std::int16_t target, int index) {
    auto* values = entries_.Find(target);
    if (!values || index < 0 || index >= static_cast<int>(values->size()))
        throw SimulationException(SimulationError::DataNumberOutOfRange);
    return *values;
}

NeighborState* RelationshipOperands::Neighbor(SimulationWorld& world, std::int16_t index) {
    if (index < 1) return nullptr;
    const auto* found = world.Neighbors.Find(index);
    return found ? found->get() : nullptr;
}

XPerson* RelationshipOperands::Person(XObject* item) {
    if (auto* person = dynamic_cast<XPerson*>(item)) return person;
    throw SimulationException(SimulationError::ObjectReferredToMustBeAPerson);
}

bool RelationshipOperands::IsPersonType(const XObject* item) {
    return item->Definition.at(DefinitionTypeField) == XPerson::PersonType;
}

}  // namespace SimsEngine::Simulation
