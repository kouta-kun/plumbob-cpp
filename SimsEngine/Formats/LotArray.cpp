#include "SimsEngine/Formats/LotArray.hpp"

#include <algorithm>
#include <climits>

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

LotArray LotArray::CreateEmpty(int rows, int width, int elementSize) {
    const auto size = static_cast<std::int64_t>(rows) * width * elementSize;
    if (rows < 0 || width < 0 || elementSize < 0 || size > INT_MAX)
        throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return LotArray(false, 0, 0, rows, width, elementSize, false, Base::Bytes(static_cast<std::size_t>(size)));
}

Base::ByteSpan LotArray::Element(int row, int column) const {
    const int start = (row * width_ + column) * elementSize_;
    if (start < 0 || static_cast<std::size_t>(start) + elementSize_ > data_.size())
        throw Base::ArgumentOutOfRangeException("element is outside the array");
    return Base::ByteSpan(data_).subspan(start, elementSize_);
}

LotArray LotArray::Read(const IffFile& file, const IffChunk& chunk) {
    auto reader = file.Reader(chunk);
    const auto first = reader.S16();
    if (first != 0) {
        const auto oldRows = reader.S16();
        const auto oldWidth = reader.S16();
        const auto oldSize = Size(reader, oldRows, oldWidth, first);
        reader.Bytes(oldRows * 4 + 8 - reader.Position);
        const auto bytes = reader.Bytes(oldSize);
        return LotArray(true, first, 0, oldRows, oldWidth, first, false, Base::Bytes(bytes.begin(), bytes.end()));
    }

    const auto field1 = reader.S16();
    const auto rows = reader.S32();
    const auto width = reader.S32();
    const auto elementSize = reader.S32();
    const bool coded = reader.U32() != 0;
    Base::Bytes data(static_cast<std::size_t>(Size(reader, rows, width, elementSize)));
    const auto length = static_cast<int>(data.size());
    if (!coded) {
        const auto bytes = reader.Bytes(length);
        std::copy(bytes.begin(), bytes.end(), data.begin());
    } else {
        int at = 0;
        while (at < length) {
            const auto header = reader.U16();
            const int run = header & 0x7fff;
            if (run > length - at) throw reader.Error("run of " + std::to_string(run) + " bytes passes the end of the array");
            if ((header & 0x8000) != 0) {
                const auto value = reader.U8();
                data[at] = value;
                std::fill_n(data.begin() + at, run, value);
            } else {
                const auto bytes = reader.Bytes(run);
                std::copy(bytes.begin(), bytes.end(), data.begin() + at);
            }
            at += run;
            if ((reader.Position & 1) != 0) reader.U8();
        }
    }
    return LotArray(false, first, field1, rows, width, elementSize, coded, std::move(data));
}

Base::Bytes LotArray::ToChunkData(Base::ByteSpan data, std::optional<int> elementSize) const {
    if (oldLayout_) throw Base::NotSupportedException("Old-layout lot arrays are not written");
    const int size = elementSize.value_or(elementSize_);
    if (size <= 0) throw Base::ArgumentOutOfRangeException("elementSize");
    if (static_cast<int>(data.size()) != rows_ * width_ * size)
        throw Base::ArgumentException("Array holds " + std::to_string(rows_ * width_ * size) + " bytes, not " +
                                      std::to_string(data.size()));
    Base::Bytes chunk(20 + data.size());
    const auto span = std::span(chunk);
    BinaryPrimitives::WriteInt16LittleEndian(span, field0_);
    BinaryPrimitives::WriteInt16LittleEndian(span.subspan(2), field1_);
    BinaryPrimitives::WriteInt32LittleEndian(span.subspan(4), rows_);
    BinaryPrimitives::WriteInt32LittleEndian(span.subspan(8), width_);
    BinaryPrimitives::WriteInt32LittleEndian(span.subspan(12), size);
    std::copy(data.begin(), data.end(), chunk.begin() + 20);
    return chunk;
}

int LotArray::Size(const ResourceReader& reader, int rows, int width, int elementSize) {
    if (rows < 0 || width < 0 || elementSize < 0)
        throw reader.Error("negative array size " + std::to_string(rows) + " x " + std::to_string(width) + " x " +
                           std::to_string(elementSize));
    const auto size = static_cast<std::int64_t>(static_cast<std::uint64_t>(std::int64_t{rows} * width) *
                                                static_cast<std::uint64_t>(elementSize));
    if (size > INT_MAX || size > reader.Remaining() * std::int64_t{0x8000})
        throw reader.Error("array of " + std::to_string(size) + " bytes does not fit the chunk");
    return static_cast<int>(size);
}

}  // namespace SimsEngine::Formats
