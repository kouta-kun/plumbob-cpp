#pragma once

// WallpaperBrush.cs: where the wallpaper cursor stands beside a wall and which way it leans.
#include <optional>
#include <utility>

#include "SimsSDL/Core/BuildBrushes.hpp"
#include "SimsSDL/Core/LotScene.hpp"

namespace SimsSDL {

namespace WallpaperBrush {

struct Anchor {
    float X = 0, Y = 0, WallX = 0, WallY = 0;
    friend bool operator==(const Anchor&, const Anchor&) = default;
};

constexpr float Near = 0.2f;
constexpr float Far = 1.0f - Near;

std::optional<Anchor> OnWall(int edge, int side);
std::optional<Anchor> OnFoundationSide(int side);
std::optional<bool> LeansLeft(const Anchor& anchor, int tileX, int tileY, const LotScene& scene);
std::pair<int, int> ViewerSideTile(int tileX, int tileY, int edge, const LotScene& scene);
int Direction(bool leansLeft, int cameraOrientation);

}  // namespace WallpaperBrush

}  // namespace SimsSDL
