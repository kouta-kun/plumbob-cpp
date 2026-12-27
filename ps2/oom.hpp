// What happens when memory runs out. An allocation that fails (malloc, so operator new too, and the C libraries') first
// makes the releasers drop what can be made again, a stage at a time, then spends a reserve held back for this. Only
// then does it fail, and the game stops with a message (ps2/oom.cpp).
#pragma once

namespace ps2::oom {

// Takes the reserve and handles std::terminate.
void Init();

// A stage, tried in the order added. It runs inside whatever allocation failed, so it must not allocate, must take locks
// only with try_lock, and may free only what no code can be holding a bare pointer or reference into.
void Add(const char* what, void (*release)());

// While one of these lives, a failing allocation just returns nothing: for a caller that does without.
struct Fallible {
    Fallible();
    ~Fallible();
};

bool Low();     // the reserve has been spent
bool Rearm();   // takes it back, if there is room
bool Failed();  // an allocation has been refused: what was being done is unfinished, so the game should not go on
void Recovered();  // unless the one refused gave it up cleanly (Base/Shortage.hpp)
// Says so on the screen and in the log, and stops for good. Needs no memory.
[[noreturn]] void Stop();

}  // namespace ps2::oom
