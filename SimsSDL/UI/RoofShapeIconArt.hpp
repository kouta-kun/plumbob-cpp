#pragma once

// RoofShapeIconArt.cs: the small pictures of roofs, foundations and trim in the build panel, drawn from a few triangles
// (the C# draws them in code too; the game has no bitmaps for them).
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"

namespace SimsSDL::RoofShapeIconArt {

enum class Kind { AutoClassic, AutoGable, AutoNone, DrawGable, DrawHip, DrawShed, DrawDormer };
enum class ButtonState { Normal, Selected, Hovered, Disabled };

// All of them: logical size, drawn `scale` times as large.
SimsBitmapFont::HiDpiRaster Render(Kind kind, int logicalWidth, int logicalHeight, int scale = 4);
SimsBitmapFont::HiDpiRaster RenderTrim(SimsEngine::World::RoofTrim trim, SimsEngine::World::RoofTrimColor color,
                                       int logicalWidth, int logicalHeight, int scale = 4);
SimsBitmapFont::HiDpiRaster RenderFoundation(bool steps, int logicalWidth, int logicalHeight, int scale = 4);
SimsBitmapFont::HiDpiRaster RenderRaisedHouse(int logicalWidth, int logicalHeight, int scale = 4);
SimsBitmapFont::HiDpiRaster RenderBasement(int logicalWidth, int logicalHeight, int scale = 4);
SimsBitmapFont::HiDpiRaster RenderFoundationHeightButton(int units, ButtonState state, int logicalWidth,
                                                         int logicalHeight, int scale = 4);
SimsBitmapFont::HiDpiRaster RenderFoundationHeight(int units, int logicalWidth, int logicalHeight, int scale = 4);

}  // namespace SimsSDL::RoofShapeIconArt
