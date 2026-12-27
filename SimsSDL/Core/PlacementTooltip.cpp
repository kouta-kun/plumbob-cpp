#include "SimsSDL/Core/PlacementTooltip.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <string>

#include "Base/Text.hpp"

namespace SimsSDL::PlacementTooltip {

namespace {

std::vector<std::string> Lines(std::string_view text) {
    if (Base::Utf16Length(text) > 8192) throw ContentError("Tooltip text exceeds size limits");
    std::vector<std::string> lines(1);
    for (std::size_t i = 0; i < text.size(); i++) {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;
        if (text[i] == '\r' || text[i] == '\n')
            lines.emplace_back();
        else
            lines.back() += text[i];
    }
    if (lines.size() > 512) throw ContentError("Tooltip text has too many lines");
    return lines;
}

SimsBitmapFont::HiDpiRaster CompositeTrimmedBoxHiDpi(const std::vector<SimsBitmapFont::HiDpiRaster>& lines,
                                                     const SimsBitmapFont& font, int maxLineWidth, int padXLogical,
                                                     int padYLogical) {
    const int s = !lines.empty() && lines[0].LogicalHeight > 0
                      ? std::max(1, lines[0].PixelHeight / lines[0].LogicalHeight)
                      : (SimsBitmapFont::SharpTextEnabled ? SimsBitmapFont::HiDpiScale : 1);
    const float scale = static_cast<float>(s);

    int nominalTopPx = std::max(0, static_cast<int>(std::floor((font.CapTopPx() - 0.5f) * scale)));
    int nominalBotPx = std::min(
        font.LineHeight() * s,
        static_cast<int>(
            std::ceil((font.CapBottomPx() + std::max(1.8f, font.CapInkSpanPx() * 0.32f)) * scale)));
    if (nominalBotPx <= nominalTopPx) {
        nominalTopPx = 0;
        nominalBotPx = std::max(1, font.LineHeight() * s);
    }

    const int lineStridePx = std::max(s, nominalBotPx - nominalTopPx + 2 * s);
    int minInkY = nominalTopPx, maxInkY = nominalBotPx - 1;
    std::vector<int> lineMinX(lines.size());
    int maxInkSpanPx = std::max(s, maxLineWidth * s);
    bool anyHorizontalInk = false;
    int actualMaxSpanPx = 0;

    for (std::size_t index = 0; index < lines.size(); index++) {
        const auto& line = lines[index];
        int lMinX = INT_MAX, lMaxX = -1;
        for (int sy = 0; sy < line.PixelHeight; sy++) {
            bool rowHasInk = false;
            const auto rowBase = static_cast<std::size_t>(sy * line.PixelWidth * 4 + 3);
            for (int sx = 0; sx < line.PixelWidth; sx++) {
                if (line.Rgba[rowBase + static_cast<std::size_t>(sx * 4)] > 12) {
                    rowHasInk = true;
                    lMinX = std::min(lMinX, sx);
                    lMaxX = std::max(lMaxX, sx);
                }
            }
            if (!rowHasInk) continue;
            if (index == 0 && sy < minInkY) minInkY = sy;
            if (index == lines.size() - 1 && sy > maxInkY) maxInkY = sy;
        }
        if (lMaxX >= lMinX) {
            lineMinX[index] = lMinX;
            actualMaxSpanPx = std::max(actualMaxSpanPx, lMaxX - lMinX + 1);
            anyHorizontalInk = true;
        }
    }
    if (anyHorizontalInk) maxInkSpanPx = actualMaxSpanPx;

    const int borderPx = std::max(1, (s + 1) / 2);
    const int padXPx = std::max(s, padXLogical * s) + borderPx;
    const int padYPx = std::max(s, padYLogical * s) + borderPx;
    const int contentPxH =
        std::max(s, (static_cast<int>(lines.size()) - 1) * lineStridePx + (maxInkY - minInkY + 1));

    const int logicalW = std::max(6, (maxInkSpanPx + padXPx * 2 + s - 1) / s);
    const int logicalH = std::max(4, (contentPxH + padYPx * 2 + s - 1) / s);
    const int pixelW = logicalW * s, pixelH = logicalH * s;
    Base::Bytes pixels(static_cast<std::size_t>(pixelW) * static_cast<std::size_t>(pixelH) * 4);
    for (int y = 0; y < pixelH; y++) {
        for (int x = 0; x < pixelW; x++) {
            const auto off = static_cast<std::size_t>(y * pixelW + x) * 4;
            const bool border = x < borderPx || y < borderPx || x >= pixelW - borderPx || y >= pixelH - borderPx;
            pixels[off] = border ? 0 : 255;
            pixels[off + 1] = border ? 0 : 255;
            pixels[off + 2] = border ? 0 : 224;
            pixels[off + 3] = 255;
        }
    }

    const int innerW = pixelW - borderPx * 2, innerH = pixelH - borderPx * 2;
    const int startY = borderPx + std::max(0, (innerH - contentPxH) / 2);
    const int dstBlockX0 = borderPx + std::max(0, (innerW - maxInkSpanPx) / 2);

    for (std::size_t index = 0; index < lines.size(); index++) {
        const auto& line = lines[index];
        const int dstX0 = dstBlockX0 - lineMinX[index];
        const int dstY0 = startY + static_cast<int>(index) * lineStridePx - minInkY;
        for (int sy = 0; sy < line.PixelHeight; sy++) {
            const int dy = dstY0 + sy;
            if (dy < borderPx || dy >= pixelH - borderPx) continue;
            for (int sx = 0; sx < line.PixelWidth; sx++) {
                const int dx = dstX0 + sx;
                if (dx < borderPx || dx >= pixelW - borderPx) continue;
                const auto src = static_cast<std::size_t>(sy * line.PixelWidth + sx) * 4;
                const int alpha = line.Rgba[src + 3];
                if (alpha <= 0) continue;
                const auto dst = static_cast<std::size_t>(dy * pixelW + dx) * 4;
                const int inv = 255 - alpha;
                for (std::size_t c = 0; c < 3; c++)
                    pixels[dst + c] = static_cast<std::uint8_t>(
                        (line.Rgba[src + c] * alpha + pixels[dst + c] * inv + 127) / 255);
            }
        }
    }
    return {logicalW, logicalH, pixelW, pixelH, std::move(pixels), {}};
}

}  // namespace

double Delay(bool quickTips) { return quickTips ? 0.0 : 0.750; }

std::optional<double> Progress(std::optional<double>& startedAt, bool quickTips, double now) {
    if (!startedAt) startedAt = now;
    constexpr double Duration = 0.090;
    const double elapsed = now - *startedAt - Delay(quickTips);
    if (elapsed < 0.0) return std::nullopt;
    const double inv = 1.0 - std::min(1.0, elapsed / Duration);
    return 1.0 - inv * inv * inv;
}

Box Rasterize(std::string_view text, const SimsBitmapFont& font) {
    const auto lines = Lines(text);
    std::vector<SimsBitmapFont::Raster> labels;
    int maxLineWidth = 0;
    for (const auto& line : lines) {
        labels.push_back(font.Rasterize(line, 0, 0, 0));
        maxLineWidth = std::max(maxLineWidth, font.TextWidth(line));
    }

    const int width = std::max(6, maxLineWidth + 6);
    const int height = std::max(2, static_cast<int>(lines.size()) * font.LineHeight() + 2);
    Base::Bytes pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4, 255);
    for (std::size_t pixel = 0; pixel < pixels.size() / 4; pixel++) pixels[pixel * 4 + 2] = 224;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            if (x != 0 && y != 0 && x != width - 1 && y != height - 1) continue;
            const auto offset = static_cast<std::size_t>(y * width + x) * 4;
            std::fill_n(pixels.begin() + static_cast<std::ptrdiff_t>(offset), 3, 0);
        }
    }
    for (std::size_t index = 0; index < labels.size(); index++) {
        const auto& label = labels[index];
        for (int y = 3; y < label.Height - 3; y++) {
            for (int x = 3; x < label.Width - 3; x++) {
                const auto target = static_cast<std::size_t>(
                    ((1 + static_cast<int>(index) * font.LineHeight() + y - 3) * width + x) * 4);
                const auto shade = static_cast<std::uint8_t>(
                    255 - label.Rgba[static_cast<std::size_t>((y * label.Width + x) * 4 + 3)]);
                std::fill_n(pixels.begin() + static_cast<std::ptrdiff_t>(target), 3, shade);
            }
        }
    }
    return {width, height, std::move(pixels)};
}

namespace {

// A line without a margin as pixels, to be put into a box.
SimsBitmapFont::HiDpiRaster Pixels(const SimsBitmapFont& font, std::string_view line, SimsBitmapFont::Color color) {
    auto made = font.RasterizeRgba(line, color, 0);
    return {made.Width, made.Height, made.Width, made.Height, std::move(made.Rgba), {}};
}

}  // namespace

SimsBitmapFont::HiDpiRaster RasterizeHiDpi(std::string_view text, const SimsBitmapFont& font) {
    const auto lines = Lines(text);
    std::vector<SimsBitmapFont::HiDpiRaster> labels;
    int maxLineWidth = 0;
    for (const auto& line : lines) {
        labels.push_back(Pixels(font, line, {0, 0, 0}));
        maxLineWidth = std::max(maxLineWidth, font.TextWidth(line));
    }
    return CompositeTrimmedBoxHiDpi(labels, font, maxLineWidth, 2, 1);
}

SimsBitmapFont::HiDpiRaster RasterizeBoxHiDpi(std::string_view label, const SimsBitmapFont& font,
                                              SimsBitmapFont::Color textColor) {
    return CompositeTrimmedBoxHiDpi({Pixels(font, label, textColor)}, font, font.TextWidth(label), 2, 1);
}

CGRect Rect(CGSize size, CGPoint point, CGSize canvas) {
    return {std::max(0.0, std::min(point.X, canvas.Width - size.Width)), std::max(0.0, point.Y - size.Height),
            size.Width, size.Height};
}

}  // namespace SimsSDL::PlacementTooltip
