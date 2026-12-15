#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Memory.hpp"

namespace SimsSimulation {

struct DecodedPng {
    int Width = 0;
    int Height = 0;
    Base::Bytes Rgba;
};

struct SpriteArt {
    // Depth byte 255 indicates transparent pixels (SPR2 convention).
    struct Frame {
        int Width = 0;
        int Height = 0;
        std::int16_t X = 0;
        std::int16_t Y = 0;
        Base::Bytes Rgba;
        Base::Bytes Depth;
    };
    struct DecodedSprite {
        std::uint32_t DefaultPalette = 0;
        std::vector<Frame> Frames;
    };
    using PaletteLookup = std::function<std::optional<Base::Bytes>(std::uint16_t)>;

    static DecodedSprite DecodeSprite(const Base::Bytes& data, const PaletteLookup& palette);
    static Base::Bytes EncodeSprite(const std::vector<Frame>& frames, std::uint16_t paletteId, const Base::Bytes& palette);
    static Base::Bytes Quantize(const std::vector<const Frame*>& frames);
    static Base::Bytes WritePng(int width, int height, const Base::Bytes& pixels, bool gray);
    static DecodedPng ReadPng(const Base::Bytes& data, const std::string& name);
    static void FillDepth(Frame& frame, const Base::Bytes& originalDepth, const Base::Bytes& originalRgba);
};

}  // namespace SimsSimulation
