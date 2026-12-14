#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

struct InteractionScopeEntry {
    int Value = 0;
    int Mode = 0;
    int Result = 0;
    friend bool operator==(const InteractionScopeEntry&, const InteractionScopeEntry&) = default;
};

class InteractionScopeTable {
public:
    using Resolver = std::function<std::shared_ptr<AvatarInventory>()>;

    std::vector<std::shared_ptr<TypeRecord>> AvatarObjects;

    explicit InteractionScopeTable(std::vector<InteractionScopeEntry> entries);
    explicit InteractionScopeTable(std::shared_ptr<AvatarInventory> backing);
    explicit InteractionScopeTable(Resolver backingResolver);
    bool IsBackedBy(const AvatarInventory& backing) const;
    bool TryBindResolver(Resolver backingResolver);
    int Count() const;
    std::shared_ptr<InteractionScopeTable> Clone() const;
    bool HasVisitorInventoryEntry(int animationKey) const;
    int CountValue(int value) const;
    bool TryFindNext(int value, std::int16_t& cursor, int mode, std::uint16_t& result) const;
    bool TryGet(std::int16_t index, InteractionScopeEntry& entry) const;
    void RemoveEntriesWithKey(int key);
    void RemoveEntriesWithDifferentKey(int key) { RemoveEntriesWithKey(key); }
    bool AddOrIncrement(int key, int mode, int delta);
    bool TryAdvance(std::int16_t index, std::int16_t delta);

private:
    std::shared_ptr<AvatarInventory> Backing() const;

    std::vector<InteractionScopeEntry> entries_;
    std::shared_ptr<AvatarInventory> backing_;
    Resolver backingResolver_;
};

}  // namespace SimsEngine::Simulation
