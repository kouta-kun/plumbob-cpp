#pragma once

// Diagnostics: with SIMS_MEM_TRACE set, MemMark prints the malloc and resident figures at a named point.
#include <malloc.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace Base {

inline void MemMark(const char* what) {
    static const bool on = std::getenv("SIMS_MEM_TRACE") != nullptr;
    if (!on) return;
    const auto m = mallinfo2();
    static const auto start = std::chrono::steady_clock::now();
    std::fprintf(stderr, "MEMMARK %6.2fs %-40s inuse %7.1f MB held %7.1f MB\n",
                 std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), what,
                 static_cast<double>(m.uordblks + m.hblkhd) / 1048576.0, static_cast<double>(m.arena + m.hblkhd) / 1048576.0);
}

}  // namespace Base
