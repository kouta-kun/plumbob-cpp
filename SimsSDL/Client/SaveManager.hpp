#pragma once

// Client/SaveManager.cs: the neighborhoods of a profile, which are the save slots of the game, with the safety
// snapshots taken before one is reset or deleted. The save screen calls these (LiveController::SwitchToNeighborhood
// plays one). Everything is written under the data root; the game directory is only read.
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "Base/Memory.hpp"
#include "SimsSDL/Core/Packs.hpp"

namespace SimsSDL {

struct SaveManager {
    static constexpr int MaxAutomaticBackups = 5;
    static constexpr int MaxDisplayNameLength = 36;

    struct NeighborhoodSummary {
        int Number = 0;
        std::string Name;
        bool IsActive = false;
        bool HasSavedLots = false;
        int FamilyCount = 0;
        int HousedFamilyCount = 0;
        int SimCount = 0;
        std::vector<std::string> FamilyNames;
        std::optional<std::chrono::system_clock::time_point> LastModifiedUtc;  // none: DateTime.MinValue
        std::string UserDataDirectory;
    };

    struct Preview {
        int Width = 0, Height = 0;
        Base::Bytes Rgba;
    };

    static std::string ProfilesRoot(const std::string& dataRoot);
    static std::string ProfileDirectory(const std::string& dataRoot, const std::string& profileId);
    static std::string BackupsRoot(const std::string& dataRoot, const std::string& profileId);
    static int ResolveStoredNeighborhood(const std::string& dataRoot, const std::string& profileId,
                                         int fallbackNeighborhood = 1, const std::string& gameRoot = {});
    static void StoreActiveNeighborhood(const std::string& dataRoot, const std::string& profileId, int neighborhood);
    static std::vector<NeighborhoodSummary> DiscoverNeighborhoods(const std::string& gameRoot,
                                                                 const std::string& dataRoot,
                                                                 const std::string& profileId, int activeNeighborhood,
                                                                 std::uint8_t language = 1);
    static NeighborhoodSummary CreateNeighborhood(const std::string& gameRoot, const std::string& dataRoot,
                                                  const std::string& profileId, int activeNeighborhood,
                                                  bool includeStartingFamilies,
                                                  const std::string& requestedName = {}, std::uint8_t language = 1);
    static NeighborhoodSummary DuplicateNeighborhood(const std::string& gameRoot, const std::string& dataRoot,
                                                     const std::string& profileId, int sourceNeighborhood,
                                                     int activeNeighborhood, std::uint8_t language = 1);
    // Without a game directory, only a neighborhood already in the profile can be renamed.
    static std::string RenameNeighborhood(const std::string& gameRoot, const std::string& dataRoot,
                                          const std::string& profileId, int neighborhood, const std::string& newName);
    static void ResetNeighborhood(const std::string& gameRoot, const std::string& dataRoot,
                                  const std::string& profileId, int neighborhood, bool includeStartingFamilies,
                                  std::uint8_t language = 1);
    // Returns the neighborhood to show next.
    static int DeleteNeighborhood(const std::string& gameRoot, const std::string& dataRoot,
                                  const std::string& profileId, int neighborhood, int activeNeighborhood);
    static std::optional<Preview> RenderNeighborhoodPreview(const GameContent& content, const std::string& gameRoot,
                                                            const std::string& userDataDir, int targetWidth = 392,
                                                            int targetHeight = 272);
    // BMP files, one for each Sim.
    static std::vector<Base::Bytes> ReadNeighborhoodPortraits(const std::string& userDataDir, int maxPortraits = 8);
    static std::string DefaultNeighborhoodName(int number);
    static std::string SanitizeDisplayName(const std::string& input, const std::string& fallback);
};

}  // namespace SimsSDL
