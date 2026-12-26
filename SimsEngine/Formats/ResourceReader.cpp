#include "SimsEngine/Formats/ResourceReader.hpp"

#include <algorithm>
#include <utility>

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

ResourceFormatException::ResourceFormatException(const std::string& source, const std::optional<std::string>& chunk,
                                                 int offset, const std::string& problem)
    : Base::FormatException(source + (chunk ? " " + *chunk : "") + " at byte " + std::to_string(offset) + ": " + problem),
      file_(source),
      chunk_(chunk),
      offset_(offset) {}

ResourceReader::ResourceReader(Base::ReadOnlyMemory data, std::string source, std::optional<std::string> chunk)
    : data_(std::move(data)), source_(std::move(source)), chunk_(std::move(chunk)) {}

ResourceFormatException ResourceReader::Error(const std::string& problem) const {
    return ResourceFormatException(source_, chunk_, Position, problem);
}

Base::ByteSpan ResourceReader::Bytes(int count) {
    if (count < 0 || count > Remaining())
        throw Error("needs " + std::to_string(count) + " bytes, " + std::to_string(Remaining()) + " left");
    if (Position < 0) throw Base::ArgumentOutOfRangeException("start is outside the data");
    const auto span = data_.Span().subspan(static_cast<std::size_t>(Position), static_cast<std::size_t>(count));
    Position += count;
    return span;
}

std::uint8_t ResourceReader::U8() { return Bytes(1)[0]; }
std::int8_t ResourceReader::S8() { return static_cast<std::int8_t>(U8()); }
std::uint16_t ResourceReader::U16() { return BinaryPrimitives::ReadUInt16LittleEndian(Bytes(2)); }
std::int16_t ResourceReader::S16() { return BinaryPrimitives::ReadInt16LittleEndian(Bytes(2)); }
std::uint32_t ResourceReader::U32() { return BinaryPrimitives::ReadUInt32LittleEndian(Bytes(4)); }
std::int32_t ResourceReader::S32() { return BinaryPrimitives::ReadInt32LittleEndian(Bytes(4)); }
std::uint16_t ResourceReader::U16BigEndian() { return BinaryPrimitives::ReadUInt16BigEndian(Bytes(2)); }
std::uint32_t ResourceReader::U32BigEndian() { return BinaryPrimitives::ReadUInt32BigEndian(Bytes(4)); }

std::string ResourceReader::CString(std::uint8_t language) {
    if (Position < 0 || Position > Length()) throw Base::ArgumentOutOfRangeException("start is outside the data");
    const auto rest = data_.Span().subspan(static_cast<std::size_t>(Position));
    const auto found = std::find(rest.begin(), rest.end(), std::uint8_t{0});
    const bool terminated = found != rest.end();
    const auto bytes = rest.first(static_cast<std::size_t>(found - rest.begin()));
    Position += static_cast<int>(terminated ? bytes.size() + 1 : rest.size());
    return language == 0 ? Latin1(bytes) : Decode(bytes, language);
}

std::string ResourceReader::EvenPaddedString() {
    auto text = CString();
    if ((Position & 1) != 0 && Position < Length()) Position++;
    return text;
}

std::string ResourceReader::VariableLengthString() {
    int length = 0, shift = 0;
    std::uint8_t part;
    do {
        part = U8();
        length |= (part & 0x7f) << shift;
        shift += 7;
    } while ((part & 0x80) != 0 && shift < 32);
    return Base::Encoding::UTF8().GetString(Bytes(length));
}

std::string ResourceReader::PascalString(std::uint8_t language) {
    const auto bytes = Bytes(U8());
    return language == 0 ? Latin1(bytes) : Decode(bytes, language);
}

std::string ResourceReader::Latin1(Base::ByteSpan bytes) { return Base::Encoding::Latin1().GetString(bytes); }

const Base::Encoding& ResourceReader::GetCodePageEncoding(int codepage) { return Base::Encoding::GetEncoding(codepage); }

const Base::Encoding& ResourceReader::EncodingForLanguage(std::uint8_t language) {
#ifdef SIMS_ENGLISH_ONLY
    static_cast<void>(language);
    return GetCodePageEncoding(1252);
#else
    switch (language) {
        case 12: return GetCodePageEncoding(1255);
        case 13: return GetCodePageEncoding(1251);
        case 15: return GetCodePageEncoding(932);
        case 16: return GetCodePageEncoding(1250);
        case 17: return GetCodePageEncoding(950);
        case 18: return GetCodePageEncoding(936);
        case 19: return GetCodePageEncoding(874);
        case 20: return GetCodePageEncoding(949);
        default: return GetCodePageEncoding(1252);
    }
#endif
}

std::string ResourceReader::Decode(Base::ByteSpan bytes, std::uint8_t language) {
    return EncodingForLanguage(language).GetString(bytes);
}

}  // namespace SimsEngine::Formats
