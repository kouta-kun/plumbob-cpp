#include "SimsSDL/Core/PngCodec.hpp"

#include <zlib.h>

#include <string_view>

#include "Base/Zlib.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

namespace SimsSDL {

namespace {

void BigEndian(Base::Bytes& out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(value >> shift));
}

void WriteChunk(Base::Bytes& out, std::string_view type, const Base::Bytes& data) {
    BigEndian(out, static_cast<std::uint32_t>(data.size()));
    const auto start = out.size();
    out.insert(out.end(), type.begin(), type.end());
    out.insert(out.end(), data.begin(), data.end());
    BigEndian(out, static_cast<std::uint32_t>(
                       crc32(0, out.data() + start, static_cast<uInt>(out.size() - start))));
}

}  // namespace

Base::Bytes PNGEncoder::Encode(const Base::Bytes& rgba, int width, int height) {
    if (width <= 0 || height <= 0 || static_cast<long long>(width) * height * 4 != static_cast<long long>(rgba.size()))
        throw ContentError("PNG pixel data does not match its size");
    const auto rowBytes = static_cast<std::size_t>(width) * 4;
    Base::Bytes rows;
    rows.reserve((rowBytes + 1) * static_cast<std::size_t>(height));
    for (std::size_t row = 0; row < static_cast<std::size_t>(height); row++) {
        rows.push_back(0);
        const auto* start = rgba.data() + row * rowBytes;
        rows.insert(rows.end(), start, start + rowBytes);
    }
    Base::Bytes header;
    BigEndian(header, static_cast<std::uint32_t>(width));
    BigEndian(header, static_cast<std::uint32_t>(height));
    header.insert(header.end(), {8, 6, 0, 0, 0});

    Base::Bytes out{0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    WriteChunk(out, "IHDR", header);
    WriteChunk(out, "IDAT", Base::ZlibCompress(rows));
    WriteChunk(out, "IEND", {});
    return out;
}

}  // namespace SimsSDL
