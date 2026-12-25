// LD_PRELOAD diagnostic, not part of the build: live malloc bytes by the library that asked for them (see docs/MEMORY-PLAN.md).
// Build: g++ -O1 -std=c++20 -shared -fPIC -o memclass.so memclass.cpp -ldl -pthread
// Run:   xvfb-run -a env LD_PRELOAD=$PWD/memclass.so build-release/SimsSDL ...   (prints MEMCLASS lines twice a second)
#define _GNU_SOURCE 1
#include <dlfcn.h>
#include <execinfo.h>
#include <link.h>
#include <malloc.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <thread>

extern "C" {
void* __libc_malloc(size_t); void __libc_free(void*); void* __libc_calloc(size_t, size_t); void* __libc_realloc(void*, size_t); void* __libc_memalign(size_t, size_t);
}

namespace {
constexpr int kClasses = 8;
const char* kNames[kClasses] = {"app exe", "gallium/mesa/llvm/GL", "SDL", "other libs", "libc/libstdc++ only", "x11/xcb", "zlib/png/etc", "unknown"};
struct Range { unsigned long lo, hi; int cls; };
Range g_ranges[512]; int g_nranges = 0;
std::atomic<long> g_live[kClasses];
struct Slot { std::atomic<unsigned long> key; unsigned long info; };  // info = size<<8 | class
constexpr size_t kSlots = 1ul << 24;
Slot* g_table = nullptr;
std::atomic<int> g_lock{0};
bool g_ready = false;
thread_local bool t_busy = false;

int ClassOfName(const char* n) {
    if (!n || !*n) return 0;
    if (strstr(n, "gallium") || strstr(n, "LLVM") || strstr(n, "libGL") || strstr(n, "dri") || strstr(n, "mesa") || strstr(n, "libEGL") || strstr(n, "libglapi") || strstr(n, "libdrm") || strstr(n, "libelf")) return 1;
    if (strstr(n, "SDL")) return 2;
    if (strstr(n, "X11") || strstr(n, "xcb") || strstr(n, "libXau") || strstr(n, "Xext")) return 5;
    if (strstr(n, "libc.so") || strstr(n, "libstdc++") || strstr(n, "libgcc") || strstr(n, "libm.so") || strstr(n, "ld-linux") || strstr(n, "libpthread")) return 4;
    if (strstr(n, "libz") || strstr(n, "png") || strstr(n, "freetype") || strstr(n, "harfbuzz")) return 6;
    return 3;
}
int Phdr(struct dl_phdr_info* info, size_t, void*) {
    int cls = ClassOfName(info->dlpi_name);
    for (int i = 0; i < info->dlpi_phnum && g_nranges < 512; i++)
        if (info->dlpi_phdr[i].p_type == PT_LOAD && (info->dlpi_phdr[i].p_flags & PF_X))
            g_ranges[g_nranges++] = {info->dlpi_addr + info->dlpi_phdr[i].p_vaddr, info->dlpi_addr + info->dlpi_phdr[i].p_vaddr + info->dlpi_phdr[i].p_memsz, cls};
    return 0;
}
void Lock() { while (g_lock.exchange(1, std::memory_order_acquire)) {} }
void Unlock() { g_lock.store(0, std::memory_order_release); }
std::atomic<long> g_lastScan{0};
void Rescan() {
    long now = (long)(std::chrono::steady_clock::now().time_since_epoch().count() / 1000000);
    if (now - g_lastScan.load() < 100) return;
    g_lastScan.store(now);
    Lock(); g_nranges = 0; Unlock();
    dl_iterate_phdr(Phdr, nullptr);
}
int Classify() {
    void* frames[24];
    int n = backtrace(frames, 24);
    for (int i = 2; i < n; i++) {  // skip this function and the hook
        unsigned long a = (unsigned long)frames[i];
        int found = 7;
        for (int pass = 0; pass < 2 && found == 7; pass++) {
            for (int r = 0; r < g_nranges; r++) if (a >= g_ranges[r].lo && a < g_ranges[r].hi) { found = g_ranges[r].cls; break; }
            if (found == 7 && pass == 0) Rescan();
        }
        if (found != 4) return found;  // libc and libstdc++ frames are skipped: the caller decides
    }
    return 4;
}
void Record(void* p, size_t size, int cls) {
    if (!p) return;
    Lock();
    size_t i = ((unsigned long)p >> 4) * 11400714819323198485ull >> 40 & (kSlots - 1);
    for (;;) {
        unsigned long k = g_table[i].key.load(std::memory_order_relaxed);
        if (k == 0 || k == 1) { g_table[i].key.store((unsigned long)p); g_table[i].info = (size << 8) | cls; break; }
        i = (i + 1) & (kSlots - 1);
    }
    Unlock();
    g_live[cls].fetch_add((long)size);
}
void Forget(void* p) {
    if (!p) return;
    Lock();
    size_t i = ((unsigned long)p >> 4) * 11400714819323198485ull >> 40 & (kSlots - 1);
    for (int guard = 0; guard < 1000000; guard++) {
        unsigned long k = g_table[i].key.load(std::memory_order_relaxed);
        if (k == (unsigned long)p) { unsigned long info = g_table[i].info; g_table[i].key.store(1); Unlock(); g_live[info & 255].fetch_sub((long)(info >> 8)); return; }
        if (k == 0) break;
        i = (i + 1) & (kSlots - 1);
    }
    Unlock();
}
__attribute__((constructor)) void Init() {
    if (g_ready) return;
    t_busy = true;
    { void* warm[4]; backtrace(warm, 4); }
    g_table = (Slot*)mmap(nullptr, kSlots * sizeof(Slot), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    dl_iterate_phdr(Phdr, nullptr);
    std::thread([] {
        t_busy = true;
        const auto t0 = std::chrono::steady_clock::now();
        for (;;) {
            fprintf(stderr, "MEMCLASS %6.2fs", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            for (int c = 0; c < kClasses; c++) fprintf(stderr, " | %s %.1f", kNames[c], g_live[c].load() / 1048576.0);
            fprintf(stderr, "\n");
            usleep(500000);
        }
    }).detach();
    t_busy = false;
    g_ready = true;
}
void* Track(void* p, size_t size) {
    if (p && g_ready && !t_busy) { t_busy = true; Record(p, malloc_usable_size(p), Classify()); t_busy = false; }
    (void)size;
    return p;
}
}  // namespace

extern "C" {
void* malloc(size_t n) { return Track(__libc_malloc(n), n); }
void free(void* p) { if (g_ready && p && !t_busy) { t_busy = true; Forget(p); t_busy = false; } __libc_free(p); }
void* calloc(size_t a, size_t b) { return Track(__libc_calloc(a, b), a * b); }
void* realloc(void* p, size_t n) {
    if (g_ready && p && !t_busy) { t_busy = true; Forget(p); t_busy = false; }
    return Track(__libc_realloc(p, n), n);
}
void* memalign(size_t al, size_t n) { return Track(__libc_memalign(al, n), n); }
void* aligned_alloc(size_t al, size_t n) { return Track(__libc_memalign(al, n), n); }
int posix_memalign(void** out, size_t al, size_t n) { void* p = __libc_memalign(al, n); if (!p) return 12; *out = Track(p, n); return 0; }
}
