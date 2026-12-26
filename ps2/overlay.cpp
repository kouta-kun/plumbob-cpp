#include "ps2/overlay.hpp"

#include <kernel.h>

#include <cstdio>

#include "ps2/vfs.hpp"

extern "C" char _ovl_start[], _ovl_end[];
extern "C" volatile unsigned char ps2OverlayLoaded;
volatile unsigned char ps2OverlayLoaded = 1;  // the program is loaded with it in place

namespace ps2::overlay {
namespace {
const char* g_path = nullptr;
unsigned Size() { return static_cast<unsigned>(_ovl_end - _ovl_start); }
}  // namespace

void Init(const char* path) {
    if (Size() != 0 && FileSize(path) == static_cast<int>(Size())) g_path = path;
    std::printf("overlay: %u KB, %s\n", Size() / 1024, g_path ? "can be unloaded" : "stays loaded");
}

void Release() {
    if (!g_path || !ps2OverlayLoaded) return;
    ps2OverlayLoaded = 0;
    LendToCache(_ovl_start, Size());
    std::printf("overlay: unloaded\n");
}

}  // namespace ps2::overlay

// Called by the stubs, with the function that was wanted.
extern "C" void ps2OverlayEnsure(const void* wanted) {
    if (ps2OverlayLoaded) return;
    using namespace ps2;
    TakeBackFromCache(_ovl_start, static_cast<unsigned>(_ovl_end - _ovl_start));
    if (!ReadWhole(overlay::g_path, _ovl_start, overlay::Size())) {
        std::printf("overlay: the disc could not be read\n");
        SleepThread();
    }
    FlushCache(0);  // what was read, out of the data cache
    FlushCache(2);  // and nothing old left in the instruction cache
    ps2OverlayLoaded = 1;
    std::printf("overlay: loaded for %p\n", wanted);
}
