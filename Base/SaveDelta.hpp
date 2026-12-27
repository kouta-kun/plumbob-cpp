#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "Base/Memory.hpp"

// The compact form of the files a game saves (ps2/savestore.cpp, docs/OPTIMIZATIONS.md). A file is kept as a zlib
// stream of copies from a base file (the disc's copy of it) and of the bytes that are new. New 24-bit BMP_ chunks of
// an IFF file (a new Sim's portraits) are kept with 16 bits a pixel, which loses their lowest bits.
namespace Base::SaveDelta {

using Base::Bytes;

std::uint32_t Crc(ByteSpan data, std::uint32_t crc = 0);

struct Packed {
    Bytes Blob;
    std::uint32_t Size = 0;  // of what Unpack makes of it
};

// `basePath` names the base for whoever unpacks; it is empty when there is none.
Packed Pack(ByteSpan target, ByteSpan base, const std::string& basePath);

// The base a blob was made against, without unpacking it.
struct BaseOf {
    std::string Path;
    std::uint32_t Size = 0, Crc = 0;
};
BaseOf ReadBase(ByteSpan blob);

// Throws if the base is not the one the blob was made against or the blob is damaged. `out` is char or std::uint8_t.
void Unpack(ByteSpan blob, ByteSpan base, std::vector<char>& out);

// The whole save, one file on a memory card:
//   "PBSV" version count lineage sequence { flags path blob }... crc "PBND"
struct Entry {
    std::string Path;
    bool Deleted = false;
    const Bytes* Blob = nullptr;  // not for a deleted file
    std::uint32_t Size = 0;
};
struct Header {
    std::uint32_t Lineage = 0;   // of the game the save began in; a card's other lineage is kept aside, not written over
    std::uint32_t Sequence = 0;  // of the writes
};
using Sink = std::function<bool(const void*, std::size_t)>;
// Streams the file, piece by piece and without a copy of it; false as soon as the sink refuses a piece.
bool Write(const Header& header, const std::vector<Entry>& entries, const Sink& sink);
std::size_t WrittenSize(const std::vector<Entry>& entries);

struct Parsed {
    std::string Path;
    bool Deleted = false;
    Bytes Blob;
    std::uint32_t Size = 0;
};
// Throws on anything but a whole, undamaged save.
std::vector<Parsed> Read(ByteSpan data, Header& header);

}  // namespace Base::SaveDelta
