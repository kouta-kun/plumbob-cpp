#include "Base/SaveDelta.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstring>

#include "Base/Exceptions.hpp"

namespace Base::SaveDelta {

namespace {

constexpr std::size_t IffHeader = 64, ChunkHeader = 76;
constexpr char Packed16[4] = {'b', 'm', '5', '_'}, Bitmap[4] = {'B', 'M', 'P', '_'};

std::uint32_t Big32(const std::uint8_t* at) {
    return static_cast<std::uint32_t>(at[0]) << 24 | at[1] << 16 | at[2] << 8 | at[3];
}
std::uint32_t Little32(const std::uint8_t* at) {
    // Through memory: the PS2 compiler makes this an unaligned word load (lwl, lwr), which under PCSX2 can leave the
    // upper half of the 64-bit register clear where a comparison expects the sign, so that a CRC with its top bit set
    // did not equal the same CRC computed.
    const volatile std::uint32_t value =
        static_cast<std::uint32_t>(at[3]) << 24 | at[2] << 16 | at[1] << 8 | at[0];
    return value;
}
void PutBig32(std::uint8_t* at, std::uint32_t value) {
    for (int i = 0; i < 4; i++) at[i] = static_cast<std::uint8_t>(value >> (24 - 8 * i));
}
void Put32(Bytes& out, std::uint32_t value) {
    for (int i = 0; i < 4; i++) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}
void Put16(Bytes& out, std::size_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}

bool IsIff(ByteSpan data) { return data.size() >= IffHeader && std::memcmp(data.data(), "IFF FILE ", 9) == 0; }

// Calls use(chunk) for each chunk; false if the chunks do not add up to the file.
template <typename Use>
bool Chunks(ByteSpan data, const Use& use) {
    std::size_t at = IffHeader;
    while (at + ChunkHeader <= data.size()) {
        const std::size_t size = Big32(data.data() + at + 4);
        if (size < ChunkHeader || size > data.size() - at) return false;
        use(data.subspan(at, size));
        at += size;
    }
    return at == data.size();
}

// The layout of an uncompressed 24-bit BMP; `pixels` is 0 for anything else.
struct Bmp {
    std::size_t Offset = 0, Width = 0, Height = 0, Stride = 0;
    bool pixels = false;
};
Bmp ReadBmp(ByteSpan body) {
    Bmp bmp;
    if (body.size() < 54 || body[0] != 'B' || body[1] != 'M' || body[28] != 24 || body[29] != 0 || Little32(body.data() + 30) != 0)
        return bmp;
    const auto height = static_cast<std::int32_t>(Little32(body.data() + 22));
    bmp.Offset = Little32(body.data() + 10);
    bmp.Width = Little32(body.data() + 18);
    bmp.Height = static_cast<std::size_t>(height < 0 ? -static_cast<std::int64_t>(height) : height);
    if (bmp.Offset < 54 || bmp.Offset > body.size() || bmp.Width == 0 || bmp.Width > 1024 || bmp.Height == 0 || bmp.Height > 1024)
        return bmp;
    bmp.Stride = (bmp.Width * 3 + 3) / 4 * 4;
    bmp.pixels = bmp.Stride * bmp.Height <= body.size() - bmp.Offset;
    return bmp;
}

void Append(Bytes& out, ByteSpan part) { out.insert(out.end(), part.begin(), part.end()); }

// The target with its new 24-bit bitmaps made 16-bit; empty if it has none.
Bytes Shrink(ByteSpan target, ByteSpan base) {
    Bytes out;
    if (!IsIff(target)) return out;
    std::vector<ByteSpan> pictures;
    if (IsIff(base))
        Chunks(base, [&](ByteSpan chunk) {
            if (std::memcmp(chunk.data(), Bitmap, 4) == 0) pictures.push_back(chunk);
        });
    const auto shrinks = [&](ByteSpan chunk) {
        if (std::memcmp(chunk.data(), Bitmap, 4) != 0 || !ReadBmp(chunk.subspan(ChunkHeader)).pixels) return false;
        return std::none_of(pictures.begin(), pictures.end(),
                            [&](ByteSpan other) { return std::ranges::equal(chunk, other); });
    };
    bool any = false;
    if (!Chunks(target, [&](ByteSpan chunk) { any = any || shrinks(chunk); }) || !any) return out;
    out.reserve(target.size());
    Append(out, target.first(IffHeader));
    Chunks(target, [&](ByteSpan chunk) {
        if (!shrinks(chunk)) return Append(out, chunk);
        const auto body = chunk.subspan(ChunkHeader);
        const Bmp bmp = ReadBmp(body);
        const std::size_t at = out.size();
        Append(out, chunk.first(ChunkHeader + bmp.Offset));
        for (std::size_t y = 0; y < bmp.Height; y++) {
            const std::uint8_t* row = body.data() + bmp.Offset + y * bmp.Stride;
            for (std::size_t x = 0; x < bmp.Width; x++) {
                const unsigned v = (row[x * 3] >> 3) | (row[x * 3 + 1] >> 3) << 5 | (row[x * 3 + 2] >> 3) << 10;
                Put16(out, v);
            }
        }
        Append(out, body.subspan(bmp.Offset + bmp.Stride * bmp.Height));
        std::memcpy(out.data() + at, Packed16, 4);
        PutBig32(out.data() + at + 4, static_cast<std::uint32_t>(out.size() - at));
    });
    return out;
}

// Undoes Shrink, into `out`.
template <typename Out>
void Widen(ByteSpan shrunk, Out& out) {
    out.clear();
    const auto append = [&out](ByteSpan part) {
        out.insert(out.end(), reinterpret_cast<const typename Out::value_type*>(part.data()),
                   reinterpret_cast<const typename Out::value_type*>(part.data()) + part.size());
    };
    bool any = false;
    if (IsIff(shrunk)) Chunks(shrunk, [&](ByteSpan chunk) { any = any || std::memcmp(chunk.data(), Packed16, 4) == 0; });
    if (!any) return append(shrunk);
    append(shrunk.first(IffHeader));
    const bool whole = Chunks(shrunk, [&](ByteSpan chunk) {
        if (std::memcmp(chunk.data(), Packed16, 4) != 0) return append(chunk);
        const auto body = chunk.subspan(ChunkHeader);
        const Bmp bmp = ReadBmp(body);
        if (body.size() < bmp.Offset + bmp.Width * bmp.Height * 2 || bmp.Offset < 54 || bmp.Width > 1024 || bmp.Height > 1024)
            throw InvalidDataException("A damaged picture in the save");
        const std::size_t at = out.size();
        append(chunk.first(ChunkHeader + bmp.Offset));
        const std::uint8_t* pixel = body.data() + bmp.Offset;
        for (std::size_t y = 0; y < bmp.Height; y++) {
            for (std::size_t x = 0; x < bmp.Width; x++, pixel += 2) {
                const unsigned v = pixel[0] | pixel[1] << 8;
                for (int c = 0; c < 3; c++) {
                    const unsigned five = (v >> (5 * c)) & 31;
                    out.push_back(static_cast<typename Out::value_type>(five << 3 | five >> 2));
                }
            }
            for (std::size_t x = bmp.Width * 3; x < bmp.Stride; x++) out.push_back(0);
        }
        append(body.subspan(bmp.Offset + bmp.Width * bmp.Height * 2));
        std::uint8_t* header = reinterpret_cast<std::uint8_t*>(out.data()) + at;
        std::memcpy(header, Bitmap, 4);
        PutBig32(header + 4, static_cast<std::uint32_t>(out.size() - at));
    });
    if (!whole) throw InvalidDataException("A damaged file in the save");
}

// --- the delta ---------------------------------------------------------------------------------------------------
// Operations: a number n; n even: n/2 new bytes follow. n odd: copy n/2 bytes of the base, from the place a signed
// number gives, counted from where the last copy would have gone on to.

class Deflater {
public:
    explicit Deflater(Bytes& out) : out_(out) {
        if (deflateInit2(&z_, 9, Z_DEFLATED, 13, 6, Z_DEFAULT_STRATEGY) != Z_OK)
            throw InvalidOperationException("No memory to compress the save");
    }
    ~Deflater() { deflateEnd(&z_); }
    Deflater(const Deflater&) = delete;
    Deflater& operator=(const Deflater&) = delete;
    void Add(const std::uint8_t* data, std::size_t size, int flush = Z_NO_FLUSH) {
        z_.next_in = const_cast<std::uint8_t*>(data);
        z_.avail_in = static_cast<uInt>(size);
        std::uint8_t piece[1024];
        do {
            z_.next_out = piece;
            z_.avail_out = sizeof piece;
            if (deflate(&z_, flush) == Z_STREAM_ERROR) throw InvalidOperationException("The save did not compress");
            out_.insert(out_.end(), piece, piece + (sizeof piece - z_.avail_out));
        } while (z_.avail_out == 0 || z_.avail_in != 0);
    }
    void Number(std::uint64_t value) {
        std::uint8_t bytes[10];
        std::size_t n = 0;
        for (; value >= 128; value >>= 7) bytes[n++] = static_cast<std::uint8_t>(value | 128);
        bytes[n++] = static_cast<std::uint8_t>(value);
        Add(bytes, n);
    }

private:
    z_stream z_{};
    Bytes& out_;
};

class Inflater {
public:
    explicit Inflater(ByteSpan in) {
        if (inflateInit(&z_) != Z_OK) throw InvalidOperationException("No memory to read the save");
        z_.next_in = const_cast<std::uint8_t*>(in.data());
        z_.avail_in = static_cast<uInt>(in.size());
    }
    ~Inflater() { inflateEnd(&z_); }
    Inflater(const Inflater&) = delete;
    Inflater& operator=(const Inflater&) = delete;
    void Take(std::uint8_t* out, std::size_t size) {
        z_.next_out = out;
        z_.avail_out = static_cast<uInt>(size);
        while (z_.avail_out > 0) {
            const int result = inflate(&z_, Z_NO_FLUSH);
            if (result != Z_OK && !(result == Z_STREAM_END && z_.avail_out == 0))
                throw InvalidDataException("A damaged file in the save");
        }
    }
    std::uint64_t Number() {
        std::uint64_t value = 0;
        for (int shift = 0; shift < 63; shift += 7) {
            std::uint8_t byte = 0;
            Take(&byte, 1);
            value |= static_cast<std::uint64_t>(byte & 127) << shift;
            if (!(byte & 128)) return value;
        }
        throw InvalidDataException("A damaged file in the save");
    }

private:
    z_stream z_{};
};

constexpr std::size_t Key = 8, Step = 8;  // a run of Key + Step bytes that both have is always found

std::uint32_t Hash(const std::uint8_t* at) {
    std::uint32_t a, b;
    std::memcpy(&a, at, 4);
    std::memcpy(&b, at + 4, 4);
    return (a * 0x9E3779B1u) ^ (b * 0x85EBCA77u);
}

void Encode(ByteSpan target, ByteSpan base, Deflater& out) {
    std::vector<std::uint32_t> table;  // position in the base + 1
    int bits = 8;
    while (bits < 17 && (std::size_t{1} << bits) < base.size() / Step) bits++;
    if (base.size() >= Key) {
        table.assign(std::size_t{1} << bits, 0);
        for (std::size_t i = 0; i + Key <= base.size(); i += Step) {
            auto& slot = table[Hash(&base[i]) >> (32 - bits)];
            if (!slot) slot = static_cast<std::uint32_t>(i + 1);
        }
    }
    std::size_t done = 0, expect = 0;  // of the target written; where the base would go on
    const auto literal = [&](std::size_t end) {
        if (end == done) return;
        out.Number((end - done) * 2);
        out.Add(&target[done], end - done);
    };
    for (std::size_t i = 0; !table.empty() && i + Key <= target.size();) {
        std::size_t bestStart = 0, bestEnd = 0, bestFrom = 0;
        const auto consider = [&](std::size_t from) {
            if (from + Key > base.size() || std::memcmp(&target[i], &base[from], Key) != 0) return;
            std::size_t start = i, at = from;
            while (start > done && at > 0 && target[start - 1] == base[at - 1]) start--, at--;
            std::size_t end = i + Key, to = from + Key;
            while (end < target.size() && to < base.size() && target[end] == base[to]) end++, to++;
            if (end - start > bestEnd - bestStart) bestStart = start, bestEnd = end, bestFrom = at;
        };
        consider(expect + (i - done));  // the same place, past a few changed bytes
        const std::uint32_t slot = table[Hash(&target[i]) >> (32 - bits)];
        if (slot) consider(slot - 1);
        if (bestEnd == bestStart) {
            i++;
            continue;
        }
        literal(bestStart);
        const auto from = static_cast<std::int64_t>(bestFrom);
        const auto moved = from - static_cast<std::int64_t>(expect + (bestStart - done));
        out.Number((bestEnd - bestStart) * 2 + 1);
        out.Number(moved >= 0 ? static_cast<std::uint64_t>(moved) * 2 : static_cast<std::uint64_t>(-moved) * 2 - 1);
        expect = bestFrom + (bestEnd - bestStart);
        done = i = bestEnd;
    }
    literal(target.size());
}

void Decode(Inflater& in, ByteSpan base, std::span<std::uint8_t> out) {
    std::size_t done = 0, expect = 0;
    std::size_t literal = 0;  // of the last literal, which the copy's place is counted past
    while (done < out.size()) {
        const std::uint64_t n = in.Number();
        const std::size_t length = static_cast<std::size_t>(n / 2);
        if (length == 0 || length > out.size() - done) throw InvalidDataException("A damaged file in the save");
        if (!(n & 1)) {
            in.Take(&out[done], length);
            literal = length;
        } else {
            const std::uint64_t z = in.Number();
            const std::int64_t moved = z & 1 ? -static_cast<std::int64_t>(z / 2) - 1 : static_cast<std::int64_t>(z / 2);
            const std::int64_t from = static_cast<std::int64_t>(expect + literal) + moved;
            if (from < 0 || static_cast<std::uint64_t>(from) + length > base.size())
                throw InvalidDataException("A damaged file in the save");
            std::memcpy(&out[done], &base[static_cast<std::size_t>(from)], length);
            expect = static_cast<std::size_t>(from) + length;
            literal = 0;
        }
        done += length;
    }
}

struct Reader {
    ByteSpan data;
    std::size_t at = 0;
    ByteSpan Take(std::size_t size) {
        if (size > data.size() - at) throw InvalidDataException("A save that ends too soon");
        const auto part = data.subspan(at, size);
        at += size;
        return part;
    }
    std::uint32_t U32() { return Little32(Take(4).data()); }
    std::uint32_t U16() {
        const auto two = Take(2);
        return two[0] | two[1] << 8;
    }
    std::uint8_t U8() { return Take(1)[0]; }
    std::string Text(std::size_t size) {
        const auto part = Take(size);
        return std::string(part.begin(), part.end());
    }
};

// A blob: size and CRC of the file, size of its shrunk form, size, CRC and name of the base, the compressed delta.
struct Blob {
    std::uint32_t Size, Crc, Shrunk;
    BaseOf Base;
    ByteSpan Stream;
};
Blob Open(ByteSpan data) {
    Reader in{data};
    Blob blob;
    blob.Size = in.U32();
    blob.Crc = in.U32();
    blob.Shrunk = in.U32();
    blob.Base.Size = in.U32();
    blob.Base.Crc = in.U32();
    blob.Base.Path = in.Text(in.U16());
    blob.Stream = data.subspan(in.at);
    if (blob.Size > 1 << 24 || blob.Shrunk > 1 << 24) throw InvalidDataException("A damaged file in the save");
    return blob;
}

}  // namespace

std::uint32_t Crc(ByteSpan data, std::uint32_t crc) {
    return static_cast<std::uint32_t>(crc32(crc, data.data(), static_cast<uInt>(data.size())));
}

Packed Pack(ByteSpan target, ByteSpan base, const std::string& basePath) {
    const Bytes shrunk = Shrink(target, base);
    const ByteSpan form = shrunk.empty() ? target : ByteSpan(shrunk);
    Packed packed;
    std::uint32_t crc;
    if (shrunk.empty()) {
        packed.Size = static_cast<std::uint32_t>(target.size());
        crc = Crc(target);
    } else {
        Bytes wide;
        wide.reserve(target.size());
        Widen(ByteSpan(shrunk), wide);
        packed.Size = static_cast<std::uint32_t>(wide.size());
        crc = Crc(wide);
    }
    Bytes& out = packed.Blob;
    Put32(out, packed.Size);
    Put32(out, crc);
    Put32(out, static_cast<std::uint32_t>(form.size()));
    Put32(out, static_cast<std::uint32_t>(base.size()));
    Put32(out, Crc(base));
    Put16(out, basePath.size());
    out.insert(out.end(), basePath.begin(), basePath.end());
    {
        Deflater deflater(out);
        Encode(form, base, deflater);
        deflater.Add(nullptr, 0, Z_FINISH);
    }
    out.shrink_to_fit();
    return packed;
}

BaseOf ReadBase(ByteSpan blob) { return Open(blob).Base; }

void Unpack(ByteSpan data, ByteSpan base, std::vector<char>& out) {
    const Blob blob = Open(data);
    if (base.size() != blob.Base.Size || Crc(base) != blob.Base.Crc)
        throw InvalidDataException("The save was made with another copy of " + blob.Base.Path);
    Inflater inflater(blob.Stream);
    if (blob.Shrunk == blob.Size) {
        // Nothing was shrunk: straight into the file, without a second copy of it.
        out.resize(blob.Size);
        Decode(inflater, base, {reinterpret_cast<std::uint8_t*>(out.data()), out.size()});
    } else {
        Bytes form(blob.Shrunk);
        Decode(inflater, base, form);
        out.reserve(blob.Size);
        Widen(ByteSpan(form), out);
    }
    if (out.size() != blob.Size || Crc(ByteSpan(reinterpret_cast<const std::uint8_t*>(out.data()), out.size())) != blob.Crc)
        throw InvalidDataException("A damaged file in the save");
}

namespace {
constexpr std::uint16_t Version = 1;
}

std::size_t WrittenSize(const std::vector<Entry>& entries) {
    std::size_t size = 16 + 8;
    for (const Entry& entry : entries) size += 11 + entry.Path.size() + (entry.Deleted ? 0 : entry.Blob->size());
    return size;
}

bool Write(const Header& header, const std::vector<Entry>& entries, const Sink& sink) {
    std::uint32_t crc = 0;
    const auto put = [&](ByteSpan part) {
        crc = Crc(part, crc);
        return part.empty() || sink(part.data(), part.size());
    };
    Bytes head = {'P', 'B', 'S', 'V'};
    Put16(head, Version);
    Put16(head, entries.size());
    Put32(head, header.Lineage);
    Put32(head, header.Sequence);
    if (!put(head)) return false;
    for (const Entry& entry : entries) {
        head.clear();
        head.push_back(entry.Deleted ? 1 : 0);
        Put16(head, entry.Path.size());
        head.insert(head.end(), entry.Path.begin(), entry.Path.end());
        Put32(head, entry.Size);
        Put32(head, entry.Deleted ? 0 : static_cast<std::uint32_t>(entry.Blob->size()));
        if (!put(head)) return false;
        if (!entry.Deleted && !put(*entry.Blob)) return false;
    }
    Bytes tail;
    Put32(tail, crc);
    tail.insert(tail.end(), {'P', 'B', 'N', 'D'});
    return sink(tail.data(), tail.size());
}

std::vector<Parsed> Read(ByteSpan data, Header& header) {
    if (data.size() < 24 || std::memcmp(data.data(), "PBSV", 4) != 0 ||
        std::memcmp(data.data() + data.size() - 4, "PBND", 4) != 0 ||
        Crc(data.first(data.size() - 8)) != Little32(data.data() + data.size() - 8))
        throw InvalidDataException("The save is not whole");
    Reader in{data.first(data.size() - 8), 4};
    if (in.U16() != Version) throw InvalidDataException("The save is of another version");
    const std::size_t count = in.U16();
    header.Lineage = in.U32();
    header.Sequence = in.U32();
    std::vector<Parsed> entries(count);
    for (Parsed& entry : entries) {
        entry.Deleted = in.U8() != 0;
        entry.Path = in.Text(in.U16());
        entry.Size = in.U32();
        const auto blob = in.Take(in.U32());
        entry.Blob.assign(blob.begin(), blob.end());
    }
    return entries;
}

}  // namespace Base::SaveDelta
