#pragma once

// PngCodec.cs: so far the encoder.
#include "Base/Memory.hpp"

namespace SimsSDL {

struct PNGEncoder {
    static Base::Bytes Encode(const Base::Bytes& rgba, int width, int height);
};

}  // namespace SimsSDL
