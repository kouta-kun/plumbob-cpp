#include "Base/StringPool.hpp"

#include <mutex>
#include <unordered_set>

namespace Base {

namespace {

struct Hash {
    using is_transparent = void;
    std::size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
    std::size_t operator()(const std::string& text) const { return std::hash<std::string_view>{}(text); }
};
struct Equal {
    using is_transparent = void;
    bool operator()(std::string_view a, std::string_view b) const { return a == b; }
};

struct Pool {
    std::mutex Lock;
    // Nodes do not move, so the pointers stay valid as the set grows.
    std::unordered_set<std::string, Hash, Equal> Strings;
    std::size_t Bytes = 0;
};

Pool& Shared() {
    static Pool* pool = new Pool;  // never destroyed: pooled strings outlive static destruction
    return *pool;
}

}  // namespace

const std::string* StringPool::Intern(std::string_view text) {
    auto& pool = Shared();
    const std::lock_guard lock(pool.Lock);
    if (const auto found = pool.Strings.find(text); found != pool.Strings.end()) return &*found;
    pool.Bytes += text.size();
    return &*pool.Strings.emplace(text).first;
}

std::size_t StringPool::Count() {
    auto& pool = Shared();
    const std::lock_guard lock(pool.Lock);
    return pool.Strings.size();
}

std::size_t StringPool::Bytes() {
    auto& pool = Shared();
    const std::lock_guard lock(pool.Lock);
    return pool.Bytes;
}

}  // namespace Base
