#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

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

Base::Bytes SpritePixels::PremultipliedSRGB(const Base::Bytes& pixels, bool decontaminateEdges, int width, int height) {
    if (pixels.size() % 4 != 0) throw ContentError("RGBA pixel data is not aligned");
    const auto& linear = SrgbToLinear();
    Base::Bytes output = pixels;
    bool hasSemiTransparent = false, hasOpaque = false;
    for (std::size_t offset = 0; offset < output.size(); offset += 4) {
        const auto alpha = output[offset + 3];
        if (alpha == 0)
            output[offset] = output[offset + 1] = output[offset + 2] = 0;
        else if (alpha >= 248)
            hasOpaque = true;
        else
            hasSemiTransparent = true;
    }

    const auto pixelCount = pixels.size() / 4;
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

}  // namespace SimsSDL
