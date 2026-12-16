#pragma once

// FloorCatalogPage.cs: the floor and pool pages of build mode.
#include <cstdint>
#include <string>

#include "Base/Json.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"

namespace SimsSimulation {

class FloorCatalogPage {
public:
    static Base::Json Page(const std::string& game, std::uint8_t language, int offset, int count, const std::string& session);
    static Base::Json All(const std::string& game, std::uint8_t language);
    // Pool (-1 / 65535) and pond (-2 / 65534) entries come from Build.iff STR# 0x85 with floors.iff SPR2 0x420 and 0x800.
    static Base::Json WaterPage(const std::string& game, const SimsEngine::Content::ObjectRegistry& registry, std::uint8_t language,
                                int offset, int count, const std::string& session);
};

}  // namespace SimsSimulation
