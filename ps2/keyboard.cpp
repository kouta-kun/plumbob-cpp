#include "ps2/keyboard.hpp"

#include <libkbd.h>
#include <loadfile.h>

#include <cstdio>

namespace ps2::keyboard {

namespace {

constexpr Uint64 RepeatAfter = 500, RepeatEvery = 90;  // milliseconds

bool Ready = false, CapsLock = false;
unsigned Modifiers = 0;  // the eight keys of HID usages 0xE0 to 0xE7, a bit each
unsigned Held = 0;       // the usage of the key that repeats
Uint64 NextRepeat = 0;
std::vector<Key> Keys;

// HID usage (the keyboard page) to what the client is told.
bool Translate(unsigned usage, Key& key) {
    const bool shift = (Modifiers & 0x22) != 0;
    key = {SDLK_UNKNOWN, shift, 0};
    if (usage >= 4 && usage <= 29) {  // letters
        const char letter = static_cast<char>('a' + usage - 4);
        key.Code = static_cast<SDL_Keycode>(letter);
        key.Text = shift != CapsLock ? static_cast<char>(letter - 32) : letter;
        return true;
    }
    if (usage >= 30 && usage <= 39) {  // the digits' row
        const char digit = "1234567890"[usage - 30];
        key.Code = static_cast<SDL_Keycode>(digit);
        key.Text = shift ? "!@#$%^&*()"[usage - 30] : digit;
        return true;
    }
    if ((usage >= 44 && usage <= 49) || (usage >= 51 && usage <= 56)) {  // space and punctuation
        const char plain = " -=[]\\\0;'`,./"[usage - 44], shifted = " _+{}|\0:\"~<>?"[usage - 44];
        key.Code = static_cast<SDL_Keycode>(plain);
        key.Text = shift ? shifted : plain;
        return true;
    }
    if (usage >= 89 && usage <= 98) {  // the number pad's digits
        const char digit = "1234567890"[usage - 89];
        key.Code = usage == 98 ? SDLK_KP_0 : SDLK_KP_1 + (usage - 89);
        key.Text = digit;
        return true;
    }
    switch (usage) {
        case 40: key.Code = SDLK_RETURN; return true;
        case 41: key.Code = SDLK_ESCAPE; return true;
        case 42: key.Code = SDLK_BACKSPACE; return true;
        case 43: key.Code = SDLK_TAB; return true;
        case 58: key.Code = SDLK_F1; return true;
        case 59: key.Code = SDLK_F2; return true;
        case 60: key.Code = SDLK_F3; return true;
        case 74: key.Code = SDLK_HOME; return true;
        case 75: key.Code = SDLK_PAGEUP; return true;
        case 76: key.Code = SDLK_DELETE; return true;
        case 77: key.Code = SDLK_END; return true;
        case 78: key.Code = SDLK_PAGEDOWN; return true;
        case 79: key.Code = SDLK_RIGHT; return true;
        case 80: key.Code = SDLK_LEFT; return true;
        case 81: key.Code = SDLK_DOWN; return true;
        case 82: key.Code = SDLK_UP; return true;
        case 86: key.Code = SDLK_KP_MINUS; key.Text = '-'; return true;
        case 87: key.Code = SDLK_KP_PLUS; key.Text = '+'; return true;
        case 88: key.Code = SDLK_KP_ENTER; return true;
        default: return false;
    }
}

}  // namespace

void Open(bool disc) {
    const char* const driver = disc ? "cdrom0:\\PS2KBD.IRX;1" : "host:ps2kbd.irx";
    if (SifLoadModule(driver, 0, nullptr) < 0 || PS2KbdInit() == 0) {
        std::printf("keyboard: the driver did not load\n");
        return;
    }
    PS2KbdSetReadmode(PS2KBD_READMODE_RAW);
    PS2KbdSetBlockingMode(PS2KBD_NONBLOCKING);
    Ready = true;
    std::printf("keyboard: ready\n");
}

const std::vector<Key>& Read() {
    Keys.clear();
    if (!Ready) return Keys;
    const Uint64 now = SDL_GetTicks();
    PS2KbdRawKey raw{};
    // Not without end, whatever the driver answers.
    for (int i = 0; i < 64 && PS2KbdReadRaw(&raw) > 0; i++) {
        const bool down = raw.state == PS2KBD_RAWKEY_DOWN;
        if (raw.key >= 0xE0 && raw.key <= 0xE7) {
            const unsigned bit = 1u << (raw.key - 0xE0);
            Modifiers = down ? Modifiers | bit : Modifiers & ~bit;
            continue;
        }
        if (!down) {
            if (raw.key == Held) Held = 0;
            continue;
        }
        if (raw.key == 57) {
            CapsLock = !CapsLock;
            continue;
        }
        Key key{};
        if (!Translate(raw.key, key)) continue;
        Keys.push_back(key);
        Held = raw.key;
        NextRepeat = now + RepeatAfter;
    }
    // One repeat a call at most: a long frame must not delete a whole name.
    if (Key key{}; Held != 0 && now >= NextRepeat && Translate(Held, key)) {
        Keys.push_back(key);
        NextRepeat = now + RepeatEvery;
    }
    return Keys;
}

}  // namespace ps2::keyboard
