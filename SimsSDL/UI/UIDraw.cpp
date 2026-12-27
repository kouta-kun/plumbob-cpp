#include "SimsSDL/UI/UIDraw.hpp"

namespace SimsSDL {

UIImage CreateImage(int width, int height, Base::Bytes pixels, bool magenta, bool blue,
                    bool decontaminateEdges) {
    if (width <= 0 || height <= 0) throw ContentError("Cannot allocate gameplay panel texture");
    auto texture = std::make_shared<UITexture>(
        width, height, SpritePixels::PremultipliedSRGB(std::move(pixels), magenta, blue, decontaminateEdges, width, height));
    return {std::move(texture), {static_cast<double>(width), static_cast<double>(height)}};
}

UIImage CreateImage(const SimsBitmapFont::HiDpiRaster& raster) {
    auto image = CreateImage(raster.PixelWidth, raster.PixelHeight, raster.Rgba);
    image.Size = {static_cast<double>(raster.LogicalWidth), static_cast<double>(raster.LogicalHeight)};
    return image;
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
