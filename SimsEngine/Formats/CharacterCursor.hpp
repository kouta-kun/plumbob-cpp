#pragma once

#include <cstdint>
#include <string>

#include "Base/Memory.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"

namespace SimsEngine::Formats {

class CharacterCursor {
public:
    static CharacterCursor Binary(const Base::ReadOnlyMemory& data, const std::string& source, int start = 0);
    static CharacterCursor Text(const Base::ReadOnlyMemory& data, const std::string& source, int start = 0);

    bool IsText() const { return isText_; }
    int Remaining() const;
    int Offset() const;
    ResourceFormatException Error(const std::string& problem) const;
    int Count(int minimumBytes);
    std::int32_t Int32();
    float Float32();
    std::string Text();
    std::string ReadLineStartingWith(const std::string& prefix);
    void ExpectEnd();

private:
    CharacterCursor(const Base::ReadOnlyMemory& data, const std::string& source, bool isText, int initialLineCount,
                    int start);
    std::uint8_t U8();
    int Length() const { return static_cast<int>(data_.Length()); }
    bool TryConsumeLine(Base::ByteSpan& line, int& lineOffset);
    Base::ByteSpan NextTokenSpan();

    Base::ReadOnlyMemory data_;
    std::string source_;
    bool isText_;
    int initialLineCount_;
    int nextLineOffset_;
    int remainingLines_;
    int lastConsumedLineOffset_ = 0;
    int tokenCursor_ = -1;
    int tokenLineEnd_ = 0;
    int position_;
};

}  // namespace SimsEngine::Formats
