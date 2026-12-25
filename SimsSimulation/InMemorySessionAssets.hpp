#pragma once

// InMemorySessionAssets.cs: files and scene payloads that live in memory under enabled root directories instead of
// on disk. Thread-safe like the C# (a mutex guards the table; entries materialize their bytes once).
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <typeindex>
#include <vector>

namespace SimsSimulation {

class InMemorySessionAssets {
public:
    using Bytes = std::vector<std::uint8_t>;
    using BytesPtr = std::shared_ptr<const Bytes>;

    static void EnableRoot(const std::string& rootDirectory);
    static void DisableAndClearRoot(const std::string& rootDirectory);
    static bool IsInMemoryPath(const std::string& path);
    static void StoreFile(const std::string& path, Bytes bytes);
    // Shares the buffer the caller already holds, so the exporter's pixels are not copied into the store.
    static void StoreFile(const std::string& path, BytesPtr bytes);
    // Stores a scene payload with the factory that serializes it when first read.
    template <class T>
    static void StoreScene(const std::string& path, std::shared_ptr<const T> payload, std::function<Bytes()> utf8JsonFactory) {
        StoreSceneRaw(path, std::move(payload), typeid(T), std::move(utf8JsonFactory));
    }
    template <class T>
    static std::shared_ptr<const T> TryGetPayload(const std::string& path) {
        return std::static_pointer_cast<const T>(TryGetPayloadRaw(path, typeid(T)));
    }
    // Null when the path is not stored.
    static BytesPtr TryReadBytes(const std::string& path);
    static bool FileExists(const std::string& path);
    static bool ContainsFile(const std::string& path);
    static BytesPtr ReadAllBytes(const std::string& path);
    static void DeleteFile(const std::string& path);
    static void DeleteDirectory(const std::string& directory);
    struct Totals {
        long long Entries = 0, Bytes = 0, Payloads = 0;
    };
    static Totals AllTotals();  // every enabled root: for memory diagnostics
    static long long TotalBytesUnder(const std::string& directory);
    static long long TotalDirectBytesIn(const std::string& directory);
    static void RetainOnly(const std::string& directory, const std::vector<std::string>& keepFileNames);
    static void PruneOldScenes(const std::string& directory, long long keepFromRevision);
    static std::string Canonicalize(const std::string& path);

private:
    static void StoreSceneRaw(const std::string& path, std::shared_ptr<const void> payload, std::type_index type,
                              std::function<Bytes()> factory);
    static std::shared_ptr<const void> TryGetPayloadRaw(const std::string& path, std::type_index type);
};

}  // namespace SimsSimulation
