#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Base/Collections.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"

namespace SimsEngine::Simulation {
class SimulationWorld;
}

namespace SimsSimulation {

struct Neighborhoods {
    static constexpr int Maximum = 99;

    // The C# keeps this in an AsyncLocal with a process-wide fallback; here a thread-local override does the same.
    static int Current();
    static void SetCurrent(int value);

    static std::string DirectoryName(int number);
    static std::string UserData(const std::string& profile);
    static void LoadScriptVariables(SimsEngine::Simulation::SimulationWorld& world, const std::optional<std::string>& neighborhoodPath);
    static void LoadScriptVariables(SimsEngine::Simulation::SimulationWorld& world,
                                    const SimsEngine::Formats::IffFile* loadedNeighborhood,
                                    const std::optional<std::string>& neighborhoodPath);
    static std::string StorageSlot(const std::string& slot, int number);
    static bool IsReservedSlot(const std::string& slot);
    static std::vector<int> Installed(const std::string& profile);
    static Base::HashSet<int> ReadDeleted(const std::string& profile);
    static void WriteDeleted(const std::string& profile, const std::vector<int>& deleted);
    static std::vector<int> Visible(const std::string& profile, const std::optional<std::string>& gameRoot);
    static std::optional<int> Number(const std::optional<std::string>& name);
    static void ForgetZoning();
    static std::vector<SimsEngine::Simulation::StateClassEntry> StateClasses(const std::string& userData);
    static bool IsCommunityLot(const std::string& userData, std::int16_t house);
    static std::optional<int> ComputeExportZodiac(const std::vector<std::int16_t>* data);
};

}  // namespace SimsSimulation
