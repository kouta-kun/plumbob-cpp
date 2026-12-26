#pragma once

// The files made when the disc is made (the object and animation indexes; no C# counterpart): little-endian numbers
// and length-prefixed strings. The reader goes through the file with a small buffer, so what is read is built where it
// stays instead of being loaded whole first.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"

namespace Base {

class IndexWriter {
public:
    Bytes Out;

    void U8(std::uint8_t value) { Out.push_back(value); }
    void U16(std::uint16_t value) { Number(value, 2); }
    void U32(std::uint32_t value) { Number(value, 4); }
    void U64(std::uint64_t value) { Number(value, 8); }
    void F32(float value) {
        std::uint32_t bits;
        std::memcpy(&bits, &value, 4);
        U32(bits);
    }
    void Raw(ByteSpan bytes) { Out.insert(Out.end(), bytes.begin(), bytes.end()); }
    void Text(std::string_view text) {
        U32(static_cast<std::uint32_t>(text.size()));
        Out.insert(Out.end(), text.begin(), text.end());
    }

private:
    void Number(std::uint64_t value, int size) {
        for (int i = 0; i < size; i++) Out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    }
};

// Every read past the end throws EndOfStreamException, and a count or length that cannot fit InvalidDataException.
class IndexReader {
public:
    // Reads ahead `buffer` bytes; use a small one for single records.
    explicit IndexReader(const FileHandle& file, std::int64_t at = 0, std::size_t buffer = 32 * 1024)
        : file_(file), length_(file.Length()), next_(at), buffer_(buffer) {}

    std::int64_t Position() const { return next_ - static_cast<std::int64_t>(end_ - start_); }
    std::int64_t Length() const { return length_; }
    std::uint8_t U8() { return static_cast<std::uint8_t>(Number(1)); }
    std::uint16_t U16() { return static_cast<std::uint16_t>(Number(2)); }
    std::uint32_t U32() { return static_cast<std::uint32_t>(Number(4)); }
    std::uint64_t U64() { return Number(8); }
    float F32() {
        const std::uint32_t bits = U32();
        float value;
        std::memcpy(&value, &bits, 4);
        return value;
    }
    // A count of things that take at least `each` bytes of the file.
    std::uint32_t Count(std::size_t each = 1) {
        const auto count = U32();
        if (count > static_cast<std::uint64_t>(length_ - Position()) / each) throw InvalidDataException("index count");
        return count;
    }
    std::string Text() {
        std::string text(Count(), '\0');
        Raw({reinterpret_cast<std::uint8_t*>(text.data()), text.size()});
        return text;
    }
    void Raw(std::span<std::uint8_t> destination) {
        std::size_t done = 0;
        while (done < destination.size()) {
            if (start_ == end_) Fill();
            const auto part = std::min(destination.size() - done, end_ - start_);
            std::memcpy(destination.data() + done, buffer_.data() + start_, part);
            start_ += part;
            done += part;
        }
    }

private:
    std::uint64_t Number(int size) {
        std::uint8_t bytes[8];
        Raw({bytes, static_cast<std::size_t>(size)});
        std::uint64_t value = 0;
        for (int i = 0; i < size; i++) value |= std::uint64_t{bytes[i]} << (8 * i);
        return value;
    }
    void Fill() {
        const auto part = static_cast<std::size_t>(std::min<std::int64_t>(length_ - next_, static_cast<std::int64_t>(buffer_.size())));
        if (part == 0) throw EndOfStreamException("index ends early");
        file_.ReadExact(next_, {buffer_.data(), part}, "Unexpected end of index at offset ");
        next_ += static_cast<std::int64_t>(part);
        start_ = 0;
        end_ = part;
    }

    const FileHandle& file_;
    std::int64_t length_, next_;
    Bytes buffer_;
    std::size_t start_ = 0, end_ = 0;
};

}  // namespace Base
