// InMemorySessionAssets.cs
#include "SimsSimulation/InMemorySessionAssets.hpp"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>

#include "Base/Exceptions.hpp"
#include "Base/Text.hpp"

namespace SimsSimulation {

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32
constexpr bool CaseInsensitive = true;
constexpr char Separator = '\\';
#else
constexpr bool CaseInsensitive = false;
constexpr char Separator = '/';
#endif

bool IsSeparator(char c) { return c == '/' || c == Separator; }

bool Equal(std::string_view a, std::string_view b) {
    return CaseInsensitive ? Base::EqualsOrdinalIgnoreCase(a, b) : a == b;
}
bool StartsWith(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() && Equal(text.substr(0, prefix.size()), prefix);
}
bool EndsWith(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() && Equal(text.substr(text.size() - suffix.size()), suffix);
}
bool IsBlank(const std::string& text) {
    return std::ranges::all_of(text, [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); });
}
std::string TrimEnd(std::string text) {
    while (!text.empty() && IsSeparator(text.back())) text.pop_back();
    return text;
}

struct KeyHash {
    std::size_t operator()(const std::string& s) const {
        return CaseInsensitive ? Base::HashOrdinalIgnoreCase(s) : std::hash<std::string>()(s);
    }
};
struct KeyEqual {
    bool operator()(const std::string& a, const std::string& b) const { return Equal(a, b); }
};

struct Entry {
    std::mutex Lock;
    std::shared_ptr<const InMemorySessionAssets::Bytes> BytesValue;
    std::function<InMemorySessionAssets::Bytes()> Factory;
    std::shared_ptr<const void> Payload;
    std::type_index PayloadType{typeid(void)};

    int ByteCount() {
        std::lock_guard guard(Lock);
        return BytesValue ? static_cast<int>(BytesValue->size()) : 0;
    }
    InMemorySessionAssets::BytesPtr GetBytes() {
        std::lock_guard guard(Lock);
        if (BytesValue) return BytesValue;
        if (!Factory) return std::make_shared<const InMemorySessionAssets::Bytes>();
        BytesValue = std::make_shared<const InMemorySessionAssets::Bytes>(Factory());
        Factory = nullptr;
        return BytesValue;
    }
};

std::mutex TableLock;  // guards the roots, the files and the directory cache
std::vector<std::string> EnabledRoots;
std::unordered_map<std::string, std::shared_ptr<Entry>, KeyHash, KeyEqual> Files;
std::unordered_map<std::string, std::string, KeyHash, KeyEqual> CanonicalDirectories;

std::string FullPath(const std::string& path) {
#ifdef _EE
    if (path.find(':') != std::string::npos) return fs::path(path).lexically_normal().string();  // Base::GetFullPath
#endif
    std::error_code ec;
    auto absolute = fs::absolute(path, ec);
    return absolute.lexically_normal().string();
}

// Resolves symbolic links of the part that exists and keeps the rest as written.
std::string Resolve(const std::string& full) {
#ifdef _EE
    if (full.find(':') != std::string::npos) return TrimEnd(full);  // a device path: no links to resolve
#endif
    std::error_code ec;
    auto resolved = fs::weakly_canonical(fs::path(full), ec);
    if (ec) return full;
    return TrimEnd(resolved.string());
}

std::string NormalizeDirectoryPrefixLocked(const std::string& path);

std::string CanonicalizeLocked(const std::string& path) {
    std::string full = TrimEnd(FullPath(path));
    if (full.empty()) return std::string(1, Separator);
    const fs::path p(full);
    const std::string parent = p.parent_path().string();
    const std::string leaf = p.filename().string();
    if (!parent.empty() && !leaf.empty()) {
        const std::string parentKey = TrimEnd(parent);
        auto it = CanonicalDirectories.find(parentKey);
        if (it == CanonicalDirectories.end()) {
            std::string resolved = Resolve(parentKey);
            if (CanonicalDirectories.size() > 4096) CanonicalDirectories.clear();
            it = CanonicalDirectories.emplace(parentKey, resolved).first;
        }
        std::string combined = (fs::path(it->second) / leaf).string();
        std::error_code ec;
        if (!fs::exists(combined, ec)) return combined;
        // an existing leaf that is a link resolves to its final target
        if (fs::is_symlink(combined, ec)) {
            auto target = fs::canonical(combined, ec);
            if (!ec) return TrimEnd(target.string());
        }
        return combined;
    }
    return Resolve(full);
}

std::string NormalizeDirectoryPrefixLocked(const std::string& path) { return TrimEnd(CanonicalizeLocked(path)) + Separator; }

bool IsUnderRoot(const std::string& candidate, const std::string& normalizedPrefix) {
    const std::string trimmed = TrimEnd(normalizedPrefix);
    return StartsWith(candidate, normalizedPrefix) || Equal(candidate, trimmed);
}

bool HasSeparatorAfter(const std::string& key, std::size_t start) {
    for (std::size_t i = start; i < key.size(); i++)
        if (IsSeparator(key[i])) return true;
    return false;
}

std::string FileNameOf(const std::string& key) {
    const auto at = key.find_last_of("/\\");
    return at == std::string::npos ? key : key.substr(at + 1);
}

}  // namespace

std::string InMemorySessionAssets::Canonicalize(const std::string& path) {
    std::lock_guard guard(TableLock);
    return CanonicalizeLocked(path);
}

void InMemorySessionAssets::EnableRoot(const std::string& rootDirectory) {
    if (rootDirectory.empty()) throw Base::ArgumentException("rootDirectory");
    std::lock_guard guard(TableLock);
    CanonicalDirectories.clear();
    const std::string normalized = NormalizeDirectoryPrefixLocked(rootDirectory);
    const bool present = std::ranges::any_of(EnabledRoots, [&](const std::string& r) { return Equal(r, normalized); });
    if (!present) EnabledRoots.push_back(normalized);
}

void InMemorySessionAssets::DisableAndClearRoot(const std::string& rootDirectory) {
    if (IsBlank(rootDirectory)) return;
    std::lock_guard guard(TableLock);
    const std::string normalized = NormalizeDirectoryPrefixLocked(rootDirectory);
    std::erase_if(EnabledRoots, [&](const std::string& r) { return Equal(r, normalized); });
    CanonicalDirectories.clear();
    std::erase_if(Files, [&](const auto& item) { return IsUnderRoot(item.first, normalized); });
}

bool InMemorySessionAssets::IsInMemoryPath(const std::string& path) {
    if (IsBlank(path)) return false;
    std::lock_guard guard(TableLock);
    const std::string full = CanonicalizeLocked(path);
    return std::ranges::any_of(EnabledRoots, [&](const std::string& root) { return IsUnderRoot(full, root); });
}

void InMemorySessionAssets::StoreFile(const std::string& path, Bytes bytes) {
    StoreFile(path, std::make_shared<const Bytes>(std::move(bytes)));
}

void InMemorySessionAssets::StoreFile(const std::string& path, BytesPtr bytes) {
    if (path.empty()) throw Base::ArgumentException("path");
    if (!bytes) throw Base::ArgumentNullException("bytes");
    auto entry = std::make_shared<Entry>();
    entry->BytesValue = std::move(bytes);
    std::lock_guard guard(TableLock);
    Files[CanonicalizeLocked(path)] = std::move(entry);
}

void InMemorySessionAssets::StoreSceneRaw(const std::string& path, std::shared_ptr<const void> payload, std::type_index type,
                                          std::function<Bytes()> factory) {
    if (path.empty()) throw Base::ArgumentException("path");
    if (!factory) throw Base::ArgumentNullException("utf8JsonFactory");
    auto entry = std::make_shared<Entry>();
    entry->Payload = std::move(payload);
    entry->PayloadType = type;
    entry->Factory = std::move(factory);
    std::lock_guard guard(TableLock);
    Files[CanonicalizeLocked(path)] = std::move(entry);
}

std::shared_ptr<const void> InMemorySessionAssets::TryGetPayloadRaw(const std::string& path, std::type_index type) {
    if (IsBlank(path)) return nullptr;
    std::lock_guard guard(TableLock);
    const auto it = Files.find(CanonicalizeLocked(path));
    if (it == Files.end() || !it->second->Payload || it->second->PayloadType != type) return nullptr;
    return it->second->Payload;
}

InMemorySessionAssets::BytesPtr InMemorySessionAssets::TryReadBytes(const std::string& path) {
    if (IsBlank(path)) return nullptr;
    std::shared_ptr<Entry> entry;
    {
        std::lock_guard guard(TableLock);
        const auto it = Files.find(CanonicalizeLocked(path));
        if (it == Files.end()) return nullptr;
        entry = it->second;
    }
    return entry->GetBytes();
}

bool InMemorySessionAssets::FileExists(const std::string& path) {
    if (IsBlank(path)) return false;
    {
        std::lock_guard guard(TableLock);
        if (Files.contains(CanonicalizeLocked(path))) return true;
    }
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

bool InMemorySessionAssets::ContainsFile(const std::string& path) {
    if (IsBlank(path)) return false;
    std::lock_guard guard(TableLock);
    return Files.contains(CanonicalizeLocked(path));
}

InMemorySessionAssets::BytesPtr InMemorySessionAssets::ReadAllBytes(const std::string& path) {
    if (auto bytes = TryReadBytes(path)) return bytes;
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw Base::Exception("Could not find file '" + path + "'.");
    return std::make_shared<const Bytes>(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

void InMemorySessionAssets::DeleteFile(const std::string& path) {
    if (IsBlank(path)) return;
    std::lock_guard guard(TableLock);
    Files.erase(CanonicalizeLocked(path));
}

void InMemorySessionAssets::DeleteDirectory(const std::string& directory) {
    if (IsBlank(directory)) return;
    std::lock_guard guard(TableLock);
    const std::string prefix = NormalizeDirectoryPrefixLocked(directory);
    std::erase_if(Files, [&](const auto& item) { return IsUnderRoot(item.first, prefix); });
}

InMemorySessionAssets::Totals InMemorySessionAssets::AllTotals() {
    std::lock_guard guard(TableLock);
    Totals t;
    for (const auto& [key, entry] : Files) {
        std::lock_guard entryGuard(entry->Lock);
        t.Entries++;
        if (entry->BytesValue) t.Bytes += static_cast<long long>(entry->BytesValue->size());
        if (entry->Payload) t.Payloads++;
    }
    return t;
}

long long InMemorySessionAssets::TotalBytesUnder(const std::string& directory) {
    if (IsBlank(directory)) return 0;
    std::lock_guard guard(TableLock);
    const std::string prefix = NormalizeDirectoryPrefixLocked(directory);
    long long total = 0;
    for (const auto& [key, entry] : Files)
        if (IsUnderRoot(key, prefix)) total += entry->ByteCount();
    return total;
}

long long InMemorySessionAssets::TotalDirectBytesIn(const std::string& directory) {
    if (IsBlank(directory)) return 0;
    std::lock_guard guard(TableLock);
    const std::string prefix = NormalizeDirectoryPrefixLocked(directory);
    long long total = 0;
    for (const auto& [key, entry] : Files)
        if (StartsWith(key, prefix) && !HasSeparatorAfter(key, prefix.size())) total += entry->ByteCount();
    return total;
}

void InMemorySessionAssets::RetainOnly(const std::string& directory, const std::vector<std::string>& keepFileNames) {
    if (IsBlank(directory)) return;
    std::lock_guard guard(TableLock);
    const std::string prefix = NormalizeDirectoryPrefixLocked(directory);
    std::erase_if(Files, [&](const auto& item) {
        if (!IsUnderRoot(item.first, prefix)) return false;
        const std::string fileName = FileNameOf(item.first);
        if (StartsWith(fileName, "scene-") && EndsWith(fileName, ".json")) return false;
        return std::ranges::find(keepFileNames, fileName) == keepFileNames.end();
    });
}

void InMemorySessionAssets::PruneOldScenes(const std::string& directory, long long keepFromRevision) {
    if (IsBlank(directory)) return;
    std::lock_guard guard(TableLock);
    const std::string prefix = NormalizeDirectoryPrefixLocked(directory);
    std::erase_if(Files, [&](const auto& item) {
        const std::string& key = item.first;
        if (!StartsWith(key, prefix) || HasSeparatorAfter(key, prefix.size())) return false;
        const std::string fileName = FileNameOf(key);
        if (!StartsWith(fileName, "scene-") || !EndsWith(fileName, ".json")) return false;
        const std::string stem = fileName.substr(0, fileName.size() - 5);
        if (stem.size() <= 6) return false;
        long long revision = 0;
        const char* begin = stem.data() + 6;
        const char* end = stem.data() + stem.size();
        const auto [ptr, ec] = std::from_chars(begin, end, revision);
        return ec == std::errc() && ptr == end && revision < keepFromRevision;
    });
}

}  // namespace SimsSimulation
