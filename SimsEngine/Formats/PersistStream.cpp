#include "SimsEngine/Formats/PersistStream.hpp"

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

namespace {
constexpr std::uint8_t ByteWidths[] = {2, 4, 6, 8};
constexpr std::uint8_t Int16Widths[] = {5, 8, 13, 16};
constexpr std::uint8_t Int32Widths[] = {6, 11, 21, 32};
}  // namespace

PersistReader::PersistReader(const IffFile& file, const IffChunk& chunk) : reader_(file.Reader(chunk)) {
    swap_ = reader_.U8() != 0;
    reader_.Bytes(3);
    version_ = reader_.S32();
    reader_.Bytes(4);
}

void PersistReader::BeginFieldCoding() {
    coded_ = true;
    bitMask_ = 0;
}

void PersistReader::ReadCodingFlag() {
    if (Bool()) BeginFieldCoding();
}

std::uint32_t PersistReader::Bits(int count) {
    std::uint32_t value = 0;
    for (int bit = count - 1; bit >= 0; bit--) {
        if (bitMask_ == 0) {
            bits_ = reader_.U8();
            bitMask_ = 0x80;
        }
        if ((bits_ & bitMask_) != 0) value |= 1u << bit;
        bitMask_ >>= 1;
    }
    return value;
}

std::uint32_t PersistReader::Field(const std::uint8_t (&widths)[4]) {
    if (Bits(1) == 0) return 0;
    const int width = widths[Bits(2)];
    const auto value = Bits(width);
    const auto sign = 0xFFFFFFFFu << (width - 1);
    return (value & sign) != 0 ? value | sign : value;
}

std::int32_t PersistReader::Int32() {
    if (coded_) return static_cast<std::int32_t>(Field(Int32Widths));
    const auto bytes = reader_.Bytes(4);
    return swap_ ? BinaryPrimitives::ReadInt32BigEndian(bytes) : BinaryPrimitives::ReadInt32LittleEndian(bytes);
}

float PersistReader::Single() { return BinaryPrimitives::Int32BitsToSingle(Int32()); }

std::int16_t PersistReader::Int16() {
    if (coded_) return static_cast<std::int16_t>(Field(Int16Widths));
    const auto bytes = reader_.Bytes(2);
    return swap_ ? BinaryPrimitives::ReadInt16BigEndian(bytes) : BinaryPrimitives::ReadInt16LittleEndian(bytes);
}

std::vector<std::int16_t> PersistReader::Int16s(int count) {
    if (count < 0) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    std::vector<std::int16_t> values(count);
    for (auto& value : values) value = Int16();
    return values;
}

std::uint8_t PersistReader::Byte() { return coded_ ? static_cast<std::uint8_t>(Field(ByteWidths)) : reader_.U8(); }

std::string PersistReader::String() {
    bitMask_ = 0;
    return reader_.EvenPaddedString();
}

void PersistReader::BeginBlock() {
    bitMask_ = 0;
    const auto bytes = reader_.Bytes(4);
    nextBlock_ = swap_ ? BinaryPrimitives::ReadInt32BigEndian(bytes) : BinaryPrimitives::ReadInt32LittleEndian(bytes);
}

void PersistReader::EndBlock() {
    if (nextBlock_ < Position() - HeaderSize || BlockEnd() > reader_.Length())
        throw Error("block end " + std::to_string(nextBlock_) + " is outside the chunk");
    bitMask_ = 0;
    reader_.Position = BlockEnd();
}

Base::ByteSpan PersistReader::BytesTo(int end) {
    if (end < Position() || end > reader_.Length()) throw Error("offset " + std::to_string(end) + " is outside the chunk");
    return reader_.Bytes(end - Position());
}

int PersistReader::Count(int minimumSize) {
    const auto count = Int32();
    // When field coded, a zero value occupies only a single bit.
    if (count < 0 || count > (coded_ ? Remaining() * 8 + 8 : Remaining() / minimumSize))
        throw Error(std::to_string(count) + " entries do not fit the chunk");
    return count;
}

}  // namespace SimsEngine::Formats
