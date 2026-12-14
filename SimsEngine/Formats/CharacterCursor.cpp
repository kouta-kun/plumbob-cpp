#include "SimsEngine/Formats/CharacterCursor.hpp"

#include <algorithm>
#include <cmath>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Number.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

namespace {
// char.ToLowerInvariant on a Latin-1 character.
std::uint8_t LowerLatin1(std::uint8_t value) {
    return (value >= 'A' && value <= 'Z') || (value >= 0xC0 && value <= 0xDE && value != 0xD7)
               ? static_cast<std::uint8_t>(value + 32)
               : value;
}

int IndexOfNewline(Base::ByteSpan span) {
    const auto found = std::find(span.begin(), span.end(), std::uint8_t{'\n'});
    return found == span.end() ? -1 : static_cast<int>(found - span.begin());
}
}  // namespace

CharacterCursor::CharacterCursor(const Base::ReadOnlyMemory& data, const std::string& source, bool isText,
                                 int initialLineCount, int start)
    : data_(data),
      source_(source),
      isText_(isText),
      initialLineCount_(initialLineCount),
      nextLineOffset_(start),
      remainingLines_(initialLineCount),
      position_(start) {}

CharacterCursor CharacterCursor::Binary(const Base::ReadOnlyMemory& data, const std::string& source, int start) {
    return CharacterCursor(data, source, false, 0, start);
}

CharacterCursor CharacterCursor::Text(const Base::ReadOnlyMemory& data, const std::string& source, int start) {
    const auto span = data.Span();
    int lineCount = 0;
    int pos = start;
    while (pos < static_cast<int>(span.size())) {
        const int nl = IndexOfNewline(span.subspan(pos));
        lineCount++;
        if (nl < 0) break;
        pos += nl + 1;
    }
    return CharacterCursor(data, source, true, lineCount, start);
}

int CharacterCursor::Remaining() const { return !isText_ ? Length() - position_ : remainingLines_; }

int CharacterCursor::Offset() const {
    if (!isText_) return position_;
    if (initialLineCount_ == 0) return 0;
    return remainingLines_ > 0 ? nextLineOffset_ : lastConsumedLineOffset_;
}

ResourceFormatException CharacterCursor::Error(const std::string& problem) const {
    return ResourceFormatException(source_, std::nullopt, Offset(), problem);
}

int CharacterCursor::Count(int minimumBytes) {
    const auto value = Int32();
    if (value < 0) throw Error("negative count " + std::to_string(value));
    const int room = !isText_ ? Remaining() / minimumBytes : Remaining();
    if (value > room)
        throw Error("count " + std::to_string(value) + " cannot fit in the " + std::to_string(Remaining()) + " " +
                    (!isText_ ? "bytes" : "lines") + " left");
    return value;
}

std::int32_t CharacterCursor::Int32() {
    if (!isText_) {
        if (Length() - position_ < 4) throw Error("needs 4 bytes, " + std::to_string(Length() - position_) + " left");
        const auto value = BinaryPrimitives::ReadInt32LittleEndian(data_.Span().subspan(position_));
        position_ += 4;
        return value;
    }
    const auto text = ResourceReader::Latin1(NextTokenSpan());
    const auto number = Base::TryParseInt32(text, false);
    if (!number) throw Error("\"" + text + "\" is not an integer");
    return *number;
}

float CharacterCursor::Float32() {
    if (!isText_) {
        if (Length() - position_ < 4) throw Error("needs 4 bytes, " + std::to_string(Length() - position_) + " left");
        const auto value = BinaryPrimitives::ReadSingleLittleEndian(data_.Span().subspan(position_));
        position_ += 4;
        return value;
    }
    const auto text = ResourceReader::Latin1(NextTokenSpan());
    const auto number = Base::TryParseSingle(text);
    if (!number) throw Error("\"" + text + "\" is not a number");
    return *number;
}

std::string CharacterCursor::Text() {
    if (!isText_) {
        int length = U8();
        if (length == 0xFF) {
            const auto extended = Int32();
            if (extended < 0 || extended > Remaining())
                throw Error("string length " + std::to_string(extended) + " runs past the data");
            length = extended;
        }
        if (length > Remaining()) throw Error("string of " + std::to_string(length) + " bytes runs past the data");
        auto text = ResourceReader::Latin1(data_.Span().subspan(position_, length));
        position_ += length;
        return text;
    }
    if (tokenCursor_ >= 0) throw Error("a string must start a new line");
    Base::ByteSpan line;
    int lineOffset;
    if (!TryConsumeLine(line, lineOffset)) throw Error("the text ends where a string is expected");
    return ResourceReader::Latin1(line);
}

std::string CharacterCursor::ReadLineStartingWith(const std::string& prefix) {
    if (!isText_) throw Error("only text has lines");
    const auto wanted = Base::Encoding::Latin1().GetBytes(prefix);
    Base::ByteSpan line;
    int lineOffset;
    while (TryConsumeLine(line, lineOffset)) {
        std::size_t trimStart = 0;
        while (trimStart < line.size() && (line[trimStart] == ' ' || line[trimStart] == '\t')) trimStart++;
        const auto trimmed = line.subspan(trimStart);
        if (trimmed.size() < wanted.size()) continue;
        bool match = true;
        for (std::size_t i = 0; i < wanted.size(); i++) {
            if (LowerLatin1(trimmed[i]) != LowerLatin1(wanted[i])) {
                match = false;
                break;
            }
        }
        if (!match) continue;
        tokenCursor_ = -1;
        auto trimEnd = trimmed.size();
        while (trimEnd > 0 && (trimmed[trimEnd - 1] == ' ' || trimmed[trimEnd - 1] == '\t')) trimEnd--;
        Base::Bytes lower(trimmed.begin(), trimmed.begin() + trimEnd);
        for (auto& value : lower) value = LowerLatin1(value);
        return ResourceReader::Latin1(lower);
    }
    throw Error("no line starts with \"" + prefix + "\"");
}

void CharacterCursor::ExpectEnd() {
    const auto span = data_.Span();
    if (!isText_) {
        for (int index = position_; index < Length(); index++)
            if (span[index] != 0)
                throw ResourceFormatException(source_, std::nullopt, index,
                                              std::to_string(Length() - index) + " bytes follow the last section");
        return;
    }
    if (tokenCursor_ >= 0) throw Error("numbers follow the last section");
    Base::ByteSpan line;
    int lineOffset;
    while (TryConsumeLine(line, lineOffset)) {
        std::size_t i = 0;
        while (i < line.size() && (Base::IsWhiteSpace(line[i]) || line[i] == 0x1A || line[i] == 0)) i++;
        if (i < line.size() && !(i + 1 < line.size() && line[i] == '/' && line[i + 1] == '/'))
            throw ResourceFormatException(source_, std::nullopt, lineOffset, "text follows the last section");
    }
}

std::uint8_t CharacterCursor::U8() {
    if (Length() - position_ < 1) throw Error("needs 1 byte, none left");
    return data_.Span()[position_++];
}

bool CharacterCursor::TryConsumeLine(Base::ByteSpan& line, int& lineOffset) {
    if (remainingLines_ <= 0) {
        line = {};
        lineOffset = Offset();
        return false;
    }
    lineOffset = nextLineOffset_;
    const auto span = data_.Span();
    const int rel = IndexOfNewline(span.subspan(nextLineOffset_));
    int contentEnd;
    if (rel < 0) {
        contentEnd = Length();
        nextLineOffset_ = Length();
    } else {
        contentEnd = nextLineOffset_ + rel;
        nextLineOffset_ += rel + 1;
    }
    if (contentEnd > lineOffset && span[contentEnd - 1] == '\r') contentEnd--;
    line = span.subspan(lineOffset, contentEnd - lineOffset);
    lastConsumedLineOffset_ = lineOffset;
    remainingLines_--;
    return true;
}

Base::ByteSpan CharacterCursor::NextTokenSpan() {
    const auto span = data_.Span();
    while (tokenCursor_ < 0) {
        Base::ByteSpan lineSpan;
        int lineOffset;
        if (!TryConsumeLine(lineSpan, lineOffset)) throw Error("the text ends where a number is expected");
        std::size_t p = 0;
        while (p < lineSpan.size() && (lineSpan[p] == ' ' || lineSpan[p] == '\t')) p++;
        if (p == lineSpan.size())
            throw ResourceFormatException(source_, std::nullopt, lineOffset, "a blank line where a number is expected");
        tokenCursor_ = lineOffset + static_cast<int>(p);
        tokenLineEnd_ = lineOffset + static_cast<int>(lineSpan.size());
    }
    const int start = tokenCursor_;
    int end = start;
    while (end < tokenLineEnd_ && span[end] != ' ' && span[end] != '\t') end++;
    int next = end;
    while (next < tokenLineEnd_ && (span[next] == ' ' || span[next] == '\t')) next++;
    tokenCursor_ = next < tokenLineEnd_ ? next : -1;
    return span.subspan(start, end - start);
}

}  // namespace SimsEngine::Formats
