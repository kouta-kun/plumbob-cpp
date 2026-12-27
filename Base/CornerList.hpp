#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <initializer_list>
#include <iterator>
#include <stdexcept>

namespace Base {

// The corners of a grid of tiles, six to a tile and row by row (two triangles: top, right, bottom, bottom, left, top).
// Calls found(earlier) for the earlier corners that may be the same point as this one, until it returns true.
template <class Found>
bool EarlierTileCorners(std::size_t corner, std::size_t rowTiles, Found&& found) {
    const std::size_t tile = corner / 6, start = tile * 6, own = corner % 6;
    for (std::size_t i = start; i < corner; i++)
        if (found(i)) return true;
    // The corner of an earlier tile: `back` tiles before this one.
    const auto at = [&](std::size_t back, std::size_t other) {
        return back != 0 && tile >= back && found((tile - back) * 6 + other);
    };
    const std::size_t above = rowTiles > 1 ? rowTiles : 0;
    switch (own) {
        case 0:
        case 5: return at(1, 1) || (above && (at(above, 4) || at(above + 1, 2)));
        case 1: return above && (at(above, 2) || at(above - 1, 4));
        case 4: return at(1, 2);
        default: return false;
    }
}

// Corners as above, each distinct one kept once. Reads as the list of all corners; a change to Points() changes every
// corner that shares the point. Both arrays are in pieces: no large allocation.
template <class T>
class CornerList {
public:
    using value_type = T;

    CornerList() = default;
    // `rowTiles` is where the tiles above are looked for; without it only a tile's own and its neighbour's are shared.
    explicit CornerList(int rowTiles) : rowTiles_(rowTiles > 0 ? static_cast<std::size_t>(rowTiles) : 0) {}

    // `corners` separate points, to be written through Points().
    static CornerList Separate(std::size_t corners) {
        CornerList list;
        for (std::size_t i = 0; i < corners; i++) list.Unshared();
        return list;
    }

    std::size_t size() const { return indices_.size(); }
    bool empty() const { return indices_.empty(); }
    const T& operator[](std::size_t corner) const { return points_[indices_[corner]]; }
    std::deque<T>& Points() { return points_; }
    const std::deque<T>& Points() const { return points_; }

    void clear() {
        points_.clear();
        indices_.clear();
    }

    void push_back(const T& value) {
        const std::size_t corner = indices_.size();
        const bool shared = EarlierTileCorners(corner, rowTiles_, [&](std::size_t earlier) {
            const std::uint16_t index = indices_[earlier];
            if (!(points_[index] == value)) return false;
            indices_.push_back(index);
            return true;
        });
        if (!shared) Unshared() = value;
    }
    void Append(std::initializer_list<T> values) {
        for (const T& value : values) push_back(value);
    }
    // A new corner with a point of its own.
    T& Unshared() {
        if (points_.size() > 0xFFFF) throw std::length_error("Too many distinct grid points");
        indices_.push_back(static_cast<std::uint16_t>(points_.size()));
        return points_.emplace_back();
    }

    class const_iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = T;
        using difference_type = std::ptrdiff_t;
        using pointer = const T*;
        using reference = const T&;

        const_iterator() = default;
        const_iterator(const CornerList* list, std::size_t at) : list_(list), at_(at) {}
        const T& operator*() const { return (*list_)[at_]; }
        const T* operator->() const { return &(*list_)[at_]; }
        const_iterator& operator++() {
            at_++;
            return *this;
        }
        const_iterator operator++(int) {
            const auto before = *this;
            at_++;
            return before;
        }
        bool operator==(const const_iterator& other) const { return at_ == other.at_; }

    private:
        const CornerList* list_ = nullptr;
        std::size_t at_ = 0;
    };
    const_iterator begin() const { return {this, 0}; }
    const_iterator end() const { return {this, size()}; }

private:
    std::deque<T> points_;
    std::deque<std::uint16_t> indices_;
    std::size_t rowTiles_ = 0;
};

}  // namespace Base
