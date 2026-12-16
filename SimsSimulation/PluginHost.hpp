#pragma once

// Stub of the C# plugin host (PluginHost.cs): pack plugins are not loaded yet. It keeps what the server needs
// with no plugin running: the mounted stack's pack list (save compatibility), its declared panels, and the
// failure a save that depends on plugin state must produce.
#include <optional>
#include <string>
#include <vector>

#include "Base/Json.hpp"
#include "SimsSimulation/DirectPackOverlay.hpp"

namespace SimsSimulation {

class PluginHost {
public:
    struct ObjectMigration {
        std::uint32_t From = 0;
        std::uint32_t To = 0;
    };
    struct PackDescriptor {
        std::string Id;
        std::string Version;
        std::vector<std::string> MigratesFrom;
        std::vector<ObjectMigration> Objects;
    };

    PluginHost(const std::string& mount, const DirectPackOverlay* packOverlay = nullptr);

    const std::vector<PackDescriptor>& MigratedPacks() const { return packs_; }
    // [{packId, id, path, sha256}]
    const Base::Json& Panels() const { return panels_; }
    // [{packId, version, state, reason}]
    const Base::Json& Statuses() const { return statuses_; }

    // Saved plugin records, as written into the save envelope: always empty here.
    Base::Json Save() const { return Base::Json::Object(); }
    // Throws InvalidDataException if the save holds state for any plugin.
    void ValidateSaved(const Base::Json* records) const;
    Base::Json ClientStateSnapshot() const;

private:
    std::vector<PackDescriptor> packs_;
    Base::Json panels_ = Base::Json::Array();
    Base::Json statuses_ = Base::Json::Array();
};

}  // namespace SimsSimulation
