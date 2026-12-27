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
    // The same, keeping only the columns from left on, columns of them (fewer at the right edge). The result's Width is
    // the number kept. For a sheet of frames side by side, which whole can be hundreds of KB.
    static DecodedBitmap ReadColumns(const Base::Bytes& data, int left, int columns);
    // Read's checks of the header alone: data is the file's first 54 bytes or more, fileSize the whole file's length.
    // Returns the width.
    static int Check(const Base::Bytes& data, std::size_t fileSize);
};

}  // namespace SimsSimulation
