#pragma once

#include <optional>
#include <string>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Exceptions.hpp"
#include "Base/Json.hpp"
#include "SimsSimulation/PluginHost.hpp"

namespace SimsSimulation {

struct SaveCompatibility {
    struct PackRecord {
        std::string Id;
        std::string Version;
    };

    struct Result {
        bool Migrated = false;
        std::vector<std::string> Upgraded;
        std::vector<std::string> Added;
        std::vector<std::string> Removed;
        Base::Dictionary<std::uint32_t, std::uint32_t> Objects;
    };

    class MissingPacksException : public Base::Exception {
    public:
        explicit MissingPacksException(std::vector<std::string> packs);
        std::vector<std::string> Packs;
    };

    static constexpr int MaxBackupsPerSlot = 5;

    static Result Check(const std::string& savedFingerprint, const std::optional<std::vector<PackRecord>>& savedPacks,
                        const std::string& currentFingerprint,
                        const std::vector<PluginHost::PackDescriptor>& currentPacks, bool removeMissing = false,
                        const std::optional<std::string>& savedCoreFingerprint = std::nullopt,
                        const std::optional<std::string>& currentCoreFingerprint = std::nullopt);

    static std::string BackupDirectory(const std::string& profile);
    static std::optional<std::string> Backup(const std::string& profile, const std::string& slot,
                                             const std::string& slotPath);
    static std::vector<std::string> List(const std::string& profile, const std::string& slot);
    static Base::Json Restore(const std::string& profile, const std::string& slot, const std::string& slotPath,
                              const std::string& backup);
};

}  // namespace SimsSimulation
