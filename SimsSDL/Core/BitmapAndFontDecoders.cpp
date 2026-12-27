#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <string>
#include <utility>

#include "Base/GsImage.hpp"
#include "Base/Text.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

namespace SimsSDL {

namespace {

const std::array<float, 256>& SrgbToLinear() {
    static const auto table = [] {
        std::array<float, 256> result{};
        for (int value = 0; value < 256; value++) {
            const double encoded = value / 255.0;
            const double linear = encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4);
            result[static_cast<std::size_t>(value)] = static_cast<float>(linear);
        }
        return result;
    }();
    return table;
}

const std::array<std::uint8_t, 4096>& LinearToSrgb() {
    static const auto table = [] {
        std::array<std::uint8_t, 4096> result{};
        for (int index = 0; index < 4096; index++) {
            const double linear = index / 4095.0;
            const double encoded =
                linear <= 0.0031308 ? linear * 12.92 : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
            result[static_cast<std::size_t>(index)] =
                static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::round(encoded * 255.0)), 0, 255));
        }
        return result;
    }();
    return table;
}

std::uint8_t EncodeSrgb(float linearValue) {
    const float clamped = std::clamp(linearValue, 0.0f, 1.0f);
    return LinearToSrgb()[static_cast<std::size_t>(std::clamp(static_cast<int>(clamped * 4095.0f + 0.5f), 0, 4095))];
}

}  // namespace

Base::Bytes SpritePixels::PremultipliedSRGB(Base::Bytes pixels, bool removeMagenta, bool removeBlue,
                                            bool decontaminateEdges, int width, int height) {
    if (pixels.size() % 4 != 0) throw ContentError("RGBA pixel data is not aligned");
    const auto& linear = SrgbToLinear();
    const auto pixelCount = pixels.size() / 4;
    Base::Bytes output = std::move(pixels);
    bool hasSemiTransparent = false, hasOpaque = false;
    for (std::size_t offset = 0; offset < output.size(); offset += 4) {
        if (removeMagenta && output[offset] >= 180 && output[offset + 1] <= 70 && output[offset + 2] >= 180)
            output[offset] = output[offset + 1] = output[offset + 2] = output[offset + 3] = 0;
        if (removeBlue && output[offset] <= 8 && output[offset + 1] <= 8 && output[offset + 2] >= 248)
            output[offset] = output[offset + 1] = output[offset + 2] = output[offset + 3] = 0;
        const auto alpha = output[offset + 3];
        if (alpha == 0)
            output[offset] = output[offset + 1] = output[offset + 2] = 0;
        else if (alpha >= 248)
            hasOpaque = true;
        else
            hasSemiTransparent = true;
    }

    const bool canDecontaminate = decontaminateEdges && hasSemiTransparent && hasOpaque && width > 1 && height > 1 &&
                                  static_cast<long long>(width) * height == static_cast<long long>(pixelCount);
    if (!canDecontaminate) {
        for (std::size_t offset = 0; offset < output.size(); offset += 4) {
            const auto alpha = output[offset + 3];
            if (alpha == 0 || alpha == 255) continue;
            const float alphaScale = static_cast<float>(alpha) * (1.0f / 255.0f);
            for (std::size_t c = 0; c < 3; c++) output[offset + c] = EncodeSrgb(linear[output[offset + c]] * alphaScale);
        }
        return output;
    }

    const Base::Bytes source = output;
    const auto at = [width](int x, int y) { return static_cast<std::size_t>(y * width + x); };
    const auto partial = [&](std::size_t index) {
        const auto a = source[index * 4 + 3];
        return a != 0 && a < 248;
    };
    // 1: partly transparent and next to the outside; 2: partly transparent and next to a 1.
    Base::Bytes fringe(pixelCount);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            if (!partial(at(x, y))) continue;
            bool exterior = x == 0 || y == 0 || x == width - 1 || y == height - 1;
            for (int dy = -1; dy <= 1 && !exterior; dy++)
                for (int dx = -1; dx <= 1 && !exterior; dx++)
                    exterior = (dx != 0 || dy != 0) && source[at(x + dx, y + dy) * 4 + 3] <= 8;
            if (exterior) fringe[at(x, y)] = 1;
        }
    }
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            if (fringe[at(x, y)] != 0 || !partial(at(x, y))) continue;
            bool found = false;
            for (int ny = std::max(0, y - 1); ny <= std::min(height - 1, y + 1) && !found; ny++)
                for (int nx = std::max(0, x - 1); nx <= std::min(width - 1, x + 1) && !found; nx++)
                    found = fringe[at(nx, ny)] == 1;
            if (found) fringe[at(x, y)] = 2;
        }
    }

    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            const auto offset = at(x, y) * 4;
            const auto alpha = source[offset + 3];
            if (alpha == 0 || alpha == 255) continue;
            const float alphaScale = static_cast<float>(alpha) * (1.0f / 255.0f);
            if (fringe[at(x, y)] != 0) {
                const auto sr = source[offset], sg = source[offset + 1], sb = source[offset + 2];
                const bool foliage = sg > sr + 6 && sg > sb + 6;
                float sumR = 0, sumG = 0, sumB = 0, weightSum = 0;
                for (int radius = 1; radius <= 3 && weightSum == 0; radius++) {
                    for (int ny = std::max(0, y - radius); ny <= std::min(height - 1, y + radius); ny++) {
                        const int dy = ny - y;
                        for (int nx = std::max(0, x - radius); nx <= std::min(width - 1, x + radius); nx++) {
                            const int dx = nx - x;
                            if (std::max(std::abs(dx), std::abs(dy)) != radius) continue;
                            const auto n = at(nx, ny) * 4;
                            if (source[n + 3] < 248) continue;
                            if (foliage && source[n + 1] <= source[n] + 2) continue;
                            const float w = 1.0f / static_cast<float>(dx * dx + dy * dy);
                            sumR += linear[source[n]] * w;
                            sumG += linear[source[n + 1]] * w;
                            sumB += linear[source[n + 2]] * w;
                            weightSum += w;
                        }
                    }
                }
                if (weightSum > 0) {
                    const float invWeight = alphaScale / weightSum;
                    output[offset] = EncodeSrgb(sumR * invWeight);
                    output[offset + 1] = EncodeSrgb(sumG * invWeight);
                    output[offset + 2] = EncodeSrgb(sumB * invWeight);
                    continue;
                }
            }
            for (std::size_t c = 0; c < 3; c++) output[offset + c] = EncodeSrgb(linear[source[offset + c]] * alphaScale);
        }
    }
    return output;
}

Base::Bytes SpritePixels::MaskIconFrameCorners(Base::Bytes pixels, int width, int height, int columns, int rows) {
    const int cellWidth = width / std::max(1, columns), cellHeight = height / std::max(1, rows);
    const bool people = cellWidth == 35 && cellHeight == 41;
    if (!people && (cellWidth != 45 || cellHeight != 45)) return pixels;
    for (int y = 0; y < height; y++) {
        const int cy = y % cellHeight, dy = std::min(cy, cellHeight - 1 - cy);
        for (int x = 0; x < width; x++) {
            const int cx = x % cellWidth, dx = std::min(cx, cellWidth - 1 - cx);
            if (people ? dx == 0 && dy == 0 : dy < 3 && dy + dx < 3) {
                const auto offset = static_cast<std::size_t>(y * width + x) * 4;
                std::fill_n(pixels.begin() + static_cast<std::ptrdiff_t>(offset), 4, 0);
            }
        }
    }
    return pixels;
}

// The odd last column is clamped like the odd last row, which covers both of the C# loops.
Base::Bytes SpritePixels::DownsamplePremultipliedSrgbBox(const Base::Bytes& src, int srcWidth, int srcHeight) {
    const int dstWidth = std::max(1, srcWidth >> 1);
    const int dstHeight = std::max(1, srcHeight >> 1);
    Base::Bytes dst(static_cast<std::size_t>(dstWidth) * static_cast<std::size_t>(dstHeight) * 4);
    const auto& linear = SrgbToLinear();
    const auto& toSrgb = LinearToSrgb();
    std::size_t out = 0;
    for (int y = 0; y < dstHeight; y++) {
        const int sy0 = std::min(y * 2, srcHeight - 1);
        const int sy1 = std::min(sy0 + 1, srcHeight - 1);
        for (int x = 0; x < dstWidth; x++) {
            const int sx0 = std::min(x * 2, srcWidth - 1);
            const int sx1 = std::min(sx0 + 1, srcWidth - 1);
            const auto at = [&](int sx, int sy) {
                return static_cast<std::size_t>(sy * srcWidth + sx) * 4;
            };
            const std::size_t p00 = at(sx0, sy0), p10 = at(sx1, sy0), p01 = at(sx0, sy1), p11 = at(sx1, sy1);
            for (std::size_t c = 0; c < 3; c++) {
                const float value =
                    (linear[src[p00 + c]] + linear[src[p10 + c]] + linear[src[p01 + c]] + linear[src[p11 + c]]) * 0.25f;
                dst[out++] = toSrgb[static_cast<std::size_t>(static_cast<int>(value * 4095.0f + 0.5f))];
            }
            dst[out++] = static_cast<std::uint8_t>((src[p00 + 3] + src[p10 + 3] + src[p01 + 3] + src[p11 + 3] + 2) >> 2);
        }
    }
    return dst;
}

SimsBitmap::SimsBitmap(Base::ByteSpan data, std::optional<std::pair<int, int>> rows) {
    // What the PS2's disc holds in a BMP's place.
    if (Base::GsImage::Is(data.data(), data.size())) {
        const auto view = Base::GsImage::Read(data.data(), data.size());
        if (!view) throw ContentError("Truncated picture");
        width_ = view->Width;
        height_ = view->Height;
        const int first = rows ? std::clamp(rows->first, 0, height_) : 0;
        const int count = rows ? std::clamp(rows->second, 0, height_ - first) : height_;
        auto part = *view;  // of the rows asked for
        part.Indices += static_cast<std::size_t>(first) * part.Stored / (part.Narrow ? 2 : 1);
        part.Height = count;
        rgba_ = Base::GsImage::ToRgba(part, 0, width_);
        return;
    }
    const int size = static_cast<int>(data.size());
    const auto at = [&](int offset) { return data[static_cast<std::size_t>(offset)]; };
    const auto Unsigned = [&](int offset, int count = 4) {
        if (offset < 0 || count < 0 || count > 4 || offset > size - count) throw ContentError("Truncated BMP header");
        std::uint32_t value = 0;
        for (int i = 0; i < count; i++) value |= static_cast<std::uint32_t>(at(offset + i)) << (i * 8);
        return value;
    };

    if (data.size() < 54 || data.size() > INT32_MAX || data[0] != 'B' || data[1] != 'M' || Unsigned(14) < 40)
        throw ContentError("Unsupported BMP header");

    const std::uint32_t pixelOffsetU32 = Unsigned(10);
    const int width = static_cast<int>(Unsigned(18));
    const int signedHeight = static_cast<int>(Unsigned(22));
    if (signedHeight == INT32_MIN) throw ContentError("Unsupported BMP dimensions or encoding");
    const int height = std::abs(signedHeight);
    const int bits = static_cast<int>(Unsigned(28, 2));
    const std::uint32_t compression = Unsigned(30);

    if (width <= 0 || height <= 0 || width > 16384 || height > 16384 ||
        static_cast<std::int64_t>(width) * height > 64'000'000 || Unsigned(26, 2) != 1 || pixelOffsetU32 < 54 ||
        pixelOffsetU32 > static_cast<std::uint32_t>(size) ||
        !((bits == 8 && (compression == 0 || compression == 1)) || ((bits == 24 || bits == 32) && compression == 0)))
        throw ContentError("Unsupported BMP dimensions or encoding");

    const int pixelOffset = static_cast<int>(pixelOffsetU32);
    const int firstRow = rows ? std::clamp(rows->first, 0, height) : 0;
    const int rowCount = rows ? std::clamp(rows->second, 0, height - firstRow) : height;
    Base::Bytes rgba(static_cast<std::size_t>(width) * static_cast<std::size_t>(rowCount) * 4);
    std::array<std::array<std::uint8_t, 3>, 256> palette{};
    int paletteCount = 0;

    if (bits == 8) {
        const std::uint32_t dibHeaderSize = Unsigned(14);
        if (dibHeaderSize > static_cast<std::uint32_t>(pixelOffset - 14)) throw ContentError("Invalid BMP palette");
        const int paletteOffset = 14 + static_cast<int>(dibHeaderSize);
        const std::uint32_t specified = Unsigned(46);
        const int colors = specified == 0 ? 256 : specified <= 256 ? static_cast<int>(specified) : -1;
        if (colors <= 0 || static_cast<std::int64_t>(paletteOffset) + colors * 4 > pixelOffset)
            throw ContentError("Invalid BMP palette");
        for (int index = 0; index < colors; index++) {
            const int off = paletteOffset + index * 4;
            palette[static_cast<std::size_t>(index)] = {at(off + 2), at(off + 1), at(off)};
        }
        paletteCount = colors;
    }

    const auto SetPixel = [&](int x, int y, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
        if (x < 0 || x >= width || y < 0 || y >= height) throw ContentError("BMP run exceeds image bounds");
        const int row = (signedHeight > 0 ? height - 1 - y : y) - firstRow;
        if (row < 0 || row >= rowCount) return;
        const auto off = static_cast<std::size_t>(row * width + x) * 4;
        rgba[off] = r;
        rgba[off + 1] = g;
        rgba[off + 2] = b;
        rgba[off + 3] = a;
    };
    const auto IndexedPixel = [&](int x, int y, std::uint8_t index) {
        if (index >= paletteCount) throw ContentError("BMP references a missing palette color");
        const auto& c = palette[index];
        SetPixel(x, y, c[0], c[1], c[2], 255);
    };

    if (compression == 1) {
        int offset = pixelOffset;
        int x = 0;
        int y = 0;
        bool ended = false;
        for (int row = 0; row < height; row++)
            for (int column = 0; column < width; column++) IndexedPixel(column, row, 0);
        const auto Next = [&]() -> std::uint8_t {
            if (offset >= size) throw ContentError("Truncated BMP RLE stream");
            return at(offset++);
        };
        while (!ended) {
            const int count = Next();
            const std::uint8_t value = Next();
            if (count > 0) {
                for (int i = 0; i < count; i++) IndexedPixel(x++, y, value);
                continue;
            }
            switch (value) {
                case 0:
                    x = 0;
                    y++;
                    break;
                case 1: ended = true; break;
                case 2:
                    x += Next();
                    y += Next();
                    if (x > width || y >= height) throw ContentError("BMP delta exceeds image bounds");
                    break;
                default:
                    for (int i = 0; i < value; i++) {
                        const std::uint8_t index = Next();
                        IndexedPixel(x++, y, index);
                    }
                    if ((value & 1) != 0) Next();
                    break;
            }
        }
    } else {
        const std::int64_t strideLong = (static_cast<std::int64_t>(width) * bits + 31) / 32 * 4;
        if (strideLong * height > size - pixelOffset) throw ContentError("Truncated BMP pixel data");
        const int stride = static_cast<int>(strideLong);
        const int bytesPerPixel = bits / 8;
        bool useAlpha = false;
        bool anyNonOpaque = false;
        if (bits == 32) {
            for (int y = 0; y < height && (!useAlpha || !anyNonOpaque); y++) {
                for (int x = 0; x < width; x++) {
                    const std::uint8_t a = at(pixelOffset + y * stride + x * 4 + 3);
                    if (a != 0) useAlpha = true;
                    if (a != 255) anyNonOpaque = true;
                    if (useAlpha && anyNonOpaque) break;
                }
            }
        }
        hasAlpha_ = useAlpha && anyNonOpaque;
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                const int off = pixelOffset + y * stride + x * bytesPerPixel;
                if (bits == 8)
                    IndexedPixel(x, y, at(off));
                else
                    SetPixel(x, y, at(off + 2), at(off + 1), at(off), useAlpha ? at(off + 3) : std::uint8_t{255});
            }
        }
    }

    width_ = width;
    height_ = height;
    rgba_ = std::move(rgba);
}

SimsTarga::SimsTarga(Base::ByteSpan data) {
    if (Base::GsImage::Is(data.data(), data.size())) {
        const auto view = Base::GsImage::Read(data.data(), data.size());
        if (!view) throw ContentError("Truncated picture");
        width_ = view->Width;
        height_ = view->Height;
        rgba_ = Base::GsImage::ToRgba(*view, 0, width_);
        return;
    }
    if (data.size() < 18) throw ContentError("Truncated TGA header");

    const auto Word = [&](std::size_t off) { return data[off] | (data[off + 1] << 8); };

    const int kind = data[2];
    const int baseKind = kind >= 9 ? kind - 8 : kind;
    const int width = Word(12);
    const int height = Word(14);
    const int bits = data[16];
    const std::uint8_t descriptor = data[17];
    const int paletteStart = Word(3);
    const int paletteCount = Word(5);
    const int paletteBits = data[7];

    const bool validKind = kind == 1 || kind == 2 || kind == 3 || kind == 9 || kind == 10 || kind == 11;
    const bool validEncoding =
        (baseKind == 1 && data[1] == 1 && (bits == 8 || bits == 16) && paletteCount > 0 &&
         paletteStart + paletteCount <= 65536 && (paletteBits == 16 || paletteBits == 24 || paletteBits == 32)) ||
        (baseKind == 2 && data[1] == 0 && (bits == 16 || bits == 24 || bits == 32)) ||
        (baseKind == 3 && data[1] == 0 && (bits == 8 || bits == 16));
    if (!validKind || width <= 0 || height <= 0 || width > 4096 || height > 4096 || (descriptor & 0xC0) != 0 ||
        !validEncoding)
        throw ContentError("Unsupported TGA dimensions or encoding");

    std::size_t offset = 18u + data[0];
    const auto Next = [&]() -> std::uint8_t {
        if (offset >= data.size()) throw ContentError("Truncated TGA pixel data");
        return data[offset++];
    };

    struct Pixel {
        std::uint8_t R, G, B, A;
    };
    const auto ReadColor = [&](int depth, bool alpha) -> Pixel {
        if (depth == 16) {
            const int low = Next();
            const int high = Next();
            const int value = low | (high << 8);
            const auto Expand = [](int v) { return static_cast<std::uint8_t>((v & 31) * 255 / 31); };
            return {Expand(value >> 10), Expand(value >> 5), Expand(value),
                    static_cast<std::uint8_t>(alpha && (value & 0x8000) == 0 ? 0 : 255)};
        }
        const std::uint8_t blue = Next();
        const std::uint8_t green = Next();
        const std::uint8_t red = Next();
        const std::uint8_t opacity = depth == 32 ? Next() : std::uint8_t{255};
        return {red, green, blue, alpha ? opacity : std::uint8_t{255}};
    };

    std::vector<Pixel> palette;
    if (baseKind == 1) {
        palette.reserve(static_cast<std::size_t>(paletteCount));
        const bool paletteAlpha = paletteBits == 32 || (descriptor & 15) > 0;
        for (int i = 0; i < paletteCount; i++) palette.push_back(ReadColor(paletteBits, paletteAlpha));
    }

    const auto ReadPixel = [&]() -> Pixel {
        if (baseKind == 1) {
            int index = Next();
            if (bits == 16) index |= Next() << 8;
            if (index < paletteStart || index >= paletteStart + paletteCount)
                throw ContentError("TGA references a missing palette color");
            return palette[static_cast<std::size_t>(index - paletteStart)];
        }
        if (baseKind == 3) {
            const std::uint8_t value = Next();
            const std::uint8_t alpha = bits == 16 ? Next() : std::uint8_t{255};
            return {value, value, value, alpha};
        }
        return ReadColor(bits, (descriptor & 15) > 0);
    };

    const int totalPixels = width * height;
    Base::Bytes output(static_cast<std::size_t>(totalPixels) * 4);
    int position = 0;
    const auto Append = [&](Pixel value) {
        if (position >= totalPixels) throw ContentError("TGA run exceeds image bounds");
        const int row = position / width;
        const int column = position % width;
        const int x = (descriptor & 0x10) == 0 ? column : width - 1 - column;
        const int y = (descriptor & 0x20) != 0 ? row : height - 1 - row;
        const auto target = static_cast<std::size_t>(y * width + x) * 4;
        output[target] = value.R;
        output[target + 1] = value.G;
        output[target + 2] = value.B;
        output[target + 3] = value.A;
        position++;
    };

    while (position < totalPixels) {
        if (kind < 9) {
            Append(ReadPixel());
            continue;
        }
        const std::uint8_t packet = Next();
        const int count = (packet & 0x7F) + 1;
        if (count > totalPixels - position) throw ContentError("TGA run exceeds image bounds");
        if ((packet & 0x80) != 0) {
            const Pixel value = ReadPixel();
            for (int i = 0; i < count; i++) Append(value);
        } else {
            for (int i = 0; i < count; i++) Append(ReadPixel());
        }
    }

    width_ = width;
    height_ = height;
    rgba_ = std::move(output);
}

namespace {

// The text as C# chars.
std::u16string Units(std::string_view text) {
    std::u16string units;
    units.reserve(text.size());
    for (std::size_t at = 0; at < text.size();) {
        const char32_t code = Base::NextCodePoint(text, at);
        if (code > 0xFFFF) {
            units.push_back(static_cast<char16_t>(0xD800 + ((code - 0x10000) >> 10)));
            units.push_back(static_cast<char16_t>(0xDC00 + ((code - 0x10000) & 0x3FF)));
        } else {
            units.push_back(static_cast<char16_t>(code));
        }
    }
    return units;
}

std::uint16_t Cp1252Code(std::uint16_t character) {
    constexpr std::pair<std::uint16_t, std::uint16_t> Map[] = {
        {0x20AC, 0x80}, {0x201A, 0x82}, {0x0192, 0x83}, {0x201E, 0x84}, {0x2026, 0x85}, {0x2020, 0x86},
        {0x2021, 0x87}, {0x02C6, 0x88}, {0x2030, 0x89}, {0x0160, 0x8A}, {0x2039, 0x8B}, {0x0152, 0x8C},
        {0x017D, 0x8E}, {0x2018, 0x91}, {0x2019, 0x92}, {0x201C, 0x93}, {0x201D, 0x94}, {0x2022, 0x95},
        {0x2013, 0x96}, {0x2014, 0x97}, {0x02DC, 0x98}, {0x2122, 0x99}, {0x0161, 0x9A}, {0x203A, 0x9B},
        {0x0153, 0x9C}, {0x017E, 0x9E}, {0x0178, 0x9F}};
    for (const auto& [from, to] : Map)
        if (from == character) return to;
    return 0;
}

std::uint16_t AsciiFallback(std::uint16_t code) {
    switch (code) {
        case 0x91: case 0x92: case 0x82: return 0x27;
        case 0x93: case 0x94: case 0x84: return 0x22;
        case 0x96: case 0x97: return 0x2D;
        case 0x85: return 0x2E;
        case 0x88: return 0x5E;
        case 0x8B: return 0x3C;
        case 0x95: return 0x2A;
        case 0x98: return 0x7E;
        case 0x99: return 0x54;
        case 0x9B: return 0x3E;
        case 0xA0: return 0x20;
        default: return 0;
    }
}

}  // namespace

std::shared_ptr<const SimsBitmapFont::Atlas> SimsBitmapFont::Shared(Atlas&& atlas) {
    static std::mutex lock;
    static std::vector<std::weak_ptr<const Atlas>> made;
    const std::lock_guard guard(lock);
    std::erase_if(made, [](const auto& other) { return other.expired(); });
    for (const auto& other : made)
        if (auto found = other.lock(); found && *found == atlas) return found;
    auto shared = std::make_shared<const Atlas>(std::move(atlas));
    made.push_back(shared);
    return shared;
}

SimsBitmapFont::SimsBitmapFont(Base::ByteSpan data) {
    const auto Value = [&](std::int64_t offset, int count) -> std::int64_t {
        if (offset < 0 || count <= 0 || count > 4 || offset > static_cast<std::int64_t>(data.size()) - count)
            throw ContentError("Truncated FFN font");
        std::int64_t v = 0;
        for (int i = 0; i < count; i++)
            v |= static_cast<std::int64_t>(data[static_cast<std::size_t>(offset + i)]) << (i * 8);
        return v;
    };
    const auto length = static_cast<std::int64_t>(data.size());

    if (length < 32 || length > 16 * 1024 * 1024 || data[0] != 'F' || data[1] != 'N' || data[2] != 'T' ||
        data[3] != 'F' || Value(4, 4) != length || Value(8, 2) != 101)
        throw ContentError("Unsupported FFN font header");

    const int count = static_cast<int>(Value(10, 2));
    const std::int64_t table = Value(20, 4);
    const std::int64_t atlas = Value(28, 4);
    if (count <= 0 || count > 256 || table < 32 || table > length - count * 11 || atlas < table + count * 11 ||
        atlas > length - 16 || Value(atlas, 4) != 0x7A)
        throw ContentError("Unsupported FFN glyph table or atlas");

    const int width = static_cast<int>(Value(atlas + 4, 2));
    const int height = static_cast<int>(Value(atlas + 6, 2));
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096 || (width & 1) != 0 ||
        static_cast<std::int64_t>(width) * height / 2 != length - atlas - 16)
        throw ContentError("Invalid FFN atlas dimensions");

    std::unordered_map<std::uint16_t, Glyph> records;
    for (int index = 0; index < count; index++) {
        const std::int64_t offset = table + index * 11;
        const auto code = static_cast<std::uint16_t>(Value(offset, 2));
        const int w = static_cast<int>(Value(offset + 2, 1));
        const int h = static_cast<int>(Value(offset + 3, 1));
        const int x = static_cast<int>(Value(offset + 4, 2));
        const int y = static_cast<int>(Value(offset + 6, 2));
        const int dx = static_cast<std::int8_t>(data[static_cast<std::size_t>(offset + 9)]);
        const int dy = static_cast<std::int8_t>(data[static_cast<std::size_t>(offset + 10)]);
        if (records.count(code) || w <= 0 || h <= 0 || x + w > width || y + h > height)
            throw ContentError("Invalid FFN glyph rectangle");
        records[code] = Glyph{w, h, x, y, dx, dy, w + dx};
    }

    int minimumY = 0;
    int maximumBottom = INT32_MIN;
    std::int64_t totalWidth = 0;
    int measured = 0;
    for (const auto& [code, g] : records) {
        if (code == 160) continue;
        measured++;
        minimumY = std::min(minimumY, g.OffsetY);
        maximumBottom = std::max(maximumBottom, g.Height + g.OffsetY);
        totalWidth += g.Width;
    }
    if (measured == 0) throw ContentError("FFN font has no measurable glyphs");

    lineHeight_ = maximumBottom - minimumY;
    spaceAdvance_ = static_cast<int>(std::floor(0.5 * static_cast<double>(totalWidth) / measured + 0.5));
    for (auto& [code, g] : records) g.OffsetY -= minimumY;
    Atlas made;
    made.Glyphs = std::move(records);

    Base::Bytes& coverage = made.Coverage;
    coverage.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (std::size_t index = 0; index < coverage.size(); index++) {
        const std::uint8_t packed = data[static_cast<std::size_t>(atlas) + 16 + index / 2];
        const int nibble = (index & 1) == 0 ? packed >> 4 : packed & 15;
        coverage[index] = static_cast<std::uint8_t>(nibble * 17);
    }
    atlas_ = Shared(std::move(made));
    width_ = width;
    height_ = height;

    const auto Cover = [&](int x, int y) {
        return static_cast<float>(atlas_->Coverage[static_cast<std::size_t>(y * width + x)]) * (1.0f / 255.0f);
    };
    const auto TryMeasureVerticalInk = [&](const Glyph& g, float& span, float& bottom) {
        std::vector<float> rowMax(static_cast<std::size_t>(g.Height));
        float peak = 0;
        for (int ry = 0; ry < g.Height; ry++) {
            float rm = 0;
            for (int rx = 0; rx < g.Width; rx++) rm = std::max(rm, Cover(g.X + rx, g.Y + ry));
            rowMax[static_cast<std::size_t>(ry)] = rm;
            peak = std::max(peak, rm);
        }
        if (peak <= 0.10f) return false;

        // 50%-of-peak avoids 7pt/8pt FFN nibble-peak < 1.0 shrinkage while matching 1x cap stroke bounds.
        const float halfPeak = 0.50f * peak;
        int first = -1, last = -1;
        for (int ry = 0; ry < g.Height; ry++) {
            if (rowMax[static_cast<std::size_t>(ry)] >= halfPeak) {
                if (first < 0) first = ry;
                last = ry;
            }
        }
        if (first < 0) return false;

        const auto row = [&](int ry) { return rowMax[static_cast<std::size_t>(ry)]; };
        const float prevCov = first > 0 ? row(first - 1) : 0.0f;
        const float topFrac = row(first) > prevCov + 1e-4f ? (row(first) - halfPeak) / (row(first) - prevCov) : 0.5f;
        const float yTop = static_cast<float>(g.OffsetY + first) + 0.5f - topFrac;
        const float nextCov = last + 1 < g.Height ? row(last + 1) : 0.0f;
        const float botFrac = row(last) > nextCov + 1e-4f ? (row(last) - halfPeak) / (row(last) - nextCov) : 0.5f;
        const float yBot = static_cast<float>(g.OffsetY + last) + 0.5f + botFrac;
        span = std::max(2.0f, yBot - yTop);
        bottom = yBot;
        return true;
    };

    float capSpanSum = 0;
    float capBottomSum = 0;
    int capCount = 0;
    const auto MeasureCaps = [&](std::string_view letters) {
        for (const char ch : letters) {
            const auto found = atlas_->Glyphs.find(static_cast<std::uint16_t>(ch));
            float span = 0, bottom = 0;
            if (found != atlas_->Glyphs.end() && TryMeasureVerticalInk(found->second, span, bottom)) {
                capSpanSum += span;
                capBottomSum += bottom;
                capCount++;
            }
        }
    };
    MeasureCaps("HELM");
    if (capCount == 0) MeasureCaps("PAU");
    const auto line = static_cast<float>(lineHeight_);
    capInkSpanPx_ = capCount > 0 ? std::max(3.0f, capSpanSum / static_cast<float>(capCount))
                                 : std::max(3.0f, line * 0.50f);
    const float rawCapBottom = capCount > 0 ? std::max(3.0f, capBottomSum / static_cast<float>(capCount))
                                            : std::max(3.0f, line * 0.74f);
    const float maxSafeCapBottom = line < capInkSpanPx_ * 1.30f
                                       ? std::max(3.0f, line - 1.0f)
                                       : std::max(3.0f, line - std::max(2.2f, capInkSpanPx_ * 0.34f));
    capBottomPx_ = std::min(rawCapBottom, maxSafeCapBottom);
}

const SimsBitmapFont::Glyph* SimsBitmapFont::TryResolveGlyph(std::uint16_t character,
                                                             std::uint16_t& resolvedCode) const {
    const auto TryGet = [&](std::uint16_t code) -> const Glyph* {
        const auto found = atlas_->Glyphs.find(code);
        if (found == atlas_->Glyphs.end()) return nullptr;
        resolvedCode = code;
        return &found->second;
    };
    if (const auto* glyph = TryGet(character)) return glyph;
    const std::uint16_t cp1252 = Cp1252Code(character);
    if (cp1252 != 0)
        if (const auto* glyph = TryGet(cp1252)) return glyph;
    const std::uint16_t ascii = AsciiFallback(cp1252 != 0 ? cp1252 : character);
    if (ascii != 0)
        if (const auto* glyph = TryGet(ascii)) return glyph;
    if (const auto* glyph = TryGet(63)) return glyph;
    resolvedCode = 0;
    return nullptr;
}

bool SimsBitmapFont::CanRenderText(std::string_view text) const {
    for (const char16_t ch : Units(text)) {
        if (ch == u' ') continue;
        std::uint16_t resolvedCode = 0;
        if (!TryResolveGlyph(ch, resolvedCode) || (resolvedCode == 63 && ch != u'?')) return false;
    }
    return true;
}

int SimsBitmapFont::Advance(std::uint16_t character) const {
    if (character == 32) return spaceAdvance_;
    std::uint16_t resolvedCode = 0;
    const auto* glyph = TryResolveGlyph(character, resolvedCode);
    return glyph ? glyph->Advance : spaceAdvance_;
}

int SimsBitmapFont::TextWidth(std::string_view text) const {
    int total = 0;
    for (const char16_t ch : Units(text)) total += Advance(ch);
    return total;
}

std::vector<std::string> SimsBitmapFont::WrappedLines(std::string_view text, int width) const {
    if (width <= 0 || Base::Utf16Length(text) > 8192) throw ContentError("Invalid bitmap font paragraph");

    std::vector<std::string> lines;
    std::string line;
    std::size_t at = 0;
    while (true) {
        // One paragraph: up to \r\n, \r or \n.
        const std::size_t end = std::min(text.find_first_of("\r\n", at), text.size());
        const std::string_view paragraph = text.substr(at, end - at);
        line.clear();
        for (std::size_t start = paragraph.find_first_not_of(" \t"); start != std::string_view::npos;) {
            const std::size_t stop = paragraph.find_first_of(" \t", start);
            const std::string_view word = paragraph.substr(start, stop - start);
            start = stop == std::string_view::npos ? stop : paragraph.find_first_not_of(" \t", stop);

            std::string candidate = line;
            if (!candidate.empty()) candidate += ' ';
            candidate += word;
            if (TextWidth(candidate) <= width && Base::Utf16Length(candidate) <= 512) {
                line = std::move(candidate);
                continue;
            }
            if (!line.empty()) {
                lines.push_back(std::move(line));
                line.clear();
            }
            for (std::size_t next = 0; next < word.size();) {
                const std::size_t from = next;
                Base::NextCodePoint(word, next);
                const std::string_view character = word.substr(from, next - from);
                std::string longer = line;
                longer += character;
                if (!line.empty() && (TextWidth(longer) > width || Base::Utf16Length(longer) > 512)) {
                    lines.push_back(std::move(line));
                    line.clear();
                }
                line += character;
            }
        }
        lines.push_back(line);
        if (end == text.size()) break;
        at = end + (text.substr(end, 2) == "\r\n" ? 2 : 1);
    }

    if (lines.size() > 512) throw ContentError("Bitmap font paragraph has too many lines");
    return lines;
}

SimsBitmapFont::Raster SimsBitmapFont::Rasterize(std::string_view text, Color color) const {
    return RasterizeBitmap1x(text, color, 3);
}

SimsBitmapFont::Raster SimsBitmapFont::RasterizeBitmap1x(std::string_view text, Color color, int margin) const {
    const std::u16string units = Units(text);
    if (units.size() > 512 || text.find_first_of("\r\n") != std::string_view::npos)
        throw ContentError("Invalid bitmap font label");
    if (margin < 0) throw Base::ArgumentOutOfRangeException("margin");

    const int width = std::max(1, TextWidth(text) + 2 * margin);
    const int height = lineHeight_ + 2 * margin;
    if (width > 8192 || height <= 0 || height > 1024) throw ContentError("Bitmap font label exceeds size limits");

    Base::Bytes output(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
    int cursor = margin;
    for (const char16_t ch : units) {
        std::uint16_t resolvedCode = 0;
        if (const Glyph* glyph = ch != 32 ? TryResolveGlyph(ch, resolvedCode) : nullptr) {
            for (int y = 0; y < glyph->Height; y++) {
                for (int x = 0; x < glyph->Width; x++) {
                    const int targetX = cursor + glyph->OffsetX + x;
                    const int targetY = margin + glyph->OffsetY + y;
                    if (targetX < 0 || targetY < 0 || targetX >= width || targetY >= height) continue;
                    const auto off = static_cast<std::size_t>(targetY * width + targetX) * 4;
                    output[off] = color.R;
                    output[off + 1] = color.G;
                    output[off + 2] = color.B;
                    output[off + 3] = atlas_->Coverage[static_cast<std::size_t>((glyph->Y + y) * width_ + glyph->X + x)];
                }
            }
        }
        cursor += Advance(ch);
    }
    return {width, height, std::move(output)};
}

Base::Bytes SimsBitmapFont::RasterizeGs(std::string_view text, Color color, int margin) const {
    const std::u16string units = Units(text);
    if (units.size() > 512 || text.find_first_of("\r\n") != std::string_view::npos)
        throw ContentError("Invalid bitmap font label");
    if (margin < 0) throw Base::ArgumentOutOfRangeException("margin");

    const int width = std::max(1, TextWidth(text) + 2 * margin);
    const int height = lineHeight_ + 2 * margin;
    if (width > Base::GsImage::MaxSide || height <= 0 || height > Base::GsImage::MaxSide)
        throw ContentError("Bitmap font label exceeds size limits");

    Base::Bytes indices(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    int cursor = margin;
    for (const char16_t ch : units) {
        std::uint16_t resolvedCode = 0;
        if (const Glyph* glyph = ch != 32 ? TryResolveGlyph(ch, resolvedCode) : nullptr) {
            for (int y = 0; y < glyph->Height; y++) {
                for (int x = 0; x < glyph->Width; x++) {
                    const int targetX = cursor + glyph->OffsetX + x;
                    const int targetY = margin + glyph->OffsetY + y;
                    if (targetX < 0 || targetY < 0 || targetX >= width || targetY >= height) continue;
                    indices[static_cast<std::size_t>(targetY * width + targetX)] = static_cast<std::uint8_t>(
                        atlas_->Coverage[static_cast<std::size_t>((glyph->Y + y) * width_ + glyph->X + x)] / 17);
                }
            }
        }
        cursor += Advance(ch);
    }
    // The palette entries are what CreateImage makes of the colour at each coverage.
    Base::Bytes ramp(16 * 4);
    for (int level = 0; level < 16; level++) {
        auto* pixel = &ramp[static_cast<std::size_t>(level) * 4];
        pixel[0] = color.R, pixel[1] = color.G, pixel[2] = color.B, pixel[3] = static_cast<std::uint8_t>(level * 17);
    }
    ramp = SpritePixels::PremultipliedSRGB(std::move(ramp));
    std::uint32_t palette[16];
    for (int level = 0; level < 16; level++)
        palette[level] = Base::GsImage::Entry(&ramp[static_cast<std::size_t>(level) * 4]);
    return Base::GsImage::Make(indices.data(), width, height, palette, 16);
}

SimsBitmapFont::HiDpiRaster SimsBitmapFont::RasterizeHiDpi(std::string_view text, Color color,
                                                           int logicalMargin) const {
#ifdef _EE
    auto made = RasterizeGs(text, color, logicalMargin);
    const auto view = Base::GsImage::Read(made);
    return {view->Width, view->Height, view->Width, view->Height, {}, std::move(made)};
#else
    Raster classic = RasterizeBitmap1x(text, color, logicalMargin);
    return {classic.Width, classic.Height, classic.Width, classic.Height, std::move(classic.Rgba), {}};
#endif
}

}  // namespace SimsSDL
