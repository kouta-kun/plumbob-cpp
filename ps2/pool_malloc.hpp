// The program's small blocks (ps2/pool.hpp), in front of newlib's malloc: ps2/pool_malloc.cpp wraps free, realloc, calloc and
// memalign, and ps2/oom.cpp's wrapper of malloc asks here first.
#pragma once

#include <cstddef>

struct _reent;

namespace ps2::pool {

// Null when it is not a small block, or there is no room: the heap's to serve.
void* Take(struct _reent* reent, std::size_t size);
// When the heap has no room: a place in the large blocks' region (ps2/big.hpp), or null.
void* Overflow(struct _reent* reent, std::size_t size);
void Playing();  // the lot is loaded: large requests go to the region from here on
std::size_t RegionRoom(struct _reent* reent);  // the largest request the region would take
std::size_t Used();    // bytes in blocks that are out; mallinfo knows nothing of them
std::size_t Opened();  // bytes of the pages ever in use at once

}  // namespace ps2::pool
