#pragma once

// WorldBootstrap.cs: loads a lot file into a running world with its hosts.
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Base/Collections.hpp"
#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/CareerCatalog.hpp"
#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsSimulation/AutonomyHost.hpp"
#include "SimsSimulation/FamilyBudget.hpp"
#include "SimsSimulation/MenuTextSources.hpp"
#include "SimsSimulation/NeighborhoodFamilies.hpp"

namespace SimsSimulation {

struct RemovedObject {
    std::string Guid;
    std::int16_t ObjectId = 0;
    std::string Name;
    int Refund = 0;
};
struct MigratedObject {
    std::string From;
    std::string To;
    std::int16_t ObjectId = 0;
};
struct LotMigrationSummary {
    std::vector<RemovedObject> RemovedObjects;
    std::vector<MigratedObject> MigratedObjects;
    int Refund = 0;
    Base::HashSet<std::int16_t> ResetEntityIds;
};

struct WorldBootstrap {
    using FilePointer = std::shared_ptr<const SimsEngine::Formats::IffFile>;

    struct Options {
        std::uint8_t Language = 1;
        std::function<bool()> IsPaused;
        std::optional<int> LotKey;
        std::optional<std::string> PeopleFolder;
        bool AutonomyForced = false;
        std::optional<std::uint16_t> ActiveFamilyChunkId;
        std::optional<std::string> UserDataPath;
        FilePointer PreloadedLot;
        AutonomyHost::ScoreFunction ScoreAutonomy;
        const Base::Dictionary<std::uint32_t, std::uint32_t>* ObjectMigrations = nullptr;
        bool StripMissingObjects = false;
        std::shared_ptr<SimsEngine::Content::ObjectRegistry> ExistingRegistry;
        FilePointer PreloadedNeighborhood;
        AutonomyHost::DirectsFunction DirectsAutonomy;
        AutonomyHost::SelectFunction SelectAutonomy;
    };

    FilePointer Lot;
    std::shared_ptr<SimsEngine::Content::ObjectRegistry> Registry;
    std::shared_ptr<SimsEngine::Content::GlobalLibrary> Library;
    FilePointer Global;
    std::optional<std::string> NeighborhoodPath;
    FilePointer Neighborhood;
    std::optional<std::uint16_t> ActiveFamilyChunkId;
    std::optional<SimsEngine::Formats::Family> ActiveFamily;
    std::optional<LotMigrationSummary> LotMigration;

    // The world only borrows its hosts, so they are held here. Declared before World, so destroyed after it.
    std::shared_ptr<SimsEngine::Formats::CareerCatalog> Careers;
    std::unique_ptr<FamilyBudget> Budget;
    std::unique_ptr<NeighborhoodFamilies> Families;
    std::unique_ptr<MenuTextSources> MenuTexts;
    std::unique_ptr<AutonomyHost> Autonomy;
    std::unique_ptr<SimsEngine::Simulation::SimulationWorld> World;

    static std::shared_ptr<SimsEngine::Content::GlobalLibrary> GetOrLoadGlobalLibrary(const std::string& gameRoot);
    static std::shared_ptr<SimsEngine::Formats::CareerCatalog> GetOrLoadCareers(const std::string& gameRoot);
    static WorldBootstrap Load(const std::string& gameRoot, const std::string& lotPath, const Options& options);
    static bool HasResidentHouseholdSim(const SimsEngine::Simulation::SimulationWorld& world);
    static void SyncFamilyBridgeState(SimsEngine::Simulation::SimulationWorld& world, const SimsEngine::Formats::Family* activeFamily,
                                      std::optional<std::uint16_t> activeChunkId);
    static void WireNeighborhoodDelegates(SimsEngine::Simulation::SimulationWorld& world,
                                          std::function<const SimsEngine::Formats::IffFile*()> getNeighborhood);
};

struct ExpansionBootstrap {
    static constexpr int SpellboundControllerGuid = static_cast<int>(0x994F1DEC);
    static constexpr int MagicStarterKitGuid = 0x197CDB3C;
    static constexpr int ExpansionPhonePluginGuids[] = {static_cast<int>(0xA6F31853), static_cast<int>(0xABA9DF4A),
                                                        static_cast<int>(0xEAA79D86), static_cast<int>(0xC61F8102),
                                                        static_cast<int>(0x99197314)};

    static void RunSavedObjectLoadEntries(SimsEngine::Simulation::SimulationWorld& world);
    static void EnsureGlobalSimObjects(SimsEngine::Simulation::SimulationWorld& world,
                                       const SimsEngine::Content::ObjectRegistry& registry);
    static SimsEngine::Simulation::XObject* EnsureSpellboundController(SimsEngine::Simulation::SimulationWorld& world,
                                                                       const std::string& userData, int house,
                                                                       const SimsEngine::Formats::Family* activeFamily);
    // Expansion phone BHAVs discover phone plugins via SetToNext mode 6 (Category == 1).
    static void EnsurePhonePlugins(SimsEngine::Simulation::SimulationWorld& world);
};

}  // namespace SimsSimulation
