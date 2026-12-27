#pragma once

#include <cstddef>

#include "Base/Memory.hpp"

// System.IO.Compression.ZLibStream over the system zlib. The compressed bytes may differ from .NET's (another
// deflate implementation) but decompress to the same data.
namespace Base {

// A zlib wrapper, at .NET's default level unless told otherwise. Throws InvalidOperationException on failure.
Bytes ZlibCompress(ByteSpan data, int level = 6);
// Inflates up to `capacity` bytes; returns what was produced (fewer when the stream ends early). Throws
// InvalidDataException on a corrupt stream.
Bytes ZlibDecompress(ByteSpan data, std::size_t capacity);

}  // namespace Base
