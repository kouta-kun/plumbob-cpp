// Large blocks, apart: between the game's thousands of small blocks the heap's free memory ends up in pieces of a few
// tens of KB, so that a file or a decoded frame of 100 KB finds no room with megabytes free. Large requests made while
// the game is played are served from a static region that nothing small ever enters. ps2/pool_malloc.cpp routes them.
//
// The class itself knows nothing of the PS2 and is not thread safe.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ps2 {

template <std::size_t Bytes, std::size_t MaxBlocks>
class BigRegion {
public:
    static constexpr std::size_t Alignment = 64;

    // Null when no gap is large enough or MaxBlocks are out. The smallest gap that fits.
    void* Take(std::size_t size) {
        if (size == 0 || size > Bytes || count_ == MaxBlocks) return nullptr;
        size = (size + Alignment - 1) / Alignment * Alignment;
        std::size_t best = Bytes + 1, at = 0, offset = 0, end = 0;
        for (std::size_t i = 0; i <= count_; i++) {
            const std::size_t gap = (i < count_ ? blocks_[i].Offset : Bytes) - end;
            if (gap >= size && gap < best) best = gap, at = i, offset = end;
            if (i < count_) end = blocks_[i].Offset + blocks_[i].Size;
        }
        if (best > Bytes) return nullptr;
        std::memmove(blocks_ + at + 1, blocks_ + at, (count_ - at) * sizeof(Block));
        blocks_[at] = {static_cast<std::uint32_t>(offset), static_cast<std::uint32_t>(size)};
        count_++;
        used_ += size;
        return region_ + offset;
    }

    // The largest size Take would serve.
    std::size_t Largest() const {
        if (count_ == MaxBlocks) return 0;
        std::size_t most = 0, end = 0;
        for (std::size_t i = 0; i <= count_; i++) {
            const std::size_t gap = (i < count_ ? blocks_[i].Offset : Bytes) - end;
            if (gap > most) most = gap;
            if (i < count_) end = blocks_[i].Offset + blocks_[i].Size;
        }
        return most;
    }

    bool Owns(const void* pointer) const {
        const auto* at = static_cast<const std::uint8_t*>(pointer);
        return at >= region_ && at < region_ + Bytes;
    }

    std::size_t SizeOf(const void* pointer) const { return blocks_[Find(pointer)].Size; }

    void Give(void* pointer) {
        const std::size_t at = Find(pointer);
        used_ -= blocks_[at].Size;
        count_--;
        std::memmove(blocks_ + at, blocks_ + at + 1, (count_ - at) * sizeof(Block));
    }

    std::size_t Used() const { return used_; }

private:
    struct Block {
        std::uint32_t Offset, Size;
    };

    // Of a block that is out: they are in the order of their offsets.
    std::size_t Find(const void* pointer) const {
        const auto offset = static_cast<std::size_t>(static_cast<const std::uint8_t*>(pointer) - region_);
        std::size_t low = 0, high = count_;
        while (high - low > 1) {
            const std::size_t middle = (low + high) / 2;
            if (blocks_[middle].Offset <= offset) low = middle;
            else high = middle;
        }
        return low;
    }

    alignas(Alignment) std::uint8_t region_[Bytes];
    Block blocks_[MaxBlocks];
    std::size_t count_, used_;
};

}  // namespace ps2
