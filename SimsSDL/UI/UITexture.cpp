#include "SimsSDL/UI/UITexture.hpp"

#include <array>
#include <cstring>
#include <utility>

namespace SimsSDL {

UITexture::UITexture(int width, int height)
    : width_(width), height_(height),
      pixels_(static_cast<std::size_t>(std::max(0, width)) * static_cast<std::size_t>(std::max(0, height)) * 4) {}

UITexture::UITexture(int width, int height, Base::Bytes pixels)
    : width_(width), height_(height), pixels_(std::move(pixels)) {
    Pack();
}

void UITexture::Pack() {
    const std::size_t count = pixels_.size() / 4;
    if (count < 1024 || pixels_.size() % 4 != 0) return;  // not worth the trouble
    constexpr std::size_t Slots = 1024;
    std::array<std::uint32_t, Slots> colors{};
    std::array<std::int16_t, Slots> index;
    index.fill(-1);
    Base::Bytes indices(count), palette;
    palette.reserve(256 * 4);
    for (std::size_t i = 0; i < count; i++) {
        std::uint32_t color;
        std::memcpy(&color, pixels_.data() + i * 4, 4);
        std::size_t slot = (color * 2654435761u) >> 22;
        while (index[slot] >= 0 && colors[slot] != color) slot = (slot + 1) % Slots;
        if (index[slot] < 0) {
            if (palette.size() == 256 * 4) return;  // too many colours: stays as it is
            colors[slot] = color;
            index[slot] = static_cast<std::int16_t>(palette.size() / 4);
            palette.insert(palette.end(), pixels_.data() + i * 4, pixels_.data() + i * 4 + 4);
        }
        indices[i] = static_cast<std::uint8_t>(index[slot]);
    }
    indices_ = std::move(indices);
    palette_ = Base::Bytes(palette.begin(), palette.end());
    Base::Bytes().swap(pixels_);
}

void UITexture::Unpack() const {
    if (indices_.empty()) return;
    pixels_.resize(indices_.size() * 4);
    for (std::size_t i = 0; i < indices_.size(); i++)
        std::memcpy(pixels_.data() + i * 4, palette_.data() + std::size_t{indices_[i]} * 4, 4);
    Base::Bytes().swap(indices_);
    Base::Bytes().swap(palette_);
}

void UITexture::Replace(UIRegion region, int, Base::ByteSpan bytes, int bytesPerRow) {
    if (region.X < 0 || region.Y < 0 || region.Width < 0 || region.Height < 0) return;
    if (region.Width == 0 || region.Height == 0) {
        version_++;
        return;
    }
    if (released_) {  // nothing replaces a released texture today; what is not replaced reads as clear
        pixels_.assign(static_cast<std::size_t>(std::max(0, width_)) * static_cast<std::size_t>(std::max(0, height_)) * 4, 0);
        released_ = false;
    }
    Unpack();
    const std::int64_t rowBytes = std::int64_t{region.Width} * 4;
    for (int row = 0; row < region.Height; row++) {
        const std::int64_t target = ((std::int64_t{region.Y} + row) * width_ + region.X) * 4;
        const std::int64_t source = std::int64_t{row} * bytesPerRow;
        if (target + rowBytes > static_cast<std::int64_t>(pixels_.size()) || source < 0 ||
            source + rowBytes > static_cast<std::int64_t>(bytes.size()))
            return;
        std::memcpy(pixels_.data() + target, bytes.data() + source, static_cast<std::size_t>(rowBytes));
    }
    version_++;
}

}  // namespace SimsSDL
