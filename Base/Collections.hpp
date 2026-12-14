#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <unordered_map>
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

    std::size_t Count() const { return index_.size(); }
    bool ContainsKey(const TKey& key) const { return index_.contains(key); }

    TValue* Find(const TKey& key) {
        const auto found = index_.find(key);
        return found == index_.end() ? nullptr : &entries_[found->second]->second;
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
        const auto found = index_.find(key);
        if (found == index_.end()) return false;
        entries_[found->second].reset();
        free_.push_back(found->second);
        index_.erase(found);
        return true;
    }
    void Clear() {
        entries_.clear();
        free_.clear();
        index_.clear();
    }

private:
    void Insert(const TKey& key, TValue value) {
        std::size_t slot = entries_.size();
        if (free_.empty()) {
            entries_.emplace_back(std::in_place, key, std::move(value));
        } else {
            slot = free_.back();
            free_.pop_back();
            entries_[slot].emplace(key, std::move(value));
        }
        index_.emplace(key, slot);
    }

    std::vector<std::optional<Pair>> entries_;
    std::vector<std::size_t> free_;
    std::unordered_map<TKey, std::size_t, Hash, Equal> index_;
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
