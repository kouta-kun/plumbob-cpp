#pragma once

// BitmapAndFontDecoders.cs: so far SpritePixels, without the magenta and blue keys. The rest comes with the UI art.
#include "Base/Memory.hpp"

namespace SimsSDL {

struct SpritePixels {
    // Premultiplies in linear light. With `decontaminateEdges`, edge pixels first take their colour from the
    // opaque pixels beside them.
    static Base::Bytes PremultipliedSRGB(const Base::Bytes& pixels, bool decontaminateEdges = false, int width = 0,
                                         int height = 0);
    static Base::Bytes DownsamplePremultipliedSrgbBox(const Base::Bytes& src, int srcWidth, int srcHeight);
};

}  // namespace SimsSDL
