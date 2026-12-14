#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Text.hpp"
#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::World {

using MaterialLoader = std::function<std::shared_ptr<const Formats::IffFile>()>;

struct DynamicMaterialEntry {
    int PatternId = 0;
    std::string FileName;
    std::optional<std::string> LoosePath;
    MaterialLoader Open;
};

// The ConcurrentDictionary calls the catalogs make. Entries are never removed, so references stay valid.
template <typename TKey, typename TValue, typename Compare = std::less<TKey>>
class MaterialCache {
public:
    const TValue* Find(const TKey& key) const {
        const std::lock_guard lock(mutex_);
        const auto found = items_.find(key);
        return found == items_.end() ? nullptr : &found->second;
    }
    // GetOrAdd(key, value)
    const TValue& GetOrAdd(const TKey& key, TValue value) {
        const std::lock_guard lock(mutex_);
        return items_.try_emplace(key, std::move(value)).first->second;
    }
    // GetOrAdd(key, factory): the factory runs outside the lock, as in .NET.
    template <typename Factory>
    const TValue& GetOrCreate(const TKey& key, Factory factory) {
        if (const auto* found = Find(key)) return *found;
        return GetOrAdd(key, factory());
    }

private:
    mutable std::mutex mutex_;
    std::map<TKey, TValue, Compare> items_;
};

// StringComparer.OrdinalIgnoreCase on Windows, StringComparer.Ordinal elsewhere.
struct PathKeyLess {
    bool operator()(const std::string& a, const std::string& b) const {
#ifdef _WIN32
        return Base::CompareOrdinalIgnoreCase(a, b) < 0;
#else
        return a < b;
#endif
    }
};

// Keyed by the lower-case file name; iterates in OrdinalIgnoreCase order.
using MaterialIndex = std::map<std::string, MaterialLoader, Base::OrdinalIgnoreCaseLess>;
using MaterialIndexCache = MaterialCache<std::string, MaterialIndex, PathKeyLess>;
// (Root, Name)
using OpenedMaterialCache = MaterialCache<std::pair<std::string, std::string>, std::shared_ptr<const Formats::IffFile>>;
using MaterialEntriesCache = MaterialCache<std::string, std::vector<DynamicMaterialEntry>, PathKeyLess>;

// (pattern, price) pairs
using MaterialPrices = std::vector<std::pair<int, int>>;

class FloorCatalog {
public:
    int TerrainPrice() const { return terrainPrice_; }
    int WaterPrice() const { return prices_.GetValueOrDefault(WaterPattern, 10); }
    void SetDynamicPrice(int pattern, int price);

    static FloorCatalog Read(const Formats::IffFile& build, std::uint8_t language = 1,
                             const std::optional<MaterialPrices>& dynamicFloors = std::nullopt);
    static FloorCatalog Open(const std::string& game, std::uint8_t language = 1,
                             const std::optional<MaterialPrices>& dynamicFloors = std::nullopt);
    // (pattern, path)
    static std::vector<std::pair<int, std::string>> DynamicFiles(const std::string& gameData);
    static const std::vector<DynamicMaterialEntry>& DynamicEntries(const std::string& gameOrGameData);

    static std::string NormalizeGameRoot(const std::string& gameOrGameData);
    static std::shared_ptr<const Formats::IffFile> TryOpenCoreIff(const std::string& gameOrGameData,
                                                                  const std::string& fileName);
    static const std::vector<DynamicMaterialEntry>& BuildDynamicMaterialEntries(
        const std::string& gameOrGameData, const std::string& subdir, const std::string& extension,
        int maxExclusivePattern, MaterialIndexCache& archiveIndexCache, OpenedMaterialCache& openedCache,
        MaterialEntriesCache& entriesCache);

    bool Contains(int pattern) const { return prices_.ContainsKey(pattern); }
    std::vector<int> Patterns() const;
    int Price(int pattern) const { return prices_.GetValueOrDefault(pattern); }

    static bool TryOpenFloorIffByName(const std::string& gameRoot, const std::string& fileName,
                                      std::shared_ptr<const Formats::IffFile>& iff);
    static bool TryOpenMaterialByName(const std::string& gameRoot, const std::string& gameDataSubdir,
                                      const std::string& extension, const std::string& fileName,
                                      MaterialIndexCache& indexCache, OpenedMaterialCache& openedCache,
                                      std::shared_ptr<const Formats::IffFile>& iff);

private:
    FloorCatalog() = default;

    static MaterialPrices ReadDynamicFloors(const std::string& gameOrGameData, std::uint8_t language);
    static std::shared_ptr<const Formats::IffFile> OpenCoreIffUncached(const std::string& gameOrGameData,
                                                                       const std::string& gameRoot,
                                                                       const std::string& fileName);
    static MaterialIndex BuildMaterialIndex(const std::string& gameRoot, const std::string& gameDataSubdir,
                                            const std::string& extension);

    static constexpr int PoolPattern = 65535;
    static constexpr int WaterPattern = 65534;
    Base::Dictionary<int, int> prices_;

    int terrainPrice_ = 1;
};

}  // namespace SimsEngine::World
