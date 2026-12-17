#include "SimsSDL/Core/WallpaperBrush.hpp"

namespace SimsSDL::WallpaperBrush {

std::optional<Anchor> OnWall(int edge, int side) {
    switch (edge) {
        case 1: return Anchor{Near, 0.5f, 0.0f, 0.5f};
        case 2: return Anchor{0.5f, Near, 0.5f, 0.0f};
        case 4: return Anchor{Far, 0.5f, 1.0f, 0.5f};
        case 8: return Anchor{0.5f, Far, 0.5f, 1.0f};
        case 0x10: return side == 2 ? Anchor{0.3f, 0.3f, 0.5f, 0.5f} : Anchor{0.7f, 0.7f, 0.5f, 0.5f};
        case 0x20: return side == 1 ? Anchor{0.3f, 0.7f, 0.5f, 0.5f} : Anchor{0.7f, 0.3f, 0.5f, 0.5f};
        default: return std::nullopt;
    }
}

std::optional<Anchor> OnFoundationSide(int side) {
    switch (side & 3) {
        case 0: return Anchor{-Near, 0.5f, 0.0f, 0.5f};
        case 1: return Anchor{0.5f, -Near, 0.5f, 0.0f};
        case 2: return Anchor{1.0f + Near, 0.5f, 1.0f, 0.5f};
        default: return Anchor{0.5f, 1.0f + Near, 0.5f, 1.0f};
    }
}

std::optional<bool> LeansLeft(const Anchor& anchor, int tileX, int tileY, const LotScene& scene) {
    const auto origin = WallBrushLine::Point(LotVertex{tileX, tileY}, scene);
    if (!origin) return std::nullopt;
    const auto alongX = WallBrushLine::Point(LotVertex{tileX + 1, tileY}, scene);
    if (!alongX) return std::nullopt;
    const auto alongY = WallBrushLine::Point(LotVertex{tileX, tileY + 1}, scene);
    if (!alongY) return std::nullopt;

    const float towardWall = (anchor.WallX - anchor.X) * (alongX->X - origin->X) +
                             (anchor.WallY - anchor.Y) * (alongY->X - origin->X);
    return towardWall < 0.0f;
}

std::pair<int, int> ViewerSideTile(int tileX, int tileY, int edge, const LotScene& scene) {
    std::pair<int, int> first, second;
    switch (edge) {
        case 1: first = {tileX - 1, tileY}; second = {tileX, tileY}; break;
        case 2: first = {tileX, tileY - 1}; second = {tileX, tileY}; break;
        case 4: first = {tileX, tileY}; second = {tileX + 1, tileY}; break;
        case 8: first = {tileX, tileY}; second = {tileX, tileY + 1}; break;
        default: return {tileX, tileY};
    }
    const auto firstCorner = WallBrushLine::Point(LotVertex{first.first, first.second}, scene);
    if (!firstCorner) return {tileX, tileY};
    const auto secondCorner = WallBrushLine::Point(LotVertex{second.first + 1, second.second + 1}, scene);
    if (!secondCorner) return {tileX, tileY};

    return secondCorner->Y > firstCorner->Y ? second : first;
}

int Direction(bool leansLeft, int cameraOrientation) { return leansLeft != ((cameraOrientation & 1) != 0) ? 4 : 1; }

}  // namespace SimsSDL::WallpaperBrush
