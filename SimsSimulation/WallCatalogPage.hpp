#pragma once

// WallCatalogPage.cs: the wallpaper (and foundation siding) pages of build mode.
#include <cstdint>
#include <optional>
#include <string>

#include "Base/Json.hpp"
#include "Base/Memory.hpp"
#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsSimulation {

class WallCatalogPage {
public:
    static Base::Json Page(const std::string& game, std::uint8_t language, int offset, int count, const std::string& session,
                           bool foundation = false);
    static Base::Json All(const std::string& game, std::uint8_t language);
    static Base::Json WallSegmentPreview(const SimsEngine::Formats::IffFile& walls, const SimsEngine::Formats::IffFile& patternFile,
                                         std::uint16_t style, std::uint16_t patternSpriteId, const std::string& session);
};

}  // namespace SimsSimulation
