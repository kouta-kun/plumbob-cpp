#pragma once

// A gamepad standing in for the mouse, with the PS2 client's controls (ps2/client.cpp): left stick moves the pointer,
// d-pad and right stick scroll, south is the left button, east the right one, Select+Start asks to quit.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "SimsSDL/LiveController.hpp"
#include "SimsSDL/LotRenderer.hpp"

namespace SimsSDL {

struct Gamepad {
    SDL_Gamepad* Pad = nullptr;
    Base::Vector2 Pointer{320.0f, 240.0f};
    bool Held = false;  // the left button

    void Handle(const SDL_Event& event, LiveController* live) {
        if (event.type == SDL_EVENT_GAMEPAD_ADDED && !Pad) {
            Pad = SDL_OpenGamepad(event.gdevice.which);
            std::fprintf(stderr, "gamepad: %s\n", Pad ? SDL_GetGamepadName(Pad) : SDL_GetError());
            return;
        }
        if (!Pad || !live) return;
        if (event.type != SDL_EVENT_GAMEPAD_BUTTON_DOWN && event.type != SDL_EVENT_GAMEPAD_BUTTON_UP) return;
        const bool down = event.gbutton.down;
        const auto button = static_cast<SDL_GamepadButton>(event.gbutton.button);
        if (button == SDL_GAMEPAD_BUTTON_SOUTH) {
            Held = down;
            if (down) {
                live->Hover(Pointer);
                live->Press(Pointer);
            } else {
                live->Release(Pointer);
            }
            return;
        }
        if (button == SDL_GAMEPAD_BUTTON_EAST) {
            if (down)
                live->RightDown(Pointer);
            else
                live->RightUp(Pointer);
            return;
        }
        if (!down) return;
        if ((button == SDL_GAMEPAD_BUTTON_START && SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_BACK)) ||
            (button == SDL_GAMEPAD_BUTTON_BACK && SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_START))) {
            live->ConfirmQuit();
            return;
        }
        SDL_Keycode key = 0;
        switch (button) {
            case SDL_GAMEPAD_BUTTON_NORTH: key = SDLK_ESCAPE; break;
            case SDL_GAMEPAD_BUTTON_WEST: key = SDLK_TAB; break;
            case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: key = SDLK_MINUS; break;
            case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: key = SDLK_EQUALS; break;
            case SDL_GAMEPAD_BUTTON_START: key = SDLK_P; break;
            case SDL_GAMEPAD_BUTTON_BACK: key = SDLK_W; break;
            case SDL_GAMEPAD_BUTTON_RIGHT_STICK: key = SDLK_RETURN; break;
            default: return;
        }
        live->HandleKeyDown(key, false);
    }

    float Axis(SDL_GamepadAxis axis) const {
        const float value = static_cast<float>(SDL_GetGamepadAxis(Pad, axis)) / 32767.0f;
        return std::abs(value) < 0.18f ? 0.0f : std::clamp(value, -1.0f, 1.0f);
    }

    // Returns how far to scroll the lot.
    Base::Vector2 Update(LiveController* live, float seconds, float width, float height, float uiScale) {
        if (!Pad) return {0.0f, 0.0f};
        const float x = Axis(SDL_GAMEPAD_AXIS_LEFTX), y = Axis(SDL_GAMEPAD_AXIS_LEFTY);
        const Base::Vector2 before = Pointer;
        Pointer.X = std::clamp(Pointer.X + x * std::abs(x) * 420.0f * seconds, 0.0f, width - 1.0f);
        Pointer.Y = std::clamp(Pointer.Y + y * std::abs(y) * 420.0f * seconds, 0.0f, height - 1.0f);
        if (live && (Pointer.X != before.X || Pointer.Y != before.Y)) {
            if (Held && live->PrimaryGesture()) {
                live->Drag(Pointer);
            } else {
                live->RightMove(Pointer);
                live->Hover(Pointer);
            }
        }
        Base::Vector2 scroll{Axis(SDL_GAMEPAD_AXIS_RIGHTX), Axis(SDL_GAMEPAD_AXIS_RIGHTY)};
        if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) scroll.X -= 1.0f;
        if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) scroll.X += 1.0f;
        if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_DPAD_UP)) scroll.Y -= 1.0f;
        if (SDL_GetGamepadButton(Pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) scroll.Y += 1.0f;
        return scroll * (-520.0f * std::max(1.0f, uiScale) * seconds);
    }
};

}  // namespace SimsSDL
