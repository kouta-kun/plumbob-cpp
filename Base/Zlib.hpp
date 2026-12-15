#pragma once

#include <cstddef>

#include "Base/Memory.hpp"

// System.IO.Compression.ZLibStream over the system zlib. The compressed bytes may differ from .NET's (another
// deflate implementation) but decompress to the same data.
namespace Base {

// Compression level 6, a zlib wrapper. Throws InvalidOperationException on failure.
Bytes ZlibCompress(ByteSpan data);
// Inflates up to `capacity` bytes; returns what was produced (fewer when the stream ends early). Throws
// InvalidDataException on a corrupt stream.
Bytes ZlibDecompress(ByteSpan data, std::size_t capacity);

}  // namespace Base
