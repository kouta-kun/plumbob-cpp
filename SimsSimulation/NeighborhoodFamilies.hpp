#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "Base/Collections.hpp"
#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Simulation/INeighborhoodFamilies.hpp"

namespace SimsEngine::Simulation {
class SimulationWorld;
}

namespace SimsSimulation {

class NeighborhoodFamilies : public SimsEngine::Simulation::INeighborhoodFamilies {
public:
    // The neighborhood file must outlive this object.
    NeighborhoodFamilies(SimsEngine::Simulation::SimulationWorld& world, const SimsEngine::Formats::IffFile* neighborhood,
                         std::optional<std::uint16_t> activeChunkId)
        : world_(world), neighborhood_(neighborhood), activeChunkId_(activeChunkId) {}

    const Base::Dictionary<std::uint16_t, SimsEngine::Formats::Family>& Changed() const { return changed_; }

    bool HasMember(std::int16_t familyNumber, int guid) override;
    std::int16_t ActiveFamilyNumber() override;
    bool Exists(std::int16_t familyNumber) override { return Find(familyNumber).has_value(); }
    void RemoveMember(std::int16_t familyNumber, int guid) override;
    void AddMember(std::int16_t familyNumber, int guid) override;
    std::int16_t HouseNumberForMember(int guid) override;
    int HouseNumber(std::int16_t familyNumber) override;
    std::uint32_t Flags(std::int16_t familyNumber) override;
    std::vector<int> MemberGuids(std::int16_t familyNumber) override;

private:
    SimsEngine::Formats::Family Require(std::int16_t familyNumber);
    void Store(std::int16_t familyNumber, SimsEngine::Formats::Family family);
    std::optional<SimsEngine::Formats::Family> Find(std::int16_t familyNumber);

    SimsEngine::Simulation::SimulationWorld& world_;
    const SimsEngine::Formats::IffFile* neighborhood_;
    std::optional<std::uint16_t> activeChunkId_;
    Base::Dictionary<std::uint16_t, SimsEngine::Formats::Family> changed_;
    Base::Dictionary<std::uint16_t, SimsEngine::Formats::Family> loaded_;
};

}  // namespace SimsSimulation
