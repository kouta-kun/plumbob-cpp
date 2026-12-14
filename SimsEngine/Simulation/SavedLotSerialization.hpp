#pragma once

#include "SimsEngine/Simulation/SimulationFwd.hpp"
#include "SimsEngine/Formats/ObjectState.hpp"
#include "SimsEngine/Formats/ObjectTypeTable.hpp"

namespace SimsEngine::Simulation {

struct SavedObjectClass {
    Formats::ObjectClass Class{};
    bool Placeholder = false;
    friend bool operator==(const SavedObjectClass&, const SavedObjectClass&) = default;
};

// Rolls back on destruction unless committed (C# IDisposable).
class SavedObjectTypeRegistrationScope {
public:
    using TypeMap = Base::Dictionary<std::int16_t, Formats::ObjectTypeEntry>;
    using ClassMap = Base::Dictionary<std::int16_t, SavedObjectClass>;
    using GuidMap = Base::Dictionary<std::int16_t, std::uint32_t>;
    using ScopeMap = Base::Dictionary<std::int16_t, std::shared_ptr<const ITreeTable>>;

    SavedObjectTypeRegistrationScope(SimulationWorld& world, TypeMap types, ClassMap classes, GuidMap typeGuids,
                                     ScopeMap scopes);
    ~SavedObjectTypeRegistrationScope() { Dispose(); }
    SavedObjectTypeRegistrationScope(const SavedObjectTypeRegistrationScope&) = delete;
    SavedObjectTypeRegistrationScope& operator=(const SavedObjectTypeRegistrationScope&) = delete;

    TypeMap Types;
    ClassMap Classes;
    GuidMap TypeGuids;
    ScopeMap Scopes;
    void Commit();
    void Dispose();

private:
    SimulationWorld* world_;
    bool committed_ = false;
    bool disposed_ = false;
};

}  // namespace SimsEngine::Simulation
