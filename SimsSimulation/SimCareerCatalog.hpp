#pragma once

#include <optional>
#include <string>

#include "SimsEngine/Formats/CareerCatalog.hpp"

namespace SimsSimulation {

struct SimCareerCatalog {
    static std::optional<SimsEngine::Formats::CareerCatalog> Load(const std::string& gameRoot);

private:
    static std::optional<SimsEngine::Formats::CareerCatalog> LoadMaxis(const std::string& gameRoot);
};

}  // namespace SimsSimulation
