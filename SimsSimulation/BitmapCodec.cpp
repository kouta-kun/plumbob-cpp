#include "Base/GsImage.hpp"
#include "SimsSimulation/BitmapCodec.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>

#include "Base/Exceptions.hpp"

namespace SimsSimulation {

namespace {


void PutInt32(Base::Bytes& data, std::size_t at, std::int32_t value) {
    for (int i = 0; i < 4; i++) data[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(value) >> (8 * i));
}
void PutUInt16(Base::Bytes& data, std::size_t at, std::uint16_t value) {
    data[at] = static_cast<std::uint8_t>(value);
    data[at + 1] = static_cast<std::uint8_t>(value >> 8);
}
std::int32_t GetInt32(const Base::Bytes& data, std::size_t at) {
    std::uint32_t value = 0;
    for (int i = 3; i >= 0; i--) value = value << 8 | data[at + static_cast<std::size_t>(i)];
    return static_cast<std::int32_t>(value);
}
std::uint16_t GetUInt16(const Base::Bytes& data, std::size_t at) {
    return static_cast<std::uint16_t>(data[at] | data[at + 1] << 8);
}

}  // namespace

Base::Bytes BitmapCodec::Write(int width, int height, const Base::Bytes& rgba) {
    if (width <= 0 || height <= 0 || static_cast<long long>(rgba.size()) != static_cast<long long>(width) * height * 4)
        throw Base::ArgumentException("Invalid RGBA bitmap dimensions");
    const int stride = (width * 3 + 3) & ~3;
    Base::Bytes data(static_cast<std::size_t>(54 + stride * height));
    data[0] = 'B';
    data[1] = 'M';
    PutInt32(data, 2, static_cast<std::int32_t>(data.size()));
    PutInt32(data, 10, 54);
    PutInt32(data, 14, 40);
    PutInt32(data, 18, width);
    PutInt32(data, 22, height);
    PutUInt16(data, 26, 1);
    PutUInt16(data, 28, 24);
    PutInt32(data, 34, stride * height);
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            const std::size_t source = static_cast<std::size_t>((y * width + x) * 4);
            const std::size_t target = static_cast<std::size_t>(54 + (height - 1 - y) * stride + x * 3);
            data[target] = rgba[source + 2];
            data[target + 1] = rgba[source + 1];
            data[target + 2] = rgba[source];
        }
    return data;
}

int BitmapCodec::Check(const Base::Bytes& data, std::size_t fileSize) {
    if (Base::GsImage::Is(data)) return data[4] | data[5] << 8;  // the header alone is given here
    if (data.size() < 54 || data[0] != 'B' || data[1] != 'M') throw Base::InvalidDataException("Not a BMP");
    const int pixels = GetInt32(data, 10);
    const int header = GetInt32(data, 14);
    const int width = GetInt32(data, 18);
    const int rawHeight = GetInt32(data, 22);
    if (rawHeight == INT32_MIN) throw Base::InvalidDataException("BMP dimensions are invalid");
    const int height = std::abs(rawHeight);
    const int size = static_cast<int>(fileSize);
    if (width < 1 || width > 4096 || height < 1 || height > 4096 || pixels < 0 || pixels > size || header < 40 || 14 + header > size)
        throw Base::InvalidDataException("BMP dimensions are invalid");
    return width;
}

std::optional<IndexedBitmap> BitmapCodec::ReadIndexed(const Base::Bytes& data) {
    const int width = Check(data, data.size());
    if (GetUInt16(data, 28) != 8 || GetInt32(data, 30) != 0) return std::nullopt;
    const int pixels = GetInt32(data, 10), header = GetInt32(data, 14), rawHeight = GetInt32(data, 22);
    const int height = std::abs(rawHeight), size = static_cast<int>(data.size()), used = GetInt32(data, 46);
    const int colours = used > 0 ? std::min(used, 256) : 256;
    const int stride = (width + 3) & ~3;
    if (14 + header + (colours - 1) * 4 + 3 > size) throw Base::InvalidDataException("BMP palette is truncated");
    if (static_cast<long long>(pixels) + static_cast<long long>(stride) * (height - 1) + width > size)
        throw Base::InvalidDataException("BMP pixel data is truncated");
    IndexedBitmap result{width, height, Base::Bytes(static_cast<std::size_t>(width) * height),
                         Base::Bytes(static_cast<std::size_t>(colours) * 3)};
    for (int i = 0; i < colours; i++)
        for (int c = 0; c < 3; c++)
            result.Palette[static_cast<std::size_t>(i * 3 + c)] = data[static_cast<std::size_t>(14 + header + i * 4 + 2 - c)];
    for (int y = 0; y < height; y++) {
        const int row = rawHeight > 0 ? height - 1 - y : y;
        for (int x = 0; x < width; x++) {
            const auto value = data[static_cast<std::size_t>(pixels + y * stride + x)];
            if (value >= colours) throw Base::InvalidDataException("BMP palette index is out of range");
            result.Indices[static_cast<std::size_t>(row) * width + x] = value;
        }
    }
    return result;
}

DecodedBitmap BitmapCodec::Read(const Base::Bytes& data) { return ReadColumns(data, 0, INT32_MAX); }

DecodedBitmap BitmapCodec::ReadColumns(const Base::Bytes& data, int left, int columns) {
    // What the PS2's disc holds in the place of a BMP (Base/GsImage.hpp).
    if (Base::GsImage::Is(data)) {
        const auto view = Base::GsImage::Read(data);
        if (!view) throw Base::InvalidDataException("Truncated picture");
        left = std::clamp(left, 0, view->Width);
        const int kept = std::clamp(columns, 0, view->Width - left);
        return {kept, view->Height, Base::GsImage::ToRgba(*view, left, kept)};
    }
    Check(data, data.size());
    const int pixels = GetInt32(data, 10);
    const int header = GetInt32(data, 14);
    const int width = GetInt32(data, 18);
    const int rawHeight = GetInt32(data, 22);
    const int height = std::abs(rawHeight);
    const int bits = GetUInt16(data, 28);
    const std::uint32_t compression = static_cast<std::uint32_t>(GetInt32(data, 30));
    const int size = static_cast<int>(data.size());
    left = std::clamp(left, 0, width);
    const int kept = std::clamp(columns, 0, width - left);
    Base::Bytes rgba(static_cast<std::size_t>(kept * height * 4));
    const auto row = [&](int y) { return rawHeight > 0 ? height - 1 - y : y; };
    const auto put = [&](int x, int y, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) {
        if (static_cast<unsigned>(x) >= static_cast<unsigned>(width) || static_cast<unsigned>(y) >= static_cast<unsigned>(height)) return;
        if (x < left || x >= left + kept) return;
        const std::size_t offset = static_cast<std::size_t>((row(y) * kept + x - left) * 4);
        rgba[offset] = r;
        rgba[offset + 1] = g;
        rgba[offset + 2] = b;
        rgba[offset + 3] = a;
    };
    if (bits == 8) {
        const int used = GetInt32(data, 46);
        const int paletteCount = used > 0 ? std::min(used, 256) : 256;
        std::vector<std::array<std::uint8_t, 3>> palette(static_cast<std::size_t>(paletteCount));
        for (int i = 0; i < paletteCount; i++) {
            const int offset = 14 + header + i * 4;
            if (offset + 3 > size) throw Base::InvalidDataException("BMP palette is truncated");
            palette[static_cast<std::size_t>(i)] = {data[static_cast<std::size_t>(offset + 2)], data[static_cast<std::size_t>(offset + 1)],
                                                    data[static_cast<std::size_t>(offset)]};
        }
        const auto index = [&](int x, int y, std::uint8_t value) {
            if (value >= palette.size()) throw Base::InvalidDataException("BMP palette index is out of range");
            put(x, y, palette[value][0], palette[value][1], palette[value][2]);
        };
        if (compression == 0) {
            const int stride = (width + 3) & ~3;
            for (int y = 0; y < height; y++)
                for (int x = 0; x < width; x++) {
                    const int offset = pixels + y * stride + x;
                    if (offset >= size) throw Base::InvalidDataException("BMP pixel data is truncated");
                    index(x, y, data[static_cast<std::size_t>(offset)]);
                }
        } else if (compression == 1) {
            int position = pixels;
            int column = 0;
            int line = 0;
            while (position + 1 < size && line < height) {
                const int count = data[static_cast<std::size_t>(position++)];
                const int value = data[static_cast<std::size_t>(position++)];
                if (count > 0) {
                    for (int i = 0; i < count; i++) index(column++, line, static_cast<std::uint8_t>(value));
                    continue;
                }
                if (value == 0) {
                    column = 0;
                    line++;
                } else if (value == 1) {
                    break;
                } else if (value == 2) {
                    if (position + 1 >= size) throw Base::InvalidDataException("BMP RLE data is truncated");
                    column += data[static_cast<std::size_t>(position++)];
                    line += data[static_cast<std::size_t>(position++)];
                } else {
                    for (int i = 0; i < value; i++) {
                        if (position >= size) throw Base::InvalidDataException("BMP RLE data is truncated");
                        index(column++, line, data[static_cast<std::size_t>(position++)]);
                    }
                    if ((value & 1) != 0) position++;
                }
            }
        } else {
            throw Base::InvalidDataException("Unsupported 8-bit BMP compression");
        }
    } else if ((bits == 24 || bits == 32) && (compression == 0 || compression == 3)) {
        const int bytes = bits / 8;
        const int stride = (width * bytes + 3) & ~3;
        bool useAlpha = false;
        if (bits == 32) {
            for (int y = 0; y < height && !useAlpha; y++)
                for (int x = 0; x < width; x++) {
                    const int offset = pixels + y * stride + x * 4;
                    if (offset + 4 > size) throw Base::InvalidDataException("BMP pixel data is truncated");
                    if (data[static_cast<std::size_t>(offset + 3)] != 0) {
                        useAlpha = true;
                        break;
                    }
                }
        }
        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++) {
                const int offset = pixels + y * stride + x * bytes;
                if (offset + bytes > size) throw Base::InvalidDataException("BMP pixel data is truncated");
                const std::uint8_t alpha = useAlpha ? data[static_cast<std::size_t>(offset + 3)] : std::uint8_t{255};
                put(x, y, data[static_cast<std::size_t>(offset + 2)], data[static_cast<std::size_t>(offset + 1)],
                    data[static_cast<std::size_t>(offset)], alpha);
            }
    } else {
        throw Base::InvalidDataException("Unsupported " + std::to_string(bits) + "-bit BMP");
    }
    return {kept, height, std::move(rgba)};
}

}  // namespace SimsSimulation
