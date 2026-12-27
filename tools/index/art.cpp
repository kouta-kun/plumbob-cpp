#include "tools/index/art.hpp"

#include <cstdio>

#include "Base/File.hpp"
#include "Base/GsImage.hpp"
#include "Base/HalfImage.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSimulation/ArtPictures.hpp"
#include "SimsSimulation/SceneExporter.hpp"

void WriteArtPictures(const std::string& game, const std::string& out) {
    SimsSimulation::ArtPictures::Writer writer;
    std::size_t asked = 0;
    SimsSimulation::SceneExporter::BakeArchitectureArt(
        game, [&](const std::string& name, std::uint32_t variant, int width, int height, const std::vector<std::uint8_t>& rgba) {
            // What the client does with the art: stored at half size (SceneExporter::StoreArt), made a texture of
            // (LotRenderer::LoadTextures).
            const bool halved = width >= 8 && height >= 8;
            const int w = halved ? Base::HalfImage::Half(width) : width, h = halved ? Base::HalfImage::Half(height) : height;
            const auto pixels = SimsSDL::SpritePixels::PremultipliedSRGB(
                halved ? Base::HalfImage::Halve(rgba.data(), width, height, 4) : rgba, false, false, true, w, h);
            if (name[0] == 'm') {  // a mask: two colours, clear and opaque (alpha all ones, whose top bit is what counts)
                Base::Bytes indices(static_cast<std::size_t>(w) * h);
                for (std::size_t i = 0; i < indices.size(); i++) indices[i] = pixels[i * 4 + 3] >= 128;
                constexpr std::uint32_t Palette[2] = {0, 0xFFFFFFFF};
                writer.Add(name, variant, width, height, Base::GsImage::Make(indices.data(), w, h, Palette, 2));
            } else {
                writer.Add(name, variant, width, height, Base::GsImage::FromPremultiplied(pixels.data(), w, h));
            }
            asked++;
        });
    const auto bytes = writer.Finish();
    Base::WriteAllBytes(out, bytes);
    std::printf("%s: %zu KB (%zu wall and floor pictures, %zu different)\n",
                std::string(SimsSimulation::ArtPictures::FileName).c_str(), bytes.size() / 1024, asked, writer.Pictures());
}
