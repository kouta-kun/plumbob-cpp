#pragma once

#include <string>
#include <vector>

#include "Base/Collections.hpp"

namespace SimsSimulation {

struct DirectPackOverlay {
    std::string PackStackJson;
    Base::Dictionary<std::string, std::string> PluginFolders;
    Base::Dictionary<std::string, std::string> ResourcePaths;
    std::vector<std::string> DisabledDownloadFolders;
};

}  // namespace SimsSimulation
