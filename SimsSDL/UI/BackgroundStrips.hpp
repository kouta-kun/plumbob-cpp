// A screen's 800 x 600 background in strips of rows, like the neighborhoods' backgrounds. Whole, one is 1.9 MB of pixels
// in a piece to decode and again to upload, and 480 KB in a piece as the GS holds it: the PS2's heap does not reliably
// have either.
#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <utility>

#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/UI/UIDraw.hpp"

namespace SimsSDL {

inline constexpr int BackgroundStripCount = 8, BackgroundStripRows = 75;
using BackgroundStrips = std::array<UIImage, BackgroundStripCount>;

// Top to bottom. The PS2's disc holds the strips as the GS draws them, under the picture's name with ~0 to ~7
// (ps2/make_iso.py); elsewhere they are decoded from the BMP. Throws ContentError with `wrongSize` when the picture is
// not 800 x 600.
inline BackgroundStrips LoadBackgroundStrips(const GameContent& content, const std::string& path, const char* wrongSize) {
    BackgroundStrips strips;
    try {
        for (int strip = 0; strip < BackgroundStripCount; strip++) {
            auto& image = strips[static_cast<std::size_t>(strip)];
            image = DecodeImage(content.Read(path + "~" + std::to_string(strip)));
            if (image.Size.Width != 800 || image.Size.Height != BackgroundStripRows) throw ContentError(wrongSize);
        }
        return strips;
    } catch (const ContentError&) {
    }
    const auto data = content.Read(path);
    for (int strip = 0; strip < BackgroundStripCount; strip++) {
        SimsBitmap bitmap(data, std::pair{strip * BackgroundStripRows, BackgroundStripRows});
        if (bitmap.Width() != 800 || bitmap.Height() != BackgroundStripCount * BackgroundStripRows)
            throw ContentError(wrongSize);
        strips[static_cast<std::size_t>(strip)] = CreateImage(800, BackgroundStripRows, bitmap.TakeRgba());
    }
    return strips;
}

}  // namespace SimsSDL
