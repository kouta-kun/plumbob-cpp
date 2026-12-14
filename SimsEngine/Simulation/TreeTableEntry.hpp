#pragma once

// TreeTable.cs. TreeTable.hpp already holds ITreeTable (from TreeStack.cs), so these live here.

#include "SimsEngine/Formats/InteractionTable.hpp"
#include "SimsEngine/Simulation/SimulationFwd.hpp"

namespace SimsEngine::Simulation {

class TreeTableEntry {
public:
    std::uint16_t ActionTree = 0;
    std::uint16_t GuardTree = 0;
    std::uint32_t Flags = 0;
    int TtaIndex = 0;
    std::uint32_t AttenuationCode = 0;
    float AttenuationValue = 0;
    std::uint32_t AutonomyThreshold = 0;
    int JoiningIndex = 0;
    std::vector<Formats::MotiveAdvertisement> Motives;
    std::optional<std::string> Name;

    static TreeTableEntry FromInteraction(const Formats::Interaction& interaction);
    Formats::Interaction ToInteraction() const;
};

class TreeTable {
public:
    static std::shared_ptr<const Formats::InteractionTable> ApplyOverrides(
        std::uint32_t guid, const std::shared_ptr<const Formats::InteractionTable>& table);
};

}  // namespace SimsEngine::Simulation
