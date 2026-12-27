#pragma once

#include <SDL3/SDL.h>

#include <vector>

// A USB keyboard (ps2kbd.irx, a US layout), given as what SDL would give the desktop client: a key code for every key
// pressed, and the character it types.
namespace ps2::keyboard {

struct Key {
    SDL_Keycode Code;
    bool Shift;
    char Text;  // 0 for a key that types nothing
};

// Loads the driver; usbd.irx must be loaded already (the mouse does that).
void Open(bool disc);
// What has been pressed since the last call, with the repeats of a key held down.
const std::vector<Key>& Read();

}  // namespace ps2::keyboard
