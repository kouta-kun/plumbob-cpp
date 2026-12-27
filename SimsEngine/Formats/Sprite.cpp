#include "SimsEngine/Formats/Sprite.hpp"

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

namespace {
// The length of a C# array of width * height, which is int arithmetic there.
std::size_t PixelCount(int width, int height) {
    const int count = width * height;
    if (count < 0) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<std::size_t>(count);
}
}  // namespace

Sprite Sprite::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    const auto data = chunk.Data();
    const bool bigEndian = reader.Length() >= 4 && BinaryPrimitives::ReadUInt32LittleEndian(data.Span()) > 0xFFFF;
    const auto u32 = [&] { return bigEndian ? reader.U32BigEndian() : reader.U32(); };
    const std::uint32_t version = u32();
    const std::uint32_t count = u32();
    int paletteId = -1;
    if (version >= 502) {
        const auto id = static_cast<int>(u32());
        if (id >= 0) paletteId = id;
    }
    if (std::int64_t{count} > reader.Remaining() / 4)
        throw reader.Error(std::to_string(count) + " frame offsets do not fit the chunk");
    std::vector<int> offsets(count);
    for (auto& offset : offsets) offset = static_cast<int>(u32());
    std::vector<IndexedFrame> frames;
    frames.reserve(count);
    for (const int offset : offsets) {
        reader.Position = offset;
        frames.push_back(ReadFrame(reader, bigEndian));
    }
    const int sets = version == 501 || version == 503 ? 2 : version == 506 ? 5 : 1;
    return Sprite(version, bigEndian, paletteId, sets, std::move(frames));
}

IndexedFrame Sprite::ReadFrame(ResourceReader& reader, bool bigEndian) {
    const int start = reader.Position;
    const auto bounds = reader.Bytes(4);
    const auto boundsLeft = bigEndian ? BinaryPrimitives::ReadInt16BigEndian(bounds)
                                      : BinaryPrimitives::ReadInt16LittleEndian(bounds);
    const auto boundsTop = bigEndian ? BinaryPrimitives::ReadInt16BigEndian(bounds.subspan(2))
                                     : BinaryPrimitives::ReadInt16LittleEndian(bounds.subspan(2));
    const int height = bigEndian ? reader.U16BigEndian() : reader.U16();
    const int width = bigEndian ? reader.U16BigEndian() : reader.U16();
    IndexedFrame frame{boundsLeft, boundsTop, width, height, {}, {}, false};
    frame.Indices.resize(PixelCount(width, height));
    frame.Opaque.resize(PixelCount(width, height));
    int row = -1, x = 0;
    const auto put = [&](int column, std::uint8_t index) {
        if (row < 0 || row >= height || column < 0 || column >= width) {
            frame.WritesOutside = true;
            return;
        }
        frame.Indices[row * width + column] = index;
        frame.Opaque[row * width + column] = 1;
    };
    while (reader.Remaining() >= 2) {
        const auto command = reader.U8();
        const auto count = reader.U8();
        switch (command) {
            case 1:
                x += count;
                break;
            case 2: {
                const auto color = reader.U8();
                reader.U8();
                for (int column = 0; column < count; column++) put(x++, color);
                break;
            }
            case 3:
                for (const auto pixel : reader.Bytes(count)) put(x++, pixel);
                if (((reader.Position - start) & 1) != 0 && reader.Remaining() > 0) reader.Position++;
                break;
            case 4:
                row++;
                x = 0;
                break;
            case 9:
                row += count;
                break;
            case 5:
                return frame;
        }
    }
    throw reader.Error("frame has no end command");
}

// A large sprite read a frame at a time: whole, it is a block a small heap may not have. Nothing when anything about it
// is unusual; the whole read then says what.
std::optional<DepthSprite> DepthSprite::ReadInPieces(const IffFile& file, const IffChunk& chunk) {
    const int length = chunk.BodyLength();
    if (length < 12) return std::nullopt;
    auto head = file.Reader(chunk, chunk.Piece(0, 12));
    const auto version = head.U32();
    std::vector<DepthFrame> frames;
    int paletteId;
    if (version == 1000) {
        const auto count = head.U32();
        paletteId = head.S32();
        if (std::int64_t{count} > (length - 12) / 4) return std::nullopt;
        auto table = file.Reader(chunk, chunk.Piece(12, static_cast<int>(count) * 4));
        std::vector<int> offsets(count);
        for (auto& offset : offsets) offset = table.S32();
        auto starts = offsets;
        std::sort(starts.begin(), starts.end());
        frames.reserve(count);
        for (const int offset : offsets) {
            if (offset < 12 || offset > length) return std::nullopt;
            const auto next = std::upper_bound(starts.begin(), starts.end(), offset);
            const int end = next == starts.end() ? length : std::min(*next, length);
            auto reader = file.Reader(chunk, chunk.Piece(offset, end - offset));
            frames.push_back(ReadFrame(reader));
        }
    } else if (version == 1001) {
        paletteId = head.S32();
        const auto count = head.U32();
        if (std::int64_t{count} > (length - 12) / 8) return std::nullopt;
        int position = 12;
        for (std::uint32_t index = 0; index < count; index++) {
            if (position > length - 8) return std::nullopt;
            auto header = file.Reader(chunk, chunk.Piece(position, 8));
            header.U32();
            const int size = header.S32();
            position += 8;
            if (size < 0 || size > length - position) return std::nullopt;
            auto reader = file.Reader(chunk, chunk.Piece(position, size));
            frames.push_back(ReadFrame(reader));
            position += size;
        }
    } else {
        return std::nullopt;
    }
    return DepthSprite(version, paletteId < 0 ? -1 : paletteId, std::move(frames));
}

DepthSprite DepthSprite::Read(const IffFile& file, const IffChunk& chunk) {
    constexpr int Large = 32 * 1024;
    if (chunk.ReadsInPieces() && chunk.BodyLength() > Large) {
        try {
            if (auto sprite = ReadInPieces(file, chunk)) return std::move(*sprite);
        } catch (const ResourceFormatException&) {
        }
    }
    auto reader = file.Reader(chunk);
    const auto version = reader.U32();
    std::vector<DepthFrame> frames;
    int paletteId;
    if (version == 1000) {
        const auto count = reader.U32();
        paletteId = reader.S32();
        if (std::int64_t{count} > reader.Remaining() / 4)
            throw reader.Error(std::to_string(count) + " frame offsets do not fit the chunk");
        std::vector<int> offsets(count);
        for (auto& offset : offsets) offset = reader.S32();
        for (const int offset : offsets) {
            reader.Position = offset;
            frames.push_back(ReadFrame(reader));
        }
    } else if (version == 1001) {
        paletteId = reader.S32();
        const auto count = reader.U32();
        if (std::int64_t{count} > reader.Remaining() / 8)
            throw reader.Error(std::to_string(count) + " frames do not fit the chunk");
        for (std::uint32_t index = 0; index < count; index++) {
            reader.U32();
            const int size = reader.S32();
            const int next = reader.Position + size;
            frames.push_back(ReadFrame(reader));
            if (size < 0 || next > reader.Length())
                throw reader.Error("frame size " + std::to_string(size) + " runs past the chunk");
            reader.Position = next;
        }
    } else {
        throw reader.Error("version " + std::to_string(version) + " is not a sprite version");
    }
    return DepthSprite(version, paletteId < 0 ? -1 : paletteId, std::move(frames));
}

DepthFrame DepthSprite::ReadFrame(ResourceReader& reader) {
    const int width = reader.U16();
    const int height = reader.U16();
    const auto flags = reader.U32();
    const auto paletteId = reader.U16();
    const auto transparent = reader.U16();
    const auto y = reader.S16();
    const auto x = reader.S16();
    DepthFrame frame{width, height, flags, paletteId, transparent, x, y, {}, {}, {}, false};
    frame.Indices.resize(PixelCount(width, height));
    frame.Depth.resize(PixelCount(width, height));
    frame.Alpha.resize(PixelCount(width, height));
    int row = -1, nextRow = 0, column = 0;
    const auto put = [&](std::uint8_t index, std::uint8_t z, std::uint8_t a) {
        if (row < 0 || row >= height || column < 0 || column >= width) {
            frame.WritesOutside = true;
        } else {
            const int pixel = row * width + column;
            frame.Indices[pixel] = index;
            frame.Depth[pixel] = z;
            frame.Alpha[pixel] = a;
        }
        column++;
    };
    while (reader.Remaining() >= 2) {
        const auto word = reader.U16();
        const int count = word & 0x1FFF;
        switch (word & 0xE000) {
            case 0x0000:
                row = nextRow++;
                column = 0;
                break;
            case 0x8000:
                nextRow += count;
                break;
            case 0x6000:
                column += count;
                break;
            case 0x2000:
                for (int pixel = 0; pixel < count; pixel++) {
                    const auto pair = reader.Bytes(2);
                    put(pair[1], pair[0], 31);
                }
                Align(reader);
                break;
            case 0x4000:
                for (int pixel = 0; pixel < count; pixel++) {
                    const auto triple = reader.Bytes(3);
                    put(triple[1], triple[0], triple[2]);
                }
                Align(reader);
                break;
            case 0xC000:
                for (const auto index : reader.Bytes(count)) put(index, 0, 31);
                Align(reader);
                break;
            case 0xA000:
                return frame;
        }
    }
    throw reader.Error("frame has no end command");
}

void DepthSprite::Align(ResourceReader& reader) {
    if ((reader.Position & 1) != 0 && reader.Remaining() > 0) reader.Position++;
}

}  // namespace SimsEngine::Formats
