#pragma once

// A list kept in blocks of about 8 KB, for long lists of large records such as a lot's sprites. As one array they ask
// for over 100 KB in one piece, which a fragmented 32 MB heap may not have; std::deque's 512-byte pieces hold one or
// two of them each. clear() and resize() keep the blocks, so a list that is moved on and refilled allocates nothing.

#include <algorithm>
#include <bit>
#include <compare>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace Base {

template <class T>
class ChunkedVector {
    template <bool Const>
    class Iterator {
    public:
        using iterator_category = std::random_access_iterator_tag;
        using value_type = T;
        using difference_type = std::ptrdiff_t;
        using pointer = std::conditional_t<Const, const T*, T*>;
        using reference = std::conditional_t<Const, const T&, T&>;
        using Owner = std::conditional_t<Const, const ChunkedVector, ChunkedVector>;

        Iterator() = default;
        Iterator(Owner* owner, std::size_t index) : owner_(owner), index_(index) {}
        operator Iterator<true>() const { return {owner_, index_}; }

        reference operator*() const { return (*owner_)[index_]; }
        pointer operator->() const { return &(*owner_)[index_]; }
        reference operator[](difference_type n) const { return *(*this + n); }
        Iterator& operator+=(difference_type n) {
            index_ += static_cast<std::size_t>(n);
            return *this;
        }
        Iterator& operator-=(difference_type n) { return *this += -n; }
        Iterator& operator++() { return *this += 1; }
        Iterator& operator--() { return *this += -1; }
        Iterator operator++(int) {
            auto old = *this;
            ++*this;
            return old;
        }
        Iterator operator--(int) {
            auto old = *this;
            --*this;
            return old;
        }
        friend Iterator operator+(Iterator it, difference_type n) { return it += n; }
        friend Iterator operator+(difference_type n, Iterator it) { return it += n; }
        friend Iterator operator-(Iterator it, difference_type n) { return it -= n; }
        friend difference_type operator-(const Iterator& a, const Iterator& b) {
            return static_cast<difference_type>(a.index_) - static_cast<difference_type>(b.index_);
        }
        friend bool operator==(const Iterator& a, const Iterator& b) { return a.index_ == b.index_; }
        friend auto operator<=>(const Iterator& a, const Iterator& b) { return a.index_ <=> b.index_; }

    private:
        Owner* owner_ = nullptr;
        std::size_t index_ = 0;
    };

public:
    using value_type = T;
    using size_type = std::size_t;
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    static constexpr std::size_t BlockBytes = 8192;
    static constexpr std::size_t PerBlock() { return std::bit_floor(std::max<std::size_t>(BlockBytes / sizeof(T), 1)); }

    ChunkedVector() = default;
    ChunkedVector(std::initializer_list<T> items) { assign(items.begin(), items.end()); }
    ChunkedVector(const std::vector<T>& items) { assign(items.begin(), items.end()); }
    ChunkedVector(const ChunkedVector& other) { assign(other.begin(), other.end()); }
    ChunkedVector(ChunkedVector&& other) noexcept
        : blocks_(std::move(other.blocks_)), size_(std::exchange(other.size_, 0)) {
        other.blocks_.clear();
    }
    // Copies into the blocks already held.
    ChunkedVector& operator=(const ChunkedVector& other) {
        if (this != &other) assign(other.begin(), other.end());
        return *this;
    }
    ChunkedVector& operator=(ChunkedVector&& other) noexcept {
        if (this != &other) {
            Release();
            blocks_ = std::move(other.blocks_);
            other.blocks_.clear();
            size_ = std::exchange(other.size_, 0);
        }
        return *this;
    }
    ~ChunkedVector() { Release(); }

    std::size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    std::size_t capacity() const { return blocks_.size() * PerBlock(); }
    T& operator[](std::size_t i) { return blocks_[i / PerBlock()][i % PerBlock()]; }
    const T& operator[](std::size_t i) const { return blocks_[i / PerBlock()][i % PerBlock()]; }
    T& front() { return (*this)[0]; }
    const T& front() const { return (*this)[0]; }
    T& back() { return (*this)[size_ - 1]; }
    const T& back() const { return (*this)[size_ - 1]; }
    iterator begin() { return {this, 0}; }
    iterator end() { return {this, size_}; }
    const_iterator begin() const { return {this, 0}; }
    const_iterator end() const { return {this, size_}; }

    void reserve(std::size_t n) {
        while (capacity() < n) {
            blocks_.push_back(nullptr);
            try {
                blocks_.back() = std::allocator<T>().allocate(PerBlock());
            } catch (...) {
                blocks_.pop_back();
                throw;
            }
        }
    }
    template <class... Args>
    T& emplace_back(Args&&... args) {
        reserve(size_ + 1);  // no element moves, so an argument may be one of this list's
        T* at = std::construct_at(&(*this)[size_], std::forward<Args>(args)...);
        size_++;
        return *at;
    }
    void push_back(const T& value) { emplace_back(value); }
    void push_back(T&& value) { emplace_back(std::move(value)); }
    void pop_back() {
        size_--;
        std::destroy_at(&(*this)[size_]);
    }
    void clear() {
        while (size_) pop_back();
    }
    void resize(std::size_t n) {
        while (size_ > n) pop_back();
        while (size_ < n) emplace_back();
    }
    template <class It>
    void assign(It first, It last) {
        clear();
        for (; first != last; ++first) emplace_back(*first);
    }
    // The items must not be this list's own.
    template <class It>
    iterator insert(const_iterator at, It first, It last) {
        const std::ptrdiff_t offset = at - std::as_const(*this).begin();
        const std::size_t old = size_;
        for (; first != last; ++first) emplace_back(*first);
        std::rotate(begin() + offset, begin() + static_cast<std::ptrdiff_t>(old), end());
        return begin() + offset;
    }
    iterator erase(const_iterator first, const_iterator last) {
        const std::ptrdiff_t from = first - std::as_const(*this).begin(), count = last - first;
        std::move(begin() + from + count, end(), begin() + from);
        for (std::ptrdiff_t i = 0; i < count; i++) pop_back();
        return begin() + from;
    }

private:
    void Release() {
        clear();
        for (T* block : blocks_) std::allocator<T>().deallocate(block, PerBlock());
        blocks_.clear();
    }

    std::vector<T*> blocks_;
    std::size_t size_ = 0;
};

// std::stable_partition without its temporary buffer, which is as large as the range.
template <class It, class Predicate>
It StablePartitionInPlace(It first, It last, Predicate predicate) {
    while (first != last && predicate(*first)) ++first;
    const auto count = last - first;
    if (count <= 1) return first;
    const It middle = first + count / 2;
    const It left = StablePartitionInPlace(first, middle, predicate);
    const It right = StablePartitionInPlace(middle, last, predicate);
    return std::rotate(left, middle, right);
}

}  // namespace Base
