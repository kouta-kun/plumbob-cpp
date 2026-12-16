#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"

#include <algorithm>
#include <array>
#include <cmath>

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

}  // namespace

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
