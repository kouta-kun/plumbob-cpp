#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "Base/Memory.hpp"

namespace SimsEngine::Formats {

class PersistWriter {
public:
    static constexpr int HeaderSize = 12;

    static PersistWriter Start(bool swap, int version, const std::string& tag, int positionOffset = 0);

    int Position() const { return static_cast<int>(output_.size()); }
    void WriteCodingFlag(bool coded);
    bool FieldCoded() const { return coded_; }

    // Field-coded values >= 0x80 exceed 7-bit signed range and must force the 8-bit width.
    void Byte(std::uint8_t value);
    void Bool(bool value) { Byte(value ? 1 : 0); }
    void Int16(std::int16_t value);
    void Int16s(std::span<const std::int16_t> values);
    void Int32(std::int32_t value);
    void UInt32(std::uint32_t value) { Int32(static_cast<std::int32_t>(value)); }
    void Single(float value);
    void String(const std::string& value);
    void Raw(Base::ByteSpan bytes);
    void BeginBlock();
    void EndBlock();
    Base::Bytes ToArray();

private:
    static constexpr std::uint8_t StringAlignmentPadByte = 0xA3;

    PersistWriter(bool swap, int positionOffset) : swap_(swap), positionOffset_(positionOffset) {}
    void Field(const std::uint8_t (&widths)[4], std::int64_t value, int size);
    void Bits(std::uint32_t value, int count);
    void FlushBits();
    void WriteRawByte(std::uint8_t value) { output_.push_back(value); }
    void WriteRawInt16(std::int16_t value);
    void WriteRawInt32(std::int32_t value, bool swap);

    Base::Bytes output_;
    bool swap_;
    int positionOffset_;
    bool coded_ = false;
    int bitMask_ = 0;
    std::uint8_t bits_ = 0;
    int blockStart_ = 0;
};

}  // namespace SimsEngine::Formats
