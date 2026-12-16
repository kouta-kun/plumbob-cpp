#pragma once

// ProfileBootstrap.cs: creates and repairs the writable player profiles from the installation, which is only read.
// The C#'s self-test Check() is left to the port of the tests.
#include <functional>
#include <optional>
#include <string>

#include "Base/Json.hpp"

namespace SimsSimulation {

struct ProfileBootstrap {
    static bool EnsureImported(const std::string& gameDirectory, const std::string& profileDirectory);
    static bool EnsureNeighborhoodImported(const std::string& gameDirectory, const std::string& profileDirectory, int neighborhood);
    static Base::Json ImportOriginalUserData(const std::string& gameDirectory, const std::string& dataRootDirectory,
                                             const std::string& sourceDirectory, const std::string& profileId);
    static void ValidateProfileId(const std::string& profileId);
    static void CreateFreshProfile(const std::string& gameDirectory, const std::string& profileDirectory);
    static void ResetNeighborhoodToFactory(const std::string& gameDirectory, const std::string& profileDirectory, int neighborhood,
                                           std::optional<bool> includeStartingFamilies = std::nullopt);
    static void CloneDirectoryContents(const std::string& sourceDirectory, const std::string& destinationDirectory,
                                       const std::function<bool(const std::string&)>& includeTopLevelEntry = nullptr);
    static void DeleteProfileDirectory(const std::string& directory);
    static void ClearNeighborhoodSaveEnvelopes(const std::string& profileDirectory, int neighborhood);
};

}  // namespace SimsSimulation
