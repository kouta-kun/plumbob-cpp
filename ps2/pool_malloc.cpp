// See ps2/pool_malloc.hpp. Linked with -Wl,--wrap for each function here. All of them take newlib's malloc lock, which
// is recursive.
#include "ps2/pool_malloc.hpp"
#include "ps2/big.hpp"
#include "ps2/pool.hpp"

#include <malloc.h>

#include <algorithm>
#include <cstring>

extern "C" {
void* __real__malloc_r(struct _reent*, std::size_t);
void __real__free_r(struct _reent*, void*);
void* __real__realloc_r(struct _reent*, void*, std::size_t);
void* __real__calloc_r(struct _reent*, std::size_t, std::size_t);
void* __real__memalign_r(struct _reent*, std::size_t, std::size_t);
std::size_t __real__malloc_usable_size_r(struct _reent*, void*);
void* __wrap__malloc_r(struct _reent*, std::size_t);  // ps2/oom.cpp
}

namespace ps2::pool {
namespace {

// 2.5 MB: what a house being played holds (docs/OPTIMIZATIONS.md). What does not fit goes to the heap as before.
using Pool = SmallPool<1280>;
Pool g_pool;
// Large blocks: once the game is being played, requests of this size or more go to the region first.
#ifndef SIMS_BIG_KB
#define SIMS_BIG_KB 3072
#endif
#ifndef SIMS_BIG_MIN_KB
#define SIMS_BIG_MIN_KB 24
#endif
constexpr std::size_t BigBytes = SIMS_BIG_KB * 1024, BigMin = SIMS_BIG_MIN_KB * 1024;
BigRegion<BigBytes, 192> g_big;
bool g_playing = false;
int g_heapOnly = 0;  // within memalign, which makes its block out of a larger one from malloc

struct Lock {
    struct _reent* Reent;
    explicit Lock(struct _reent* reent) : Reent(reent) { __malloc_lock(reent); }
    ~Lock() { __malloc_unlock(Reent); }
};

}  // namespace

void* Take(struct _reent* reent, std::size_t size) {
    if (size > Pool::Largest && (size < BigMin || !g_playing)) return nullptr;
    const Lock lock(reent);
    if (g_heapOnly != 0) return nullptr;
    return size > Pool::Largest ? g_big.Take(size) : g_pool.Take(size);
}

void* Overflow(struct _reent* reent, std::size_t size) {
    const Lock lock(reent);
    return g_heapOnly != 0 || size <= Pool::Largest ? nullptr : g_big.Take(size);
}

void Playing() { g_playing = true; }

std::size_t RegionRoom(struct _reent* reent) {
    const Lock lock(reent);
    return g_big.Largest();
}

std::size_t Used() { return g_pool.Used() + g_big.Used(); }
std::size_t Opened() { return g_pool.Opened(); }

}  // namespace ps2::pool

using ps2::pool::BigMin;
using ps2::pool::g_big;
using ps2::pool::g_heapOnly;
using ps2::pool::g_playing;
using ps2::pool::g_pool;
using ps2::pool::Lock;
using ps2::pool::Pool;

extern "C" {

void __wrap__free_r(struct _reent* reent, void* pointer) {
    if (g_big.Owns(pointer)) {
        const Lock lock(reent);
        g_big.Give(pointer);
    } else if (g_pool.Owns(pointer)) {
        const Lock lock(reent);
        g_pool.Give(pointer);
    } else {
        __real__free_r(reent, pointer);
    }
}

void* __wrap__realloc_r(struct _reent* reent, void* pointer, std::size_t size) {
    if (!pointer) return __wrap__malloc_r(reent, size);
    const bool big = g_big.Owns(pointer);
    if (!big && !g_pool.Owns(pointer) && (size < BigMin || !g_playing)) return __real__realloc_r(reent, pointer, size);
    // Its own size cannot change while a block is out; another's freeing can move its entry.
    std::size_t had;
    {
        const Lock lock(reent);
        had = big ? g_big.SizeOf(pointer) : g_pool.Owns(pointer) ? g_pool.SizeOf(pointer) : __real__malloc_usable_size_r(reent, pointer);
    }
    if (size <= had && size > had / 2) return pointer;
    void* moved = __wrap__malloc_r(reent, size);
    if (!moved) return size <= had ? pointer : nullptr;
    std::memcpy(moved, pointer, std::min(had, size));
    __wrap__free_r(reent, pointer);
    return moved;
}

// newlib's calloc reads the header before the block to see how much to clear.
void* __wrap__calloc_r(struct _reent* reent, std::size_t count, std::size_t size) {
    if (size != 0 && count > static_cast<std::size_t>(-1) / size) return __real__calloc_r(reent, count, size);
    void* block = __wrap__malloc_r(reent, count * size);
    if (block) std::memset(block, 0, count * size);
    return block;
}

void* __wrap__memalign_r(struct _reent* reent, std::size_t alignment, std::size_t size) {
    const Lock lock(reent);
    g_heapOnly++;
    void* block = __real__memalign_r(reent, alignment, size);
    g_heapOnly--;
    return block;
}

std::size_t __wrap__malloc_usable_size_r(struct _reent* reent, void* pointer) {
    const Lock lock(reent);
    if (g_big.Owns(pointer)) return g_big.SizeOf(pointer);
    return g_pool.Owns(pointer) ? g_pool.SizeOf(pointer) : __real__malloc_usable_size_r(reent, pointer);
}

}  // extern "C"
