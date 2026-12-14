#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "Base/Exceptions.hpp"
#include "Base/Memory.hpp"
#include "Base/Text.hpp"

namespace SimsEngine::Formats {

class ResourceFormatException : public Base::FormatException {
public:
    ResourceFormatException(const std::string& source, const std::optional<std::string>& chunk, int offset,
                            const std::string& problem);

    const std::string& File() const { return file_; }
    const std::optional<std::string>& Chunk() const { return chunk_; }
    int Offset() const { return offset_; }

private:
    std::string file_;
    std::optional<std::string> chunk_;
    int offset_;
};

class ResourceReader {
public:
    ResourceReader(Base::ReadOnlyMemory data, std::string source, std::optional<std::string> chunk = std::nullopt);

    int Position = 0;
    int Length() const { return static_cast<int>(data_.Length()); }
    int Remaining() const { return Length() - Position; }

    ResourceFormatException Error(const std::string& problem) const;

    // The result is valid while this reader, or another owner of the data, is alive.
    Base::ByteSpan Bytes(int count);

    std::uint8_t U8();
    std::int8_t S8();
    std::uint16_t U16();
    std::int16_t S16();
    std::uint32_t U32();
    std::int32_t S32();
    std::uint16_t U16BigEndian();
    std::uint32_t U32BigEndian();

    std::string CString(std::uint8_t language = 0);
    std::string EvenPaddedString();
    std::string VariableLengthString();
    std::string PascalString(std::uint8_t language = 0);

    static std::string Latin1(Base::ByteSpan bytes);
    static const Base::Encoding& GetCodePageEncoding(int codepage);
    static const Base::Encoding& EncodingForLanguage(std::uint8_t language);
    static std::string Decode(Base::ByteSpan bytes, std::uint8_t language = 0);

private:
    Base::ReadOnlyMemory data_;
    std::string source_;
    std::optional<std::string> chunk_;
};

}  // namespace SimsEngine::Formats
