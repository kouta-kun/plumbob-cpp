#pragma once

#include <vector>

#include "Base/Memory.hpp"

namespace SimsSimulation {

struct DecodedBitmap {
    int Width = 0;
    int Height = 0;
    Base::Bytes Rgba;
};

struct BitmapCodec {
    // A 24-bit bottom-up BMP.
    static Base::Bytes Write(int width, int height, const Base::Bytes& rgba);
    // 8-bit (plain or RLE), 24-bit and 32-bit BMPs.
    static DecodedBitmap Read(const Base::Bytes& data);
};

}  // namespace SimsSimulation
