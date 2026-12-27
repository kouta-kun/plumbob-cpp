#pragma once

#include <optional>
#include <vector>

#include "Base/Memory.hpp"

namespace SimsSimulation {

struct DecodedBitmap {
    int Width = 0;
    int Height = 0;
    Base::Bytes Rgba;
};

// An uncompressed 8-bit BMP as it is stored: one palette index a pixel, top row first, and the palette as R, G, B.
struct IndexedBitmap {
    int Width = 0, Height = 0;
    Base::Bytes Indices, Palette;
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
    // Nothing for any other kind of BMP (RLE leaves pixels out, which a palette index cannot say).
    static std::optional<IndexedBitmap> ReadIndexed(const Base::Bytes& data);
};

}  // namespace SimsSimulation
