#pragma once

// A platform short of memory (the PS2) stops the game once an allocation has been refused, since a catch-all may have
// swallowed the failure with the work half done. Code that gives the work up cleanly says so here instead.
namespace Base {
inline void (*RecoveredFromShortage)() = nullptr;
}
