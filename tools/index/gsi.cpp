#include "tools/index/gsi.hpp"

#include <array>
#include <cstdio>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/GsImage.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSimulation/BitmapCodec.hpp"

namespace {

namespace Image = Base::GsImage;
using SimsSimulation::BitmapCodec;

// Each as the renderer makes a texture of the bitmap (LotRenderer::LoadTextures and ps2/gs.cpp), so that the picture
// drawn is the same.
Base::Bytes Convert(const Base::Bytes& file, char use) {
    if (use != 't') throw Base::InvalidDataException("unknown use of a picture");
    if (const auto indexed = BitmapCodec::ReadIndexed(file)) {
        if (indexed->Width > Image::MaxSide || indexed->Height > Image::MaxSide) return {};
        return Image::FromIndexed(indexed->Indices.data(), indexed->Width, indexed->Height, indexed->Palette.data(),
                                  static_cast<int>(indexed->Palette.size() / 3));
    }
    auto decoded = BitmapCodec::Read(file);
    if (decoded.Width > Image::MaxSide || decoded.Height > Image::MaxSide) return {};
    const auto pixels = SimsSDL::SpritePixels::PremultipliedSRGB(std::move(decoded.Rgba), false, false, true,
                                                                 decoded.Width, decoded.Height);
    return Image::FromPremultiplied(pixels.data(), decoded.Width, decoded.Height);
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
