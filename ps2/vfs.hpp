// The disc's files under "pak:". ps2/make_iso.py packs them into a few large archives, since the game's names do not
// fit ISO 9660, and vfs.cpp answers the file calls for them.
#pragma once

namespace ps2 {
// Reads the index from the disc. Returns false when there is none.
bool MountDisc();

// A file that is not in the archives, such as the overlay's: its size (-1 when it cannot be opened), and all of it.
int FileSize(const char* path);
bool ReadWhole(const char* path, void* to, unsigned size);

// Memory outside the heap for the disc cache to use in place of its own, until it is taken back. Its contents are
// lost either way. `memory` is aligned to 64 bytes.
void LendToCache(char* memory, unsigned size);
void TakeBackFromCache(char* memory, unsigned size);

// For ps2::oom, when memory is short: frees the disc cache's own blocks, and keeps fewer of them from then on. Safe
// inside an allocation.
void DropCacheBlocks();
// The disc cache may grow to its full size again.
void RestoreCache();
}
