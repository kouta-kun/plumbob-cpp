#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Simulation/MenuTextSources.hpp"

namespace SimsEngine::Simulation {
class SimulationWorld;
}

namespace SimsSimulation {

class MenuTextSources : public SimsEngine::Simulation::ISimulationMenuTextSources {
public:
    // The neighborhood file must outlive this object.
    MenuTextSources(SimsEngine::Simulation::SimulationWorld& world, std::optional<std::vector<std::string>> fameTitles,
                    const SimsEngine::Formats::IffFile* neighborhood, std::uint8_t language)
        : world_(world), fameTitles_(std::move(fameTitles)), neighborhood_(neighborhood), language_(language) {}

    static MenuTextSources Load(SimsEngine::Simulation::SimulationWorld& world, const std::string& gameRoot,
                                std::uint8_t language, const SimsEngine::Formats::IffFile* neighborhood = nullptr);

    std::optional<std::string> FamilyName(int familyNumber) override;
    std::optional<int> FamilyAssets(int familyNumber) override;
    std::optional<std::string> FameTitle(int level) override;

private:
    struct Found {
        const SimsEngine::Formats::IffChunk* Chunk;
        SimsEngine::Formats::Family Family;
    };
    std::optional<Found> Find(int familyNumber) const;

    SimsEngine::Simulation::SimulationWorld& world_;
    std::optional<std::vector<std::string>> fameTitles_;
    const SimsEngine::Formats::IffFile* neighborhood_;
    std::uint8_t language_;
};

}  // namespace SimsSimulation
