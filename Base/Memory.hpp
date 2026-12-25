#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "Base/Exceptions.hpp"

namespace Base {

using ByteSpan = std::span<const std::uint8_t>;
using Bytes = std::vector<std::uint8_t>;

// ReadOnlyMemory<byte>: a view that keeps its backing array alive.
class ReadOnlyMemory {
public:
    ReadOnlyMemory() = default;
    ReadOnlyMemory(Bytes bytes) : ReadOnlyMemory(std::make_shared<const Bytes>(std::move(bytes))) {}
    ReadOnlyMemory(std::shared_ptr<const Bytes> owner)
        : owner_(std::move(owner)), length_(owner_ ? owner_->size() : 0) {}

    ByteSpan Span() const { return owner_ ? ByteSpan(owner_->data() + start_, length_) : ByteSpan(); }
    operator ByteSpan() const { return Span(); }
    std::size_t Length() const { return length_; }
    bool IsEmpty() const { return length_ == 0; }
    Bytes ToArray() const {
        const auto span = Span();
        return Bytes(span.begin(), span.end());
    }
    const std::shared_ptr<const Bytes>& Owner() const { return owner_; }
    std::size_t Start() const { return start_; }
    ReadOnlyMemory(std::shared_ptr<const Bytes> owner, std::size_t start, std::size_t length)
        : owner_(std::move(owner)), start_(start), length_(length) {}

    ReadOnlyMemory Slice(std::size_t start, std::size_t length) const {
        if (start > length_ || length > length_ - start) throw ArgumentOutOfRangeException("slice is outside the memory");
        ReadOnlyMemory result = *this;
        result.start_ += start;
        result.length_ = length;
        return result;
    }

    // ReadOnlyMemory<T>.Equals compares the backing array, start and length, not the contents.
    friend bool operator==(const ReadOnlyMemory& a, const ReadOnlyMemory& b) {
        return a.owner_ == b.owner_ && a.start_ == b.start_ && a.length_ == b.length_;
    }

private:
    std::shared_ptr<const Bytes> owner_;
    std::size_t start_ = 0;
    std::size_t length_ = 0;
};

}  // namespace Base
