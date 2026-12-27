#include "SimsSDL/UI/UITexture.hpp"

#include "Base/PaletteImage.hpp"
#include "Base/Zlib.hpp"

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
    if (count < 1024 || count * 4 != pixels_.size() || count != static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_)) return;  // not worth the trouble
    auto packed = Base::PaletteImage::Pack(pixels_.data(), count);
    // The fastest level: flat art and text shrink well at any.
    Base::Bytes deflated = Base::ZlibCompress(packed ? *packed : pixels_, 1);
    if (!packed && deflated.size() > pixels_.size() / 4 * 3) return;  // not worth the trouble
    packedRgba_ = !packed;
    packed_ = std::move(deflated);
    packed_.shrink_to_fit();
    Base::Bytes().swap(pixels_);
}

void UITexture::Unpack() const {
    if (packed_.empty()) return;
    const std::size_t count = static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
    if (packedRgba_) {
        pixels_ = Base::ZlibDecompress(packed_, count * 4);
        Base::Bytes().swap(packed_);
        return;
    }
    const Base::Bytes indexed = Base::ZlibDecompress(packed_, 2 + 256 * 4 + count);  // at most, with 256 colours
    pixels_ = *Base::PaletteImage::Unpack(indexed.data(), indexed.size(), count);
    Base::Bytes().swap(packed_);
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
