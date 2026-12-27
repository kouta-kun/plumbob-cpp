#include "SimsSDL/UI/UITexture.hpp"

#include "Base/GsImage.hpp"
#include "Base/PaletteImage.hpp"
#include "Base/Zlib.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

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

UITexture::UITexture(std::shared_ptr<const Base::Bytes> picture) : width_(0), height_(0), native_(std::move(picture)) {
    const auto view = Base::GsImage::Read(*native_);
    if (!view) throw ContentError("Truncated picture");
    width_ = view->Width;
    height_ = view->Height;
    // Much of the interface is loaded long before it is drawn, if it ever is: the larger pictures wait deflated.
    if (native_->size() < 2048) return;
    Base::Bytes deflated = Base::ZlibCompress(*native_, 1);
    if (deflated.size() > native_->size() / 4 * 3) return;
    deflated.shrink_to_fit();
    nativeSize_ = native_->size();
    packed_ = std::move(deflated);
    native_.reset();
}

std::shared_ptr<const Base::Bytes> UITexture::Native() const {
    if (nativeSize_) {
        native_ = std::make_shared<const Base::Bytes>(Base::ZlibDecompress(packed_, nativeSize_));
        Base::Bytes().swap(packed_);
        nativeSize_ = 0;
    }
    return native_;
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
    if (Native() && pixels_.empty()) {
        auto view = *Base::GsImage::Read(*native_);
        view.Flags = 0;  // clear stays clear
        pixels_ = SpritePixels::PremultipliedSRGB(Base::GsImage::ToRgba(view, 0, view.Width));
        return;
    }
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
    native_.reset();  // the pixels are the picture from now on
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
