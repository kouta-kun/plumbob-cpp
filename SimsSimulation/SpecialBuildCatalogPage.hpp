#pragma once

// SpecialBuildCatalogPage.cs: the wall style and roof pages, and the names of the foundation tools.
#include <array>
#include <cstdint>
#include <string>

#include "Base/Json.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"

namespace SimsSimulation {

class SpecialBuildCatalogPage {
public:
    static constexpr int FoundationId = 900;
    static constexpr int FoundationStepsId = 901;

    struct FoundationMode {
        const char* Name;
        const char* Description;
        int Price;
    };
    struct FoundationHeight {
        const char* Name;
        const char* Description;
    };
    static const std::array<FoundationMode, 4> FoundationModes;
    static const std::array<FoundationHeight, 3> FoundationHeights;

    static Base::Json WallStyles(const std::string& game, const SimsEngine::Content::ObjectRegistry& registry, std::uint8_t language,
                                 int offset, int count, const std::string& session);
    static Base::Json Roofs(const std::string& game, int offset, int count, const std::string& session);
};

}  // namespace SimsSimulation
