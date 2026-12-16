#pragma once

// NeighborhoodEdits.cs: moving, evicting, bulldozing, rezoning, renaming and importing on the neighborhood map.
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Json.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"

namespace SimsEngine::Simulation {
class SimulationWorld;
}

namespace SimsSimulation {

struct NeighborhoodEdits {
    static constexpr std::uint16_t StrayFamilyId = 4000;
    using RegistryPointer = std::shared_ptr<SimsEngine::Content::ObjectRegistry>;

    struct ImportCandidateEntry {
        std::string File;
        std::string FullPath;
        std::string FamilyName;
        int House = 0;
        std::vector<std::string> Members;
    };

    static Base::Json Apply(const std::string& edit, const std::string& game, const std::string& profile, std::uint8_t language = 1,
                            int mapMode = 1);
    static bool IsBulldozed(const std::string& userPath, int house, const std::optional<std::string>& gameRoot = std::nullopt);
    static void RunNamedTreeOnAllObjects(SimsEngine::Simulation::SimulationWorld& world, const std::string& treeName);
    static Base::Json MoveIn(const std::string& userPath, const std::string& game, int house, int familyId, std::uint8_t language = 1);
    static Base::Json Evict(const std::string& userPath, const std::string& game, int house, std::uint8_t language = 1);
    static Base::Json Bulldoze(const std::string& userPath, const std::string& game, int house, std::uint8_t language = 1);
    static std::pair<std::vector<ImportCandidateEntry>, bool> EnumerateImportCandidates(
        const std::string& userPath, const std::optional<std::string>& profile = std::nullopt,
        const std::optional<std::string>& gameRoot = std::nullopt, std::uint8_t language = 1);
    static Base::Json ImportCandidate(const std::string& userPath, const std::optional<std::string>& profile, const std::string& game,
                                      int index, std::uint8_t language = 1);
    // A registry passed in is refreshed, or scanned into when it is null.
    static std::optional<Base::Json> ImportTutorialIfPresent(const std::string& userPath, const std::string& game,
                                                             RegistryPointer& sharedRegistry, std::uint8_t language = 1);
    static std::optional<Base::Json> SeedStraysIfNeeded(const std::string& userPath, const std::string& game,
                                                        RegistryPointer& sharedRegistry, std::uint8_t language = 1);
    static Base::Json ImportFile(const std::string& path, const std::string& userPath, const std::string& game,
                                 RegistryPointer& sharedRegistry, std::uint8_t language = 1,
                                 std::optional<std::uint16_t> keepChunkId = std::nullopt);
};

}  // namespace SimsSimulation
