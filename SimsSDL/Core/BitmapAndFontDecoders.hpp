#pragma once

// BitmapAndFontDecoders.cs. SimsBitmapFont has only the bitmap path: sharp (TrueType) text is not ported.
#include <optional>
#include <utility>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "Base/Memory.hpp"

namespace SimsSDL {

// An 8-bit (plain or RLE), 24-bit or 32-bit BMP. Rgba is top-down, straight alpha.
class SimsBitmap {
public:
    // `rows` {first, count}, counted from the top, keeps only those rows' pixels; the width and height stay the
    // picture's. The whole file is checked either way.
    explicit SimsBitmap(Base::ByteSpan data, std::optional<std::pair<int, int>> rows = std::nullopt);

    int Width() const { return width_; }
    int Height() const { return height_; }
    const Base::Bytes& Rgba() const { return rgba_; }
    Base::Bytes TakeRgba() { return std::move(rgba_); }
    bool HasAlpha() const { return hasAlpha_; }

private:
    int width_ = 0;
    int height_ = 0;
    Base::Bytes rgba_;
    bool hasAlpha_ = false;
};

class SimsTarga {
public:
    explicit SimsTarga(Base::ByteSpan data);

    int Width() const { return width_; }
    int Height() const { return height_; }
    const Base::Bytes& Rgba() const { return rgba_; }

private:
    int width_ = 0;
    int height_ = 0;
    Base::Bytes rgba_;
};

struct SpritePixels {
    // Premultiplies in linear light, in the buffer given: move it in to save a copy. `removeMagenta` and `removeBlue` clear the key colour first. With
    // `decontaminateEdges`, edge pixels first take their colour from the opaque pixels beside them.
    static Base::Bytes PremultipliedSRGB(Base::Bytes pixels, bool removeMagenta = false, bool removeBlue = false,
                                         bool decontaminateEdges = false, int width = 0, int height = 0);
    // The corners of a sheet of catalog frames are not part of the picture: clears them.
    static Base::Bytes MaskIconFrameCorners(Base::Bytes pixels, int width, int height, int columns, int rows);
    static Base::Bytes DownsamplePremultipliedSrgbBox(const Base::Bytes& src, int srcWidth, int srcHeight);
};

// One of the game's FFN bitmap fonts. Text is UTF-8; it is measured and drawn by UTF-16 code unit, as in the C#.
class SimsBitmapFont {
public:
    static constexpr int HiDpiScale = 4;
    static constexpr bool SharpTextEnabled = false;

    struct Glyph {
        int Width = 0, Height = 0, X = 0, Y = 0, OffsetX = 0, OffsetY = 0, Advance = 0;
        bool operator==(const Glyph&) const = default;
    };

    // The colour is in every pixel a glyph rectangle covers; alpha is the coverage. Not premultiplied.
    struct Raster {
        int Width = 0;
        int Height = 0;
        Base::Bytes Rgba;
    };

    // With sharp text off the pixel size is the logical size.
    struct HiDpiRaster {
        int LogicalWidth = 0, LogicalHeight = 0, PixelWidth = 0, PixelHeight = 0;
        Base::Bytes Rgba;
        Base::Bytes Gs;  // the PS2's, in place of Rgba: the line as the GS draws it (Base/GsImage.hpp)
    };

    struct Color {
        std::uint8_t R = 0, G = 0, B = 0;
    };

    explicit SimsBitmapFont(Base::ByteSpan data);

    int Width() const { return width_; }
    int Height() const { return height_; }
    // The atlas, one byte of coverage per pixel.
    const Base::Bytes& Coverage() const { return atlas_->Coverage; }
    const std::unordered_map<std::uint16_t, Glyph>& Glyphs() const { return atlas_->Glyphs; }
    int LineHeight() const { return lineHeight_; }
    int SpaceAdvance() const { return spaceAdvance_; }
    float CapInkSpanPx() const { return capInkSpanPx_; }
    float CapBottomPx() const { return capBottomPx_; }
    float CapTopPx() const { return capBottomPx_ - capInkSpanPx_; }
    float CapMidYPx() const { return capBottomPx_ - 0.5f * capInkSpanPx_; }

    bool CanRenderText(std::string_view text) const;
    int Advance(std::uint16_t character) const;
    int TextWidth(std::string_view text) const;
    std::vector<std::string> WrappedLines(std::string_view text, int width) const;

    // The same line as the GS draws it: 4 bits of coverage a pixel, the font's own, and a palette of the colour.
    Base::Bytes RasterizeGs(std::string_view text, Color color, int margin = 3) const;
    // One line as pixels, for what puts it into a larger picture.
    Raster RasterizeRgba(std::string_view text, Color color, int margin) const {
        return RasterizeBitmap1x(text, color, margin);
    }
    // One line, with a margin of 3 pixels on every side.
    Raster Rasterize(std::string_view text, Color color) const;
    Raster Rasterize(std::string_view text, std::uint8_t r, std::uint8_t g, std::uint8_t b) const {
        return Rasterize(text, Color{r, g, b});
    }
    HiDpiRaster RasterizeHiDpi(std::string_view text, Color color, int logicalMargin = 3) const;
    HiDpiRaster RasterizeHiDpi(std::string_view text, std::uint8_t r, std::uint8_t g, std::uint8_t b,
                               int logicalMargin = 3) const {
        return RasterizeHiDpi(text, Color{r, g, b}, logicalMargin);
    }

private:
    // The pictures of the glyphs. Several screens load the same font: fonts that are alike share one.
    struct Atlas {
        Base::Bytes Coverage;
        std::unordered_map<std::uint16_t, Glyph> Glyphs;
        bool operator==(const Atlas&) const = default;
    };
    static std::shared_ptr<const Atlas> Shared(Atlas&& atlas);

    const Glyph* TryResolveGlyph(std::uint16_t character, std::uint16_t& resolvedCode) const;
    Raster RasterizeBitmap1x(std::string_view text, Color color, int margin) const;

    int width_ = 0;
    int height_ = 0;
    std::shared_ptr<const Atlas> atlas_;
    int lineHeight_ = 0;
    int spaceAdvance_ = 0;
    float capInkSpanPx_ = 0;
    float capBottomPx_ = 0;
};

}  // namespace SimsSDL
