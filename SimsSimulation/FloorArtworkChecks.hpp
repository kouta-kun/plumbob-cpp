#pragma once

// FloorArtworkChecks.cs: a command-line check that floors keep the palettes and pixels of their resources.
#include <optional>
#include <string>

#include "Base/Json.hpp"

namespace SimsSimulation {

class FloorArtworkChecks {
public:
    static Base::Json Run(const std::string& gameRoot, const std::optional<std::string>& scenePath = std::nullopt);
};

}  // namespace SimsSimulation
