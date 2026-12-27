#include "SimsSDL/UI/UIDraw.hpp"

#include "Base/GsImage.hpp"

namespace SimsSDL {

UIImage CreateImage(int width, int height, Base::Bytes pixels, bool magenta, bool blue,
                    bool decontaminateEdges) {
    if (width <= 0 || height <= 0) throw ContentError("Cannot allocate gameplay panel texture");
    auto texture = std::make_shared<UITexture>(
        width, height, SpritePixels::PremultipliedSRGB(std::move(pixels), magenta, blue, decontaminateEdges, width, height));
    return {std::move(texture), {static_cast<double>(width), static_cast<double>(height)}};
}

UIImage CreateImage(const SimsBitmapFont::HiDpiRaster& raster) {
    auto image = raster.Gs.empty()
                     ? CreateImage(raster.PixelWidth, raster.PixelHeight, raster.Rgba)
                     : UIImage{std::make_shared<UITexture>(std::make_shared<const Base::Bytes>(raster.Gs)), {}};
    image.Size = {static_cast<double>(raster.LogicalWidth), static_cast<double>(raster.LogicalHeight)};
    return image;
}

namespace {

// The picture as it is, when it is one the GS draws.
UIImage Native(Base::Bytes& file) {
    const auto view = Base::GsImage::Read(file);
    if (!view) return {};
    const CGSize size{static_cast<double>(view->Width), static_cast<double>(view->Height)};
    return {std::make_shared<UITexture>(std::make_shared<const Base::Bytes>(std::move(file))), size};
}

}  // namespace

UIImage DecodeImage(Base::Bytes file, bool magenta, bool blue) {
    if (auto image = Native(file); image.Texture) return image;
    const SimsBitmap bitmap(file);
    return CreateImage(bitmap.Width(), bitmap.Height(), bitmap.Rgba(), magenta, blue);
}

UIImage DecodeTarga(Base::Bytes file) {
    if (auto image = Native(file); image.Texture) return image;
    const SimsTarga targa(file);
    return CreateImage(targa.Width(), targa.Height(), targa.Rgba());
}

Base::Vector4 ScaledRect(const CGRect& rect, float scale) {
    return {static_cast<float>(rect.MinX()) * scale, static_cast<float>(rect.MinY()) * scale,
            static_cast<float>(rect.Width) * scale, static_cast<float>(rect.Height) * scale};
}

void Append(std::vector<UIDraw>& draws, const UIPart& part, float scale) {
    draws.push_back({part.Image.Texture, ScaledRect(part.Rect, scale), part.UV, part.Opacity});
}

void Append(std::vector<UIDraw>& draws, const std::vector<UIPart>& parts, float scale) {
    for (const auto& part : parts) Append(draws, part, scale);
}

}  // namespace SimsSDL
