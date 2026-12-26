#pragma once

// What the PS2 client asks of the GS backend besides SimsSDL/GL1.hpp.
struct gsGlobal;

namespace ps2 {

// 640x448 NTSC, 16 bit colour and depth, double buffered.
gsGlobal* InitScreen();
// An arrow with its tip at a canvas pixel; between the frame's drawing and Present.
void DrawCursor(float x, float y);
// Sends the frame, waits for the vertical blank and shows it. Other threads run while it waits.
void Present();

}  // namespace ps2
