#pragma once

// What the PS2 client asks of the GS backend besides SimsSDL/GL1.hpp.
struct gsGlobal;

namespace ps2 {

// 640x448 NTSC, 16 bit colour and depth, double buffered.
gsGlobal* InitScreen();
// An arrow with its tip at a canvas pixel; between the frame's drawing and Present.
void DrawCursor(float x, float y);
// Finishes what is queued without showing it, and gives back the memory the drawing keeps from frame to frame.
void DropDrawBuffers();
// Sends the frame, waits for the vertical blank and shows it. Other threads run while it waits.
void Present();

// A "loading" box for frames that take long. Between BusyBegin and BusyEnd (no drawing in between), BusyPulse, called
// wherever the work passes often (file reads), shows it once the work has gone on a while, and keeps its dots moving.
// Any thread may call it, while the drawing thread waits or works without drawing. ShowBusy shows it at once.
void BusyBegin();
void BusyPulse();
void BusyEnd();
void ShowBusy();
// The box's art, as straight-alpha RGBA: the panel, and a strip of square spinner frames drawn on its left. Without it
// the box is plain block letters.
void SetBusyArt(const unsigned char* panel, int width, int height, const unsigned char* spinner, int side, int frames);
// A second panel, the size of the first, for ShowSaving: ShowBusy with it, while the memory card is written.
void SetSavingArt(const unsigned char* panel);
void ShowSaving();

}  // namespace ps2
