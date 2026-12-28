#pragma once

// Diagnostics: with SIMS_MEM_TRACE set, MemMark prints the malloc and resident figures at a named point.
#include <malloc.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace Base {

// mallinfo2 is glibc 2.33; before it the counters are ints, which wrap past 2 GB.
inline auto MallocInfo() {
#if __GLIBC_PREREQ(2, 33)
    return mallinfo2();
#else
    return mallinfo();
#endif
}

inline void MemMark(const char* what) {
    static const bool on = std::getenv("SIMS_MEM_TRACE") != nullptr;
    if (!on) return;
    const auto m = MallocInfo();
    static const auto start = std::chrono::steady_clock::now();
    std::fprintf(stderr, "MEMMARK %6.2fs %-40s inuse %7.1f MB held %7.1f MB\n",
                 std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), what,
                 static_cast<double>(m.uordblks + m.hblkhd) / 1048576.0, static_cast<double>(m.arena + m.hblkhd) / 1048576.0);
}

}  // namespace Base
