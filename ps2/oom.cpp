// See ps2/oom.hpp. Linked with -Wl,--wrap=_malloc_r: newlib's malloc, calloc, realloc and memalign all get their memory
// through it, from other objects of libc, so all of them come here. Everything printed here uses integers only and a
// buffer of its own, since printf may allocate.
#include "ps2/oom.hpp"
#include "Base/Shortage.hpp"
#include "ps2/pool_malloc.hpp"

#include <debug.h>
#include <kernel.h>
#include <malloc.h>
#include <sio.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <new>

extern "C" void* __real__malloc_r(struct _reent*, std::size_t);

namespace ps2::oom {
namespace {

// Enough to finish a small operation and to throw and report a failure.
constexpr std::size_t ReserveSize = 256 * 1024;

struct Stage {
    const char* What;
    void (*Release)();
};
Stage g_stages[8];
int g_count = 0;
void* g_reserve = nullptr;
int g_fallible = 0;
int g_redoable = 0;    // Base::Redoable
bool g_fatal = false;  // a refusal outside of it
bool g_busy = false, g_failed = false;
std::size_t g_refused = 0;  // the size of the first request that could not be met

unsigned InUse() {
    const auto m = mallinfo();
    return static_cast<unsigned>(m.uordblks + m.hblkhd + pool::Used());
}

// A small block from the pool, anything else from the heap.
void* Allocate(struct _reent* reent, std::size_t size) {
    void* block = pool::Take(reent, size);
    if (!block) block = __real__malloc_r(reent, size);
    return block ? block : pool::Overflow(reent, size);
}

template <class... Values>
void Say(const char* format, Values... values) {
    static char line[192];
    std::snprintf(line, sizeof line, format, values...);
    sio_puts(line);
}

// The largest single block that can still be had, to tell a full heap from a fragmented one.
unsigned LargestBlock(struct _reent* reent) {
    unsigned fits = 0;
    for (unsigned step = 16u << 20; step >= 1024; step /= 2)
        if (void* block = __real__malloc_r(reent, fits + step)) {
            std::free(block);
            fits += step;
        }
    return fits;
}

struct Figures {
    unsigned InUse, Holes, Unclaimed;
};
Figures g_then;  // at that request: unwinding after it frees much of what was in use
Figures Heap() {
    const auto m = mallinfo();
    const auto top = reinterpret_cast<std::uintptr_t>(EndOfHeap()), used = reinterpret_cast<std::uintptr_t>(sbrk(0));
    return {static_cast<unsigned>(m.uordblks + m.hblkhd + pool::Used()), static_cast<unsigned>(m.fordblks),
            static_cast<unsigned>(top > used ? top - used : 0)};
}

void* Recover(struct _reent* reent, std::size_t size) {
    Say("memory: %u bytes asked for and none free", static_cast<unsigned>(size));
    void* block = nullptr;
    for (int i = 0; i < g_count && !block; i++) {
        const unsigned before = InUse();
        g_stages[i].Release();
        const unsigned freed = before - InUse();
        if (freed == 0) continue;
        Say("memory: released %u KB of %s", freed / 1024, g_stages[i].What);
        block = Allocate(reent, size);
    }
    if (!block && g_reserve) {
        std::free(g_reserve);
        g_reserve = nullptr;
        Say("memory: VERY LOW, the %u KB reserve is spent", static_cast<unsigned>(ReserveSize / 1024));
        block = Allocate(reent, size);
    }
    if (!block) {
        const Figures heap = Heap();
        if (g_redoable == 0) g_fatal = true;
        if (!g_failed) {
            g_failed = true;
            g_refused = size;
            g_then = heap;
        }
        Say("memory: OUT OF MEMORY for %u bytes; in use %u KB, free in holes %u KB, not yet claimed %u KB, largest block %u KB, region %u KB",
            static_cast<unsigned>(size), heap.InUse / 1024, heap.Holes / 1024, heap.Unclaimed / 1024,
            LargestBlock(reent) / 1024, static_cast<unsigned>(pool::RegionRoom(reent)) / 1024);
    }
    return block;
}

[[noreturn]] void Terminated() {
    Say("error: std::terminate");
    Stop();
}

}  // namespace

void Init() {
    g_reserve = std::malloc(ReserveSize);
    std::set_terminate(Terminated);
    Base::RecoveredFromShortage = Recovered;
    Base::RedoableWork = [](int delta) { g_redoable += delta; };
    Base::RefusedMemory = Failed;
}

void Add(const char* what, void (*release)()) {
    if (g_count < static_cast<int>(sizeof g_stages / sizeof g_stages[0])) g_stages[g_count++] = {what, release};
}

Fallible::Fallible() { g_fallible++; }
Fallible::~Fallible() { g_fallible--; }

Room Measure() {
    __malloc_lock(_REENT);
    const Figures heap = Heap();
    const unsigned largest = LargestBlock(_REENT);
    __malloc_unlock(_REENT);
    return {heap.InUse, heap.Holes, heap.Unclaimed, largest, static_cast<unsigned>(pool::RegionRoom(_REENT))};
}

unsigned Largest(unsigned wanted) {
    const auto region = static_cast<unsigned>(pool::RegionRoom(_REENT));
    if (region >= wanted) return region;
    __malloc_lock(_REENT);
    const unsigned heap = LargestBlock(_REENT);
    __malloc_unlock(_REENT);
    return std::max(heap, region);
}

void ReleaseReserve() {
    std::free(g_reserve);
    g_reserve = nullptr;
}

bool Low() { return !g_reserve; }

bool Rearm() {
    const Fallible fallible;
    if (!g_reserve) g_reserve = std::malloc(ReserveSize);
    return g_reserve != nullptr;
}

bool Failed() { return g_failed; }

bool Recoverable() { return g_failed && !g_fatal; }

void Recovered() {
    g_failed = false;
    g_fatal = false;
    g_refused = 0;
}

void Stop() {
    // Above every other thread, and never blocking again: nothing else runs or draws.
    ChangeThreadPriority(GetThreadId(), 1);
    const Figures heap = g_failed ? g_then : Heap();
    Say("memory: stopped; first refused request %u bytes", static_cast<unsigned>(g_refused));
    init_scr();
    scr_printf("\n\n\n   %s\n\n", g_failed ? "OUT OF MEMORY" : "THE GAME HAS STOPPED ON AN ERROR");
    if (g_failed)
        scr_printf("   The game needed %u more bytes and had none.\n\n", static_cast<unsigned>(g_refused));
    scr_printf("   In use %u KB, free in pieces %u KB, unused %u KB.\n\n", heap.InUse / 1024, heap.Holes / 1024,
               heap.Unclaimed / 1024);
    scr_printf("   Changes since the last save are lost. Please restart the console.\n");
    for (;;) {
    }
}

}  // namespace ps2::oom

extern "C" void* __wrap__malloc_r(struct _reent* reent, std::size_t size) {
    using namespace ps2::oom;
    void* block = Allocate(reent, size);
    if (block || g_fallible || g_busy) return block;
    g_busy = true;
    block = Recover(reent, size);
    g_busy = false;
    return block;
}

// The standard library's temporary buffers (std::stable_sort) ask this way and make do with less or nothing.
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    const ps2::oom::Fallible fallible;
    return std::malloc(size ? size : 1);
}
void* operator new[](std::size_t size, const std::nothrow_t& tag) noexcept { return operator new(size, tag); }
