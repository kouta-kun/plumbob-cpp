#pragma once

#include <cstdint>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

struct PaletteColor {
    std::uint8_t Red = 0;
    std::uint8_t Green = 0;
    std::uint8_t Blue = 0;
    friend bool operator==(const PaletteColor&, const PaletteColor&) = default;
};

class Palette {
public:
    static Palette Read(const IffFile& file, const IffChunk& chunk);

    std::uint32_t Version() const { return version_; }
    const std::vector<PaletteColor>& Colors() const { return colors_; }

private:
    Palette(std::uint32_t version, std::vector<PaletteColor> colors) : version_(version), colors_(std::move(colors)) {}
    std::uint32_t version_;
    std::vector<PaletteColor> colors_;
};

}  // namespace SimsEngine::Formats
