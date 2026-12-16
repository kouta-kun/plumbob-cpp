// The C++ half of BootstrapDump.cs.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "SimsEngine/Formats/Family.hpp"
#include "SimsSimulation/WorldBootstrap.hpp"

using namespace SimsEngine;
using namespace SimsEngine::Simulation;
using namespace SimsSimulation;

void DumpSimState(const std::string& stage, SimulationWorld& world);

void DumpBootstrap(const std::string& game) {
    const auto userData = std::filesystem::path(game) / "UserData";
    std::vector<std::string> houses;
    for (const auto& entry : std::filesystem::directory_iterator(userData / "Houses")) {
        const auto name = entry.path().filename().string();
        if (name.starts_with("House") && name.ends_with(".iff")) houses.push_back(entry.path().string());
    }
    std::sort(houses.begin(), houses.end());
    const auto join = [](const auto& values) {
        std::string text;
        for (const auto& value : values) text += (text.empty() ? "" : ",") + std::to_string(value);
        return text;
    };
    for (const auto& path : houses) {
        const auto name = std::filesystem::path(path).filename().string();
        WorldBootstrap boot;
        try {
            WorldBootstrap::Options options;
            options.UserDataPath = userData.string();
            boot = WorldBootstrap::Load(game, path, options);
        } catch (const std::exception&) {
            std::printf("%s load-error\n", name.c_str());
            continue;
        }
        auto& world = *boot.World;
        std::printf("%s family %s %s budget %s selected %d simless %d data %s slot %s upkeep %s keys %s states %zu spells %s\n", name.c_str(),
                    boot.ActiveFamilyChunkId ? std::to_string(*boot.ActiveFamilyChunkId).c_str() : "",
                    boot.ActiveFamily ? std::to_string(boot.ActiveFamily->FamilyNumber()).c_str() : "",
                    boot.ActiveFamily ? std::to_string(boot.ActiveFamily->Budget()).c_str() : "",
                    static_cast<int>(world[SimulationGlobal::SelectedPersonID]), static_cast<int>(world[SimulationGlobal::SimlessBuildMode]),
                    join(world.NeighborhoodData).c_str(),
                    world.StoredSlotPersonId ? std::to_string(*world.StoredSlotPersonId).c_str() : "",
                    world.LotUpkeepManagerPresent ? "True" : "False", join(world.NeighborInteractionManagerTypeKeys).c_str(),
                    world.StateClasses.size(), join(world.MagicMasterSpellItemIds).c_str());
        std::string valuations;
        for (std::int16_t family = 0; family < 30; family++) {
            int house = 0, budget = 0, value = 0;
            if (world.TryLookupFamilyValuation(family, house, budget, value))
                valuations += (valuations.empty() ? "" : " ") + std::to_string(family) + ":" + std::to_string(house) + ":" +
                              std::to_string(budget) + ":" + std::to_string(value);
        }
        auto occupied = world.OccupiedVacationHousesProvider();
        std::sort(occupied.begin(), occupied.end());
        std::printf("%s valuations %s occupied %s\n", name.c_str(), valuations.c_str(), join(occupied).c_str());
        DumpSimState(name + " loaded", world);
        SimulationClockControl control(1, 1, 1);
        try {
            for (int t = 1; t <= 600; t++) {
                world.AdvanceSimulationTick(control, 0, world.Clock.Ticks);
                if (t % 200 == 0) DumpSimState(name + " t" + std::to_string(t), world);
            }
        } catch (const std::exception&) {
            std::printf("%s tick-error\n", name.c_str());
        }
    }
}
