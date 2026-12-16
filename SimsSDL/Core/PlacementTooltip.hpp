#pragma once

// PlacementTooltip, which the C# keeps at the end of CatalogAndPlacementModels.cs: the yellow tooltip boxes.
#include <optional>
#include <string_view>
#include <vector>

#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/GeometryAndJsonPrimitives.hpp"

namespace SimsSDL::PlacementTooltip {

double Delay(bool quickTips);
// How far a tooltip that started at `startedAt` has grown, or nothing while it waits. Sets `startedAt` when empty.
// `now` is in seconds.
std::optional<double> Progress(std::optional<double>& startedAt, bool quickTips, double now);

struct Box {
    int Width = 0, Height = 0;
    Base::Bytes Rgba;
};

Box Rasterize(std::string_view text, const SimsBitmapFont& font);
SimsBitmapFont::HiDpiRaster RasterizeHiDpi(std::string_view text, const SimsBitmapFont& font);
SimsBitmapFont::HiDpiRaster RasterizeBoxHiDpi(std::string_view label, const SimsBitmapFont& font,
                                              SimsBitmapFont::Color textColor);
CGRect Rect(CGSize size, CGPoint point, CGSize canvas);

}  // namespace SimsSDL::PlacementTooltip
