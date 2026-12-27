// The disc's files under "pak:". ps2/make_iso.py packs them into a few large archives, since the game's names do not
// fit ISO 9660, and vfs.cpp answers the file calls for them.
#pragma once

#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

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

// The file table, for the save store (ps2/savestore.hpp). Paths are below "pak:", without slashes at the ends. All but
// Lock are for a caller that holds it.
namespace ps2::vfs {
std::recursive_mutex& Lock();

struct DiscFile {
    int Pak;
    unsigned Offset, Size;
};
bool OnDiscFile(const std::string& path, DiscFile& out);  // false unless the file is still the disc's
bool ReadDisc(const DiscFile& file, void* to);
std::vector<std::pair<std::string, unsigned>> DiscFilesBeside(const std::string& path);  // of its folder, with sizes
std::shared_ptr<std::vector<char>> Contents(const std::string& path);  // of a file whole in memory, or null
void SetPacked(const std::string& path, unsigned size);  // the save store has the contents
void SetDisc(const std::string& path, const DiscFile& file);
void Drop(const std::string& path);
bool Writing();  // some file the save keeps is open for writing
}
