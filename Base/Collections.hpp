#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include "Base/Exceptions.hpp"

// Dictionary<TKey, TValue> and HashSet<T> with .NET's enumeration order: insertion order, except that an item added
// after a removal takes the most recently freed slot. Use these wherever the C# enumerates one.
// Unlike a .NET reference type, copying copies the contents. References into one are invalidated by adding to it.
namespace Base {

template <typename TKey, typename TValue, typename Hash = std::hash<TKey>, typename Equal = std::equal_to<TKey>>
class Dictionary {
public:
    using Pair = std::pair<TKey, TValue>;

    template <typename Entries, typename Value>
    class Iterator {
    public:
        Iterator(Entries* entries, std::size_t index) : entries_(entries), index_(index) { Skip(); }
        Value& operator*() const { return *(*entries_)[index_]; }
        Value* operator->() const { return &**this; }
        Iterator& operator++() {
            index_++;
            Skip();
            return *this;
        }
        bool operator==(const Iterator& other) const { return index_ == other.index_; }

    private:
        void Skip() {
            while (index_ < entries_->size() && !(*entries_)[index_]) index_++;
        }
        Entries* entries_;
        std::size_t index_;
    };

    auto begin() { return Iterator<std::vector<std::optional<Pair>>, Pair>(&entries_, 0); }
    auto end() { return Iterator<std::vector<std::optional<Pair>>, Pair>(&entries_, entries_.size()); }
    auto begin() const { return Iterator<const std::vector<std::optional<Pair>>, const Pair>(&entries_, 0); }
    auto end() const { return Iterator<const std::vector<std::optional<Pair>>, const Pair>(&entries_, entries_.size()); }

    std::size_t Count() const { return entries_.size() - free_.size(); }
    bool ContainsKey(const TKey& key) const { return Find(key) != nullptr; }

    TValue* Find(const TKey& key) {
        if (slots_.empty()) return nullptr;
        const auto slot = slots_[Probe(key)];
        return slot == 0 ? nullptr : &entries_[slot - 1]->second;
    }
    const TValue* Find(const TKey& key) const { return const_cast<Dictionary*>(this)->Find(key); }

    bool TryGetValue(const TKey& key, TValue& value) const {
        const auto* found = Find(key);
        value = found ? *found : TValue{};
        return found != nullptr;
    }
    TValue GetValueOrDefault(const TKey& key, TValue fallback = TValue{}) const {
        const auto* found = Find(key);
        return found ? *found : fallback;
    }
    // The C# indexer getter.
    const TValue& At(const TKey& key) const {
        const auto* found = Find(key);
        if (!found) throw KeyNotFoundException("The given key was not present in the dictionary.");
        return *found;
    }
    // The C# indexer setter.
    void Set(const TKey& key, TValue value) {
        if (auto* found = Find(key))
            *found = std::move(value);
        else
            Insert(key, std::move(value));
    }
    bool TryAdd(const TKey& key, TValue value) {
        if (ContainsKey(key)) return false;
        Insert(key, std::move(value));
        return true;
    }
    void Add(const TKey& key, TValue value) {
        if (!TryAdd(key, std::move(value))) throw ArgumentException("An item with the same key has already been added.");
    }
    bool Remove(const TKey& key) {
        if (slots_.empty()) return false;
        std::size_t hole = Probe(key);
        if (slots_[hole] == 0) return false;
        const std::size_t removed = slots_[hole] - 1;
        // Close the gap: move back each later entry of the run that may not be separated from its home by it.
        const std::size_t mask = slots_.size() - 1;
        for (std::size_t at = (hole + 1) & mask; slots_[at] != 0; at = (at + 1) & mask) {
            const std::size_t home = Home(entries_[slots_[at] - 1]->first);
            if (((at - home) & mask) >= ((at - hole) & mask)) {
                slots_[hole] = slots_[at];
                hole = at;
            }
        }
        slots_[hole] = 0;
        entries_[removed].reset();
        free_.push_back(static_cast<std::uint32_t>(removed));
        return true;
    }
    void Clear() {
        entries_.clear();
        free_.clear();
        slots_.clear();
    }

private:
    // Fibonacci hashing: std::hash of an integer is the integer, which linear probing would cluster on.
    std::size_t Home(const TKey& key) const {
        const auto mixed = static_cast<std::uint64_t>(Hash{}(key)) * 0x9E3779B97F4A7C15ull;
        return static_cast<std::size_t>(mixed >> 32) & (slots_.size() - 1);
    }
    // The slot holding `key`, or the free one where it would go. The table must not be empty.
    std::size_t Probe(const TKey& key) const {
        const std::size_t mask = slots_.size() - 1;
        std::size_t at = Home(key);
        while (slots_[at] != 0 && !Equal{}(entries_[slots_[at] - 1]->first, key)) at = (at + 1) & mask;
        return at;
    }
    void Grow() {
        std::vector<std::uint32_t> old(slots_.empty() ? 8 : slots_.size() * 2);
        old.swap(slots_);
        const std::size_t mask = slots_.size() - 1;
        for (const auto slot : old) {
            if (slot == 0) continue;
            std::size_t at = Home(entries_[slot - 1]->first);
            while (slots_[at] != 0) at = (at + 1) & mask;
            slots_[at] = slot;
        }
    }
    // The key must not be present.
    void Insert(const TKey& key, TValue value) {
        if ((Count() + 1) * 4 > slots_.size() * 3) Grow();
        std::size_t slot = entries_.size();
        if (free_.empty()) {
            entries_.emplace_back(std::in_place, key, std::move(value));
        } else {
            slot = free_.back();
            free_.pop_back();
            entries_[slot].emplace(key, std::move(value));
        }
        slots_[Probe(entries_[slot]->first)] = static_cast<std::uint32_t>(slot + 1);
    }

    std::vector<std::optional<Pair>> entries_;
    std::vector<std::uint32_t> free_;
    // Open addressing with linear probing: an index into entries_ plus one, 0 when free. Keys are not copied.
    std::vector<std::uint32_t> slots_;
};

template <typename T, typename Hash = std::hash<T>, typename Equal = std::equal_to<T>>
class HashSet {
    struct Nothing {};
    using Items = Dictionary<T, Nothing, Hash, Equal>;

public:
    class Iterator {
    public:
        explicit Iterator(decltype(std::declval<const Items&>().begin()) inner) : inner_(inner) {}
        const T& operator*() const { return inner_->first; }
        Iterator& operator++() {
            ++inner_;
            return *this;
        }
        bool operator==(const Iterator& other) const { return inner_ == other.inner_; }

    private:
        decltype(std::declval<const Items&>().begin()) inner_;
    };

    Iterator begin() const { return Iterator(items_.begin()); }
    Iterator end() const { return Iterator(items_.end()); }
    std::size_t Count() const { return items_.Count(); }
    bool Contains(const T& item) const { return items_.ContainsKey(item); }
    bool Add(const T& item) { return items_.TryAdd(item, {}); }
    bool Remove(const T& item) { return items_.Remove(item); }
    void Clear() { items_.Clear(); }

private:
    Items items_;
};

}  // namespace Base
