#include "SimsEngine/Formats/PersistWriter.hpp"

#include <limits>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/Text.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

namespace {
constexpr std::uint8_t ByteWidths[] = {2, 4, 6, 8};
constexpr std::uint8_t Int16Widths[] = {5, 8, 13, 16};
constexpr std::uint8_t Int32Widths[] = {6, 11, 21, 32};
}  // namespace

PersistWriter PersistWriter::Start(bool swap, int version, const std::string& tag, int positionOffset) {
    if (tag.size() != 4) throw Base::ArgumentException("The stored tag is four characters.");
    PersistWriter writer(swap, positionOffset);
    writer.output_ = {static_cast<std::uint8_t>(swap ? 1 : 0), 0, 0, 0};
    writer.WriteRawInt32(version, false);
    writer.output_.insert(writer.output_.end(), tag.begin(), tag.end());
    return writer;
}

void PersistWriter::WriteCodingFlag(bool coded) {
    WriteRawByte(coded ? 1 : 0);
    coded_ = coded;
}

void PersistWriter::Byte(std::uint8_t value) {
    if (!coded_) {
        WriteRawByte(value);
        return;
    }
    if (value == 0) {
        Bits(0, 1);
        return;
    }
    Bits(1, 1);
    if (value >= 0x80) {
        Bits(3, 2);
        Bits(value, 8);
        return;
    }
    for (std::uint32_t index = 0; index < 4; index++) {
        const int width = ByteWidths[index];
        if (value > (1 << (width - 1)) - 1) continue;
        Bits(index, 2);
        Bits(value, width);
        return;
    }
}

void PersistWriter::Int16(std::int16_t value) {
    if (coded_)
        Field(Int16Widths, value, 16);
    else
        WriteRawInt16(value);
}

void PersistWriter::Int16s(std::span<const std::int16_t> values) {
    for (const auto value : values) Int16(value);
}

void PersistWriter::Int32(std::int32_t value) {
    if (coded_)
        Field(Int32Widths, value, 32);
    else
        WriteRawInt32(value, swap_);
}

void PersistWriter::Single(float value) { Int32(BinaryPrimitives::SingleToInt32Bits(value)); }

void PersistWriter::String(const std::string& value) {
    FlushBits();
    const auto bytes = Base::Encoding::Latin1().GetBytes(value);
    output_.insert(output_.end(), bytes.begin(), bytes.end());
    output_.push_back(0);
    if (((Position() + positionOffset_) & 1) != 0) output_.push_back(StringAlignmentPadByte);
}

void PersistWriter::Raw(Base::ByteSpan bytes) {
    FlushBits();
    output_.insert(output_.end(), bytes.begin(), bytes.end());
}

void PersistWriter::BeginBlock() {
    FlushBits();
    blockStart_ = Position();
    WriteRawInt32(0, swap_);
}

void PersistWriter::EndBlock() {
    FlushBits();
    const int end = Position() - HeaderSize;
    const auto at = std::span(output_).subspan(blockStart_, 4);
    if (swap_)
        BinaryPrimitives::WriteInt32BigEndian(at, end);
    else
        BinaryPrimitives::WriteInt32LittleEndian(at, end);
}

Base::Bytes PersistWriter::ToArray() {
    FlushBits();
    return output_;
}

void PersistWriter::Field(const std::uint8_t (&widths)[4], std::int64_t value, int size) {
    if (value == 0) {
        Bits(0, 1);
        return;
    }
    Bits(1, 1);
    for (std::uint32_t index = 0; index < 4; index++) {
        const int width = widths[index];
        const std::int64_t minimum =
            width == 32 ? std::numeric_limits<std::int32_t>::min() : -(std::int64_t{1} << (width - 1));
        const std::int64_t maximum =
            width == 32 ? std::numeric_limits<std::int32_t>::max() : (std::int64_t{1} << (width - 1)) - 1;
        if (value < minimum || value > maximum) continue;
        Bits(index, 2);
        const auto mask = width == 32 ? 0xFFFFFFFFu : (1u << width) - 1;
        Bits(static_cast<std::uint32_t>(value) & mask, width);
        return;
    }
    throw Base::ArgumentOutOfRangeException(std::to_string(value) + " does not fit a " + std::to_string(size) +
                                            "-bit field.");
}

void PersistWriter::Bits(std::uint32_t value, int count) {
    for (int bit = count - 1; bit >= 0; bit--) {
        if (bitMask_ == 0) {
            bits_ = 0;
            bitMask_ = 0x80;
        }
        if ((value & (1u << bit)) != 0) bits_ = static_cast<std::uint8_t>(bits_ | bitMask_);
        bitMask_ >>= 1;
        if (bitMask_ == 0) output_.push_back(bits_);
    }
}

void PersistWriter::FlushBits() {
    if (bitMask_ != 0 && bitMask_ != 0x80) output_.push_back(bits_);
    bitMask_ = 0;
    bits_ = 0;
}

void PersistWriter::WriteRawInt16(std::int16_t value) {
    std::uint8_t bytes[2];
    if (swap_)
        BinaryPrimitives::WriteInt16BigEndian(bytes, value);
    else
        BinaryPrimitives::WriteInt16LittleEndian(bytes, value);
    output_.insert(output_.end(), bytes, bytes + 2);
}

void PersistWriter::WriteRawInt32(std::int32_t value, bool swap) {
    std::uint8_t bytes[4];
    if (swap)
        BinaryPrimitives::WriteInt32BigEndian(bytes, value);
    else
        BinaryPrimitives::WriteInt32LittleEndian(bytes, value);
    output_.insert(output_.end(), bytes, bytes + 4);
}

}  // namespace SimsEngine::Formats
