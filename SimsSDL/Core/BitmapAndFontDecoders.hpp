#pragma once

// BitmapAndFontDecoders.cs: so far the mipmap filter of SpritePixels. The rest comes with the UI art.
#include "Base/Memory.hpp"

namespace SimsSDL {

struct SpritePixels {
    static Base::Bytes DownsamplePremultipliedSrgbBox(const Base::Bytes& src, int srcWidth, int srcHeight);
};

}  // namespace SimsSDL
