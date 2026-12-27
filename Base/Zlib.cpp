#include "Base/Zlib.hpp"

#include <zlib.h>

#include "Base/Exceptions.hpp"

namespace Base {

Bytes ZlibCompress(ByteSpan data, int level) {
    uLongf size = compressBound(static_cast<uLong>(data.size()));
    Bytes out(size);
    if (compress2(out.data(), &size, data.data(), static_cast<uLong>(data.size()), level) != Z_OK)
        throw InvalidOperationException("zlib could not compress the data");
    out.resize(size);
    return out;
}

Bytes ZlibDecompress(ByteSpan data, std::size_t capacity) {
    z_stream stream{};
    if (inflateInit(&stream) != Z_OK) throw InvalidOperationException("zlib could not start");
    Bytes out(capacity);
    stream.next_in = const_cast<Bytef*>(data.data());
    stream.avail_in = static_cast<uInt>(data.size());
    stream.next_out = out.data();
    stream.avail_out = static_cast<uInt>(capacity);
    int result = Z_OK;
    while (stream.avail_out > 0 && result == Z_OK) result = inflate(&stream, Z_NO_FLUSH);
    const std::size_t produced = capacity - stream.avail_out;
    inflateEnd(&stream);
    if (result != Z_OK && result != Z_STREAM_END && result != Z_BUF_ERROR) throw InvalidDataException("The zlib stream is corrupt");
    out.resize(produced);
    return out;
}

}  // namespace Base
