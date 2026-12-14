#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

class PersistReader {
public:
    static constexpr int HeaderSize = 12;

    PersistReader(const IffFile& file, const IffChunk& chunk);

    int Version() const { return version_; }
    int Position() const { return reader_.Position; }
    int Remaining() const { return reader_.Remaining(); }
    ResourceFormatException Error(const std::string& problem) const { return reader_.Error(problem); }
    bool FieldCoded() const { return coded_; }

    void BeginFieldCoding();
    void ReadCodingFlag();
    std::int32_t Int32();
    float Single();
    std::int16_t Int16();
    std::vector<std::int16_t> Int16s(int count);
    std::uint8_t Byte();
    bool Bool() { return Byte() != 0; }
    std::string String();
    void BeginBlock();
    int BlockEnd() const { return nextBlock_ + HeaderSize; }
    void EndBlock();
    // Valid while this reader is alive.
    Base::ByteSpan BytesTo(int end);
    int Count(int minimumSize);

private:
    std::uint32_t Bits(int count);
    std::uint32_t Field(const std::uint8_t (&widths)[4]);

    ResourceReader reader_;
    bool swap_ = false;
    bool coded_ = false;
    int bitMask_ = 0;
    std::uint8_t bits_ = 0;
    int nextBlock_ = 0;
    int version_ = 0;
};

}  // namespace SimsEngine::Formats
