#pragma once

// The ConcurrentDictionary caches of the scene exporter. They only memoise pure reads, so entries may be dropped
// at any time (TrimIfNeeded removes arbitrary ones like the C#). Keys that name an IffFile use its address; the
// files are owned by the registries for the whole session.
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <tuple>
#include <unordered_map>

namespace SimsSimulation {

struct TupleHash {
    template <class... Ts>
    std::size_t operator()(const std::tuple<Ts...>& key) const {
        std::size_t seed = 0x9e3779b97f4a7c15ULL;
        std::apply([&](const auto&... items) { ((seed ^= std::hash<std::decay_t<decltype(items)>>()(items) + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2)), ...); },
                   key);
        return seed;
    }
};

template <class Key, class Value, class Hash = TupleHash>
class ConcurrentCache {
public:
    using ValuePtr = std::shared_ptr<const Value>;

    std::size_t Count() const {
        std::lock_guard guard(lock_);
        return map_.size();
    }
    // Empties the cache unless it is in use, without waiting or allocating (for when memory has run out).
    void TryClear() {
        std::unique_lock guard(lock_, std::try_to_lock);
        if (guard) map_.clear();
    }
    void TrimIfNeeded(int maxEntries) {
        std::lock_guard guard(lock_);
        const int count = static_cast<int>(map_.size());
        if (count <= maxEntries) return;
        const int toRemove = std::max(1, count - (maxEntries * 3 / 4));
        int removed = 0;
        for (auto it = map_.begin(); it != map_.end();) {
            it = map_.erase(it);
            if (++removed >= toRemove) break;
        }
    }
    // Drops arbitrary entries, when the values together weigh more than the budget, until they fit three quarters of it.
    template <class SizeOf>
    void TrimToBytes(std::size_t budget, SizeOf&& sizeOf) {
        std::lock_guard guard(lock_);
        std::size_t total = 0;
        for (const auto& [key, value] : map_) total += sizeOf(*value);
        if (total <= budget) return;
        for (auto it = map_.begin(); it != map_.end() && total > budget / 4 * 3;) {
            total -= sizeOf(*it->second);
            it = map_.erase(it);
        }
    }
    template <class Factory>
    ValuePtr GetOrAdd(const Key& key, Factory&& factory) {
        {
            std::lock_guard guard(lock_);
            if (auto it = map_.find(key); it != map_.end()) return it->second;
        }
        ValuePtr created = std::make_shared<const Value>(factory());
        std::lock_guard guard(lock_);
        return map_.emplace(key, std::move(created)).first->second;
    }

private:
    mutable std::mutex lock_;
    std::unordered_map<Key, ValuePtr, Hash> map_;
};

}  // namespace SimsSimulation
