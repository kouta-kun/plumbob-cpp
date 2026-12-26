#pragma once

// The part of SDL3's key codes the client names (ps2/shim/SDL3/SDL.h). Values as in SDL3.
#include <cstdint>

using Uint8 = std::uint8_t;
using Uint16 = std::uint16_t;
using Uint32 = std::uint32_t;
using Uint64 = std::uint64_t;

using SDL_Keycode = Uint32;
using SDL_Keymod = Uint16;

inline constexpr SDL_Keycode SDLK_UNKNOWN = 0, SDLK_BACKSPACE = 8, SDLK_TAB = 9, SDLK_RETURN = 13, SDLK_ESCAPE = 27,
    SDLK_SPACE = 32, SDLK_COMMA = ',', SDLK_MINUS = '-', SDLK_PERIOD = '.', SDLK_0 = '0', SDLK_1 = '1', SDLK_2 = '2',
    SDLK_3 = '3', SDLK_LESS = '<', SDLK_EQUALS = '=', SDLK_GREATER = '>', SDLK_PLUS = '+', SDLK_LEFTBRACKET = '[',
    SDLK_RIGHTBRACKET = ']', SDLK_GRAVE = '`', SDLK_B = 'b', SDLK_F = 'f', SDLK_L = 'l', SDLK_P = 'p', SDLK_R = 'r',
    SDLK_S = 's', SDLK_W = 'w', SDLK_TILDE = '~', SDLK_DELETE = 127, SDLK_F1 = 0x4000003A, SDLK_F2 = 0x4000003B,
    SDLK_F3 = 0x4000003C, SDLK_HOME = 0x4000004A, SDLK_PAGEUP = 0x4000004B, SDLK_END = 0x4000004D,
    SDLK_PAGEDOWN = 0x4000004E, SDLK_RIGHT = 0x4000004F, SDLK_LEFT = 0x40000050, SDLK_DOWN = 0x40000051,
    SDLK_UP = 0x40000052, SDLK_KP_MINUS = 0x40000056, SDLK_KP_PLUS = 0x40000057, SDLK_KP_ENTER = 0x40000058,
    SDLK_KP_1 = 0x40000059, SDLK_KP_3 = 0x4000005B, SDLK_KP_0 = 0x40000062;

inline constexpr SDL_Keymod SDL_KMOD_NONE = 0, SDL_KMOD_SHIFT = 0x0003, SDL_KMOD_CTRL = 0x00C0, SDL_KMOD_ALT = 0x0300,
    SDL_KMOD_GUI = 0x0C00;
