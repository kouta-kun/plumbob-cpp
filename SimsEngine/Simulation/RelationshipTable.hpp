#pragma once

#include "SimsEngine/Formats/ObjectState.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class RelationshipTable {
public:
    int Count(std::int16_t target) const;
    void Resize(std::int16_t target, int count);
    int Get(std::int16_t target, int index);
    void Set(std::int16_t target, int index, int value);
    bool RemoveTarget(std::int16_t target) { return entries_.Remove(target); }
    Base::Dictionary<int, std::vector<int>> Snapshot() const;
    std::vector<std::optional<Formats::ObjectRelationship>> WriteSavedEntries(
        const std::vector<std::optional<Formats::ObjectRelationship>>& original) const;

private:
    std::vector<int>& Entry(std::int16_t target, int index);

    Base::Dictionary<std::int16_t, std::vector<int>> entries_;
};

class RelationshipOperands {
public:
    static NeighborState* Neighbor(SimulationWorld& world, std::int16_t index);
    static XPerson* Person(XObject* item);
    static bool IsPersonType(const XObject* item);

private:
    static constexpr int DefinitionTypeField = 9;
};

}  // namespace SimsEngine::Simulation
