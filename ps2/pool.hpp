// Small blocks, packed: newlib's malloc gives every block a 4-byte header and a multiple of 16 bytes, and the game
// holds tens of thousands of blocks of a few words, many for as long as it runs, between which larger ones cannot fit.
// Requests of up to Largest bytes are served from pages of one size each instead, with no header. The memory is one
// static region, so it is never in the way of the rest of the heap. ps2/pool_malloc.cpp routes malloc and friends here.
//
// The class itself knows nothing of the PS2 and is not thread safe.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ps2 {

template <std::size_t Pages>
class SmallPool {
public:
    static constexpr std::size_t PageSize = 2048;
    // A size that is a multiple of 16 is aligned to 16, another to 8: no type of that size needs more.
    static constexpr std::size_t Sizes[] = {8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128};
    static constexpr std::size_t Classes = sizeof Sizes / sizeof Sizes[0];
    static constexpr std::size_t Largest = Sizes[Classes - 1];

    // Null when the request is too large or no page is left.
    void* Take(std::size_t size) {
        if (size > Largest) return nullptr;
        const std::size_t cls = ClassOf(size);
        std::size_t page = partial_[cls];
        if (page == 0) {
            if (freePages_ != 0) {
                page = freePages_;
                freePages_ = pages_[page - 1].Next;
            } else if (opened_ < Pages) {
                page = ++opened_;
            } else {
                return nullptr;
            }
            pages_[page - 1] = Page{0, 0, 0, 0, 0, static_cast<std::uint8_t>(cls)};
            Link(page);
        }
        Page& p = pages_[page - 1];
        std::uint8_t* const start = region_ + (page - 1) * PageSize;
        std::uint8_t* block;
        if (p.Free != 0) {
            block = start + p.Free - 1;
            std::memcpy(&p.Free, block, sizeof p.Free);
        } else {
            block = start + p.Carved++ * Sizes[cls];
        }
        if (++p.Used == PageSize / Sizes[cls]) Unlink(page);  // full
        used_ += Sizes[cls];
        return block;
    }

    bool Owns(const void* pointer) const {
        const auto* at = static_cast<const std::uint8_t*>(pointer);
        return at >= region_ && at < region_ + sizeof region_;
    }

    // The bytes a block of this pool holds.
    std::size_t SizeOf(const void* pointer) const { return Sizes[pages_[PageOf(pointer) - 1].Class]; }

    void Give(void* pointer) {
        const std::size_t page = PageOf(pointer);
        Page& p = pages_[page - 1];
        const std::size_t size = Sizes[p.Class];
        if (p.Used == PageSize / size) Link(page);
        used_ -= size;
        if (--p.Used == 0) {  // the page can serve any size again
            Unlink(page);
            p.Next = freePages_;
            freePages_ = static_cast<std::uint16_t>(page);
            return;
        }
        std::memcpy(pointer, &p.Free, sizeof p.Free);
        p.Free = static_cast<std::uint16_t>(static_cast<std::uint8_t*>(pointer) - (region_ + (page - 1) * PageSize) + 1);
    }

    std::size_t Used() const { return used_; }          // in blocks that are out
    std::size_t Opened() const { return opened_ * PageSize; }  // the pages ever needed at once

private:
    static_assert(Pages < 0xFFFF);
    struct Page {
        std::uint16_t Used, Carved;  // blocks out; blocks ever cut from the page
        std::uint16_t Free;          // offset of the first freed block, plus 1
        std::uint16_t Next, Prev;    // page numbers plus 1: of a size's pages with room, or of the free pages
        std::uint8_t Class;
    };

    static std::size_t ClassOf(std::size_t size) {
        if (size <= 64) return size <= 8 ? 0 : (size - 1) / 8;
        return 8 + (size - 65) / 16;
    }
    std::size_t PageOf(const void* pointer) const {
        return static_cast<std::size_t>(static_cast<const std::uint8_t*>(pointer) - region_) / PageSize + 1;
    }
    void Link(std::size_t page) {
        Page& p = pages_[page - 1];
        p.Prev = 0;
        p.Next = partial_[p.Class];
        if (p.Next != 0) pages_[p.Next - 1].Prev = static_cast<std::uint16_t>(page);
        partial_[p.Class] = static_cast<std::uint16_t>(page);
    }
    void Unlink(std::size_t page) {
        Page& p = pages_[page - 1];
        if (p.Prev != 0) pages_[p.Prev - 1].Next = p.Next;
        else partial_[p.Class] = p.Next;
        if (p.Next != 0) pages_[p.Next - 1].Prev = p.Prev;
    }

    alignas(64) std::uint8_t region_[Pages * PageSize];
    Page pages_[Pages];
    std::uint16_t partial_[Classes];
    std::uint16_t freePages_;
    std::size_t opened_, used_;
};

}  // namespace ps2
