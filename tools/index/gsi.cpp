#include "tools/index/gsi.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/GsImage.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSimulation/BitmapCodec.hpp"

namespace {

namespace Image = Base::GsImage;
using SimsSimulation::BitmapCodec;

using SimsSDL::SpritePixels;

// From straight-alpha pixels, as CreateImage (SimsSDL/UI/UIDraw.cpp) makes a texture of them.
Base::Bytes Picture(int width, int height, Base::Bytes rgba, bool magenta, bool blue = false) {
    if (width > Image::MaxSide || height > Image::MaxSide) return {};
    const auto pixels = SpritePixels::PremultipliedSRGB(std::move(rgba), magenta, blue);
    auto made = Image::FromPremultiplied(pixels.data(), width, height);
    if (magenta) made[11] |= Image::Keyed;
    return made;
}

bool Keyed(const std::uint8_t* p) { return p[0] >= 180 && p[1] <= 70 && p[2] >= 180; }

// A Sim texture, as the renderer makes one of the bitmap (LotRenderer::LoadTextures).
Base::Bytes SimTexture(const Base::Bytes& file) {
    if (const auto indexed = BitmapCodec::ReadIndexed(file)) {
        if (indexed->Width > Image::MaxSide || indexed->Height > Image::MaxSide) return {};
        return Image::FromIndexed(indexed->Indices.data(), indexed->Width, indexed->Height, indexed->Palette.data(),
                                  static_cast<int>(indexed->Palette.size() / 3));
    }
    auto decoded = BitmapCodec::Read(file);
    if (decoded.Width > Image::MaxSide || decoded.Height > Image::MaxSide) return {};
    const auto pixels = SpritePixels::PremultipliedSRGB(std::move(decoded.Rgba), false, false, true, decoded.Width,
                                                        decoded.Height);
    return Image::FromPremultiplied(pixels.data(), decoded.Width, decoded.Height);
}

// An animation frame of a neighborhood: the box around what is not the key colour (OriginalNeighborhoodOverlay).
Base::Bytes Cropped(const Base::Bytes& file) {
    const SimsSDL::SimsBitmap bitmap(file);
    const int width = bitmap.Width(), height = bitmap.Height();
    int left = width, top = height, right = 0, bottom = 0;
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            if (Keyed(&bitmap.Rgba()[(static_cast<std::size_t>(y) * width + x) * 4])) continue;
            left = std::min(left, x), top = std::min(top, y);
            right = std::max(right, x + 1), bottom = std::max(bottom, y + 1);
        }
    if (left >= right) left = 0, top = 0, right = 1, bottom = 1;  // all key: one clear pixel
    Base::Bytes box;
    for (int y = top; y < bottom; y++) {
        const auto from = bitmap.Rgba().begin() + static_cast<std::ptrdiff_t>(y * width + left) * 4;
        box.insert(box.end(), from, from + static_cast<std::ptrdiff_t>(right - left) * 4);
    }
    auto made = Picture(right - left, bottom - top, std::move(box), true);
    if (!made.empty()) Image::SetBox(made, left, top, width, height);
    return made;
}

// The hover popup's tiles with their alpha worked out for drawing over the map in linear light, by the alpha of the
// popup's background (OriginalNeighborhoodOverlay). The request: that bitmap's length, it, and the TGA.
Base::Bytes Tiler(const Base::Bytes& both) {
    const auto length = Base::BinaryPrimitives::ReadUInt32LittleEndian(both);
    if (length > both.size() - 4) throw Base::InvalidDataException("truncated request");
    const auto coverage = [](float gamma) {
        const float clamped = std::clamp(gamma, 0.0f, 1.0f);
        return clamped <= 0.0f || clamped >= 1.0f ? clamped : 1.0f - std::pow(1.0f - clamped, 1.8f);
    };
    const SimsSDL::SimsBitmap alpha(Base::ByteSpan(both).subspan(4, length));
    const float interior =
        alpha.Rgba()[static_cast<std::size_t>((alpha.Height() / 2) * alpha.Width() + alpha.Width() / 2) * 4] / 255.0f;
    const SimsSDL::SimsTarga tiler(Base::ByteSpan(both).subspan(4 + length));
    auto rgba = tiler.Rgba();
    const float opacity = coverage(interior);
    if (opacity > 0.0f)
        for (std::size_t i = 0; i < rgba.size(); i += 4) {
            const auto raw = rgba[i + 3];
            if (raw == 0 || raw == 255) continue;
            rgba[i + 3] = static_cast<std::uint8_t>(
                std::clamp(std::nearbyint(255.0f * coverage(raw / 255.0f * interior) / opacity), 0.0f, 255.0f));
        }
    return Picture(tiler.Width(), tiler.Height(), std::move(rgba), false);
}

Base::Bytes Convert(const Base::Bytes& file, char use) {
    if (use == 'r') return Tiler(file);
    if (use == 't') return SimTexture(file);
    if (use == 'a') {
        const SimsSDL::SimsTarga targa(file);
        return Picture(targa.Width(), targa.Height(), targa.Rgba(), false);
    }
    if (use == 'n') return Cropped(file);
    if (use >= '0' && use <= '9') {  // a strip of 75 rows of a neighborhood's background
        const SimsSDL::SimsBitmap bitmap(file, std::pair{(use - '0') * 75, 75});
        const int rows = std::min(75, bitmap.Height() - (use - '0') * 75);
        if (rows <= 0) return {};
        return Picture(bitmap.Width(), rows, bitmap.Rgba(), false);
    }
    if (use == 'l') {  // largeback.bmp: one column of it is used
        const SimsSDL::SimsBitmap header(file, std::pair{0, 0});
        if (header.Width() < 64 || header.Height() < 64) return {};
        const auto column = BitmapCodec::ReadColumns(file, std::min(32, header.Width() - 1), 1);
        const int height = column.Height;
        Base::Bytes frame(static_cast<std::size_t>(64 * height) * 4, 255);
        for (int y = 0; y < height; y++) {
            const auto from = static_cast<std::size_t>(std::clamp(y, 16, std::max(16, height - 17))) * 4;
            for (int x = 0; x < 64; x++)
                std::copy_n(column.Rgba.data() + from, 3, frame.data() + static_cast<std::size_t>(y * 64 + x) * 4);
        }
        return Picture(64, height, std::move(frame), false);
    }
    const SimsSDL::SimsBitmap bitmap(file);
    const int width = bitmap.Width(), height = bitmap.Height();
    switch (use) {
        case 'u': return Picture(width, height, bitmap.Rgba(), true);
        case 'i': return Picture(width, height, bitmap.Rgba(), true, true);  // IconFrame.bmp: blue is clear too
        case 'f':  // catalog frames of 4 and 2 columns
        case 'g':
            return Picture(width, height,
                           SpritePixels::MaskIconFrameCorners(bitmap.Rgba(), width, height, use == 'f' ? 4 : 2, 1), true);
        case 'p': {  // a balloon, with a keyed border so that sampling does not take the other edge's colour
            if (width != 64 || height != 64) return Picture(width, height, bitmap.Rgba(), true);
            Base::Bytes padded(66 * 66 * 4, 255);
            for (std::size_t at = 1; at < padded.size(); at += 4) padded[at] = 0;
            for (int y = 0; y < 64; y++)
                std::copy_n(bitmap.Rgba().data() + y * 64 * 4, 64 * 4, padded.data() + ((y + 1) * 66 + 1) * 4);
            return Picture(66, 66, std::move(padded), true);
        }
        case 'o': {  // PeopleTemplate.bmp with the faces cut out, for the family creation screen
            if (width != 180 || height != 45) return {};
            auto rgba = bitmap.Rgba();
            for (int column = 0; column < 4; column++)
                for (int y = 0; y < 41; y++)
                    for (int x = 0; x < 35; x++)
                        if ((x != 0 && x != 34) || (y != 0 && y != 40))
                            std::fill_n(rgba.begin() + ((2 + y) * 180 + column * 45 + 5 + x) * 4, 4, std::uint8_t{0});
            return Picture(width, height, std::move(rgba), true);
        }
        default: throw Base::InvalidDataException("unknown use of a picture");
    }
}

}  // namespace

int ConvertPictures() {
    for (;;) {
        std::array<std::uint8_t, 5> header;
        if (std::fread(header.data(), 1, header.size(), stdin) != header.size()) return 0;
        Base::Bytes file(Base::BinaryPrimitives::ReadUInt32LittleEndian(header));
        if (std::fread(file.data(), 1, file.size(), stdin) != file.size()) return 1;
        Base::Bytes made;
        try {
            made = Convert(file, static_cast<char>(header[4]));
        } catch (const Base::Exception& error) {
            std::fprintf(stderr, "sims_index: a picture stays as it is: %s\n", error.what());
        }
        std::array<std::uint8_t, 4> size;
        Base::BinaryPrimitives::WriteInt32LittleEndian(size, static_cast<std::int32_t>(made.size()));
        std::fwrite(size.data(), 1, size.size(), stdout);
        std::fwrite(made.data(), 1, made.size(), stdout);
        std::fflush(stdout);
    }
}
