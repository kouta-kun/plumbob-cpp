#pragma once

#include <exception>

// A platform short of memory (the PS2) stops the game once an allocation has been refused, since a catch-all may have
// swallowed the failure with the work half done. Code that gives the work up cleanly says so here instead.
namespace Base {
inline void (*RecoveredFromShortage)() = nullptr;

// Work that only makes pictures of the world can be done again once memory has been freed. The PS2 is told while some
// runs (+1 entering, -1 leaving), and can say whether an allocation was refused in it.
inline void (*RedoableWork)(int) = nullptr;
inline bool (*RefusedMemory)() = nullptr;

class Redoable {
public:
    Redoable() { Mark(1); }
    ~Redoable() { Mark(-1); }
    Redoable(const Redoable&) = delete;
    Redoable& operator=(const Redoable&) = delete;

private:
    static void Mark(int delta) {
        if (RedoableWork) RedoableWork(delta);
    }
};

// Runs such work. False if it was given up for want of memory, to be done again; anything else it throws goes on.
template <class Work>
bool Redo(Work&& work) {
    const Redoable scope;
    try {
        work();
        return true;
    } catch (const std::exception&) {  // not only bad_alloc: a refusal is reported in more ways than that
        if (!RefusedMemory || !RefusedMemory()) throw;
        return false;
    }
}
}
