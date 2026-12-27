// Pictures at half the width and height (rounded up), for renderers short of memory. A half pixel is one of the up to
// four it stands for, so nothing new comes in: not a colour, not a depth.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace Base::HalfImage {

constexpr int Half(int size) { return (size + 1) / 2; }

// channels 4: RGBA. A half pixel is opaque when at least half of its block is, which keeps lines one pixel wide.
// channels 1: depth, 255 for none. Any depth wins, so every pixel the colours keep has one.
inline std::vector<std::uint8_t> Halve(const std::uint8_t* full, int width, int height, int channels) {
    const int halfWidth = Half(width), halfHeight = Half(height);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(halfWidth) * halfHeight * channels);
    constexpr int Order[4][2] = {{1, 1}, {0, 0}, {1, 0}, {0, 1}};
    for (int y = 0; y < halfHeight; y++)
        for (int x = 0; x < halfWidth; x++) {
            const std::uint8_t *solid = nullptr, *clear = nullptr;
            int solids = 0, all = 0;
            for (const auto& [dx, dy] : Order) {
                const int fx = 2 * x + dx, fy = 2 * y + dy;
                if (fx >= width || fy >= height) continue;
                const std::uint8_t* pixel = full + (static_cast<std::size_t>(fy) * width + fx) * channels;
                const bool there = channels == 4 ? pixel[3] != 0 : pixel[0] != 255;
                all++;
                solids += there;
                auto& first = there ? solid : clear;
                if (!first) first = pixel;
            }
            const bool keep = solid && (channels == 1 || 2 * solids >= all);
            std::memcpy(&out[(static_cast<std::size_t>(y) * halfWidth + x) * channels], keep ? solid : clear,
                        static_cast<std::size_t>(channels));
        }
    return out;
}

// Back to width x height, each half pixel over its block. Halve of the result gives the half picture again.
inline std::vector<std::uint8_t> Double(const std::uint8_t* half, int width, int height, int channels) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(width) * height * channels);
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++)
            std::memcpy(&out[(static_cast<std::size_t>(y) * width + x) * channels],
                        half + (static_cast<std::size_t>(y / 2) * Half(width) + x / 2) * channels,
                        static_cast<std::size_t>(channels));
    return out;
}

}  // namespace Base::HalfImage
