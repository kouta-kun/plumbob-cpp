// RGBA pictures of at most 256 colours as indices and a palette, a quarter of the size. Lossless.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>

#include "Base/Memory.hpp"

namespace Base::PaletteImage {

// Two bytes of colour count, the colours, then an index a pixel. Nothing when there are more than 256 colours.
inline std::optional<Bytes> Pack(const std::uint8_t* rgba, std::size_t pixels) {
    constexpr std::size_t Slots = 1024;
    std::array<std::uint32_t, Slots> colors{};
    std::array<std::int16_t, Slots> index;
    index.fill(-1);
    std::array<std::uint32_t, 256> palette;
    std::size_t count = 0;
    Bytes indices(pixels);
    for (std::size_t i = 0; i < pixels; i++) {
        std::uint32_t color;
        std::memcpy(&color, rgba + i * 4, 4);
        std::size_t slot = (color * 2654435761u) >> 22;
        while (index[slot] >= 0 && colors[slot] != color) slot = (slot + 1) % Slots;
        if (index[slot] < 0) {
            if (count == 256) return std::nullopt;
            colors[slot] = color;
            index[slot] = static_cast<std::int16_t>(count);
            palette[count++] = color;
        }
        indices[i] = static_cast<std::uint8_t>(index[slot]);
    }
    Bytes packed(2 + count * 4 + pixels);
    packed[0] = static_cast<std::uint8_t>(count & 0xFF);
    packed[1] = static_cast<std::uint8_t>(count >> 8);
    std::memcpy(packed.data() + 2, palette.data(), count * 4);
    std::memcpy(packed.data() + 2 + count * 4, indices.data(), pixels);
    return packed;
}

// The RGBA pixels of what Pack made; nothing when the bytes are not that for this many pixels.
inline std::optional<Bytes> Unpack(const std::uint8_t* packed, std::size_t size, std::size_t pixels) {
    if (size < 2) return std::nullopt;
    const std::size_t count = packed[0] | (static_cast<std::size_t>(packed[1]) << 8);
    if (count > 256 || size != 2 + count * 4 + pixels) return std::nullopt;
    const std::uint8_t* indices = packed + 2 + count * 4;
    Bytes rgba(pixels * 4);
    for (std::size_t i = 0; i < pixels; i++) {
        if (indices[i] >= count) return std::nullopt;
        std::memcpy(rgba.data() + i * 4, packed + 2 + std::size_t{indices[i]} * 4, 4);
    }
    return rgba;
}

}  // namespace Base::PaletteImage
