#pragma once

// RoofShapeIconArt.cs: the small pictures of roofs, foundations and trim in the build panel, drawn from a few triangles
// (the C# draws them in code too; the game has no bitmaps for them).
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"

namespace SimsSDL::RoofShapeIconArt {

enum class Kind { AutoClassic, AutoGable, AutoNone, DrawGable, DrawHip, DrawShed, DrawDormer };
enum class ButtonState { Normal, Selected, Hovered, Disabled };

// All of them: logical size, drawn `scale` times as large, with 16 samples to a pixel of that. The PS2 draws its
// interface at the logical size, and at four times a 96 x 80 preview takes 33 MB to make.
#ifdef _EE
inline constexpr int DefaultScale = 1;
#else
inline constexpr int DefaultScale = 4;
#endif
SimsBitmapFont::HiDpiRaster Render(Kind kind, int logicalWidth, int logicalHeight, int scale = DefaultScale);
SimsBitmapFont::HiDpiRaster RenderTrim(SimsEngine::World::RoofTrim trim, SimsEngine::World::RoofTrimColor color,
                                       int logicalWidth, int logicalHeight, int scale = DefaultScale);
SimsBitmapFont::HiDpiRaster RenderFoundation(bool steps, int logicalWidth, int logicalHeight, int scale = DefaultScale);
SimsBitmapFont::HiDpiRaster RenderRaisedHouse(int logicalWidth, int logicalHeight, int scale = DefaultScale);
SimsBitmapFont::HiDpiRaster RenderBasement(int logicalWidth, int logicalHeight, int scale = DefaultScale);
SimsBitmapFont::HiDpiRaster RenderFoundationHeightButton(int units, ButtonState state, int logicalWidth,
                                                         int logicalHeight, int scale = DefaultScale);
SimsBitmapFont::HiDpiRaster RenderFoundationHeight(int units, int logicalWidth, int logicalHeight, int scale = DefaultScale);

}  // namespace SimsSDL::RoofShapeIconArt
