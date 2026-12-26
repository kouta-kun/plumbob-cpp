#include "SimsEngine/World/FloorCatalog.hpp"

#include <set>

#include "Base/File.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"

namespace SimsEngine::World {

using Content::ObjectRegistry;
using Formats::FarArchive;
using Formats::IffFile;
using Formats::ResourceType;
using Formats::StringTable;
namespace Directory = Base::Directory;
namespace Path = Base::Path;

namespace {
MaterialCache<std::pair<std::string, std::string>, std::shared_ptr<const IffFile>> CoreIffCache;
MaterialEntriesCache DynamicFloorEntriesCache;
MaterialIndexCache FloorArchiveCache;
OpenedMaterialCache OpenedFloorCache;

bool IsNullOrWhiteSpace(const std::string& text) { return Base::Trim(text).empty(); }

std::string ReplaceBackslashes(std::string text) {
    for (auto& c : text)
        if (c == '\\') c = '/';
    return text;
}

std::shared_ptr<const IffFile> OpenShared(const std::string& path) {
    return std::make_shared<const IffFile>(IffFile::Open(path));
}

bool StartsWithIgnoreCase(const std::string& text, std::string_view prefix) {
    return text.size() >= prefix.size() &&
           Base::EqualsOrdinalIgnoreCase(std::string_view(text).substr(0, prefix.size()), prefix);
}

bool IsExpansionName(const std::string& name) {
    return StartsWithIgnoreCase(name, "Expansion") || StartsWithIgnoreCase(name, "Deluxe");
}

bool EndsWithIgnoreCase(const std::string& text, std::string_view suffix) {
    return text.size() >= suffix.size() &&
           Base::EqualsOrdinalIgnoreCase(std::string_view(text).substr(text.size() - suffix.size()), suffix);
}

// EnumerateFiles(dir, "*.far", options), ordered ignoring case. IgnoreInaccessible leaves a bad directory empty.
std::vector<std::string> FarFiles(const std::string& dir) {
    try {
        return Directory::Ordered(Directory::EnumerateFilesWithExtension(dir, ".far"));
    } catch (const Base::IOException&) {
        return {};
    }
}
}  // namespace

void FloorCatalog::SetDynamicPrice(int pattern, int price) {
    if (pattern >= 256 && pattern < WaterPattern) prices_.Set(pattern, price);
}

FloorCatalog FloorCatalog::Read(const IffFile& build, std::uint8_t language,
                                const std::optional<MaterialPrices>& dynamicFloors) {
    FloorCatalog catalog;
    const auto* chunk = build.Find(ResourceType::Str, 0x82);
    if (!chunk) throw Base::InvalidDataException("Build.iff has no floor STR# 0x82");
    const auto table = StringTable::Read(build, *chunk);
    const auto strings = table.ForLanguage(language);
    for (int pattern = 1; (pattern - 1) * 3 < static_cast<int>(strings.size()) && pattern <= 29; pattern++) {
        const auto rawPrice = table.GetString((pattern - 1) * 3, language);
        catalog.prices_.Set(pattern, Base::TryParseInt32(Base::Trim(rawPrice)).value_or(0));
    }
    if (const auto* terrainChunk = build.Find(ResourceType::Str, 0x80)) {
        const auto terrainRaw = StringTable::Read(build, *terrainChunk).GetString(0, language);
        if (!terrainRaw.empty())
            if (const auto unit = Base::TryParseInt32(Base::Trim(terrainRaw))) catalog.terrainPrice_ = *unit;
    }
    if (const auto* waterChunk = build.Find(ResourceType::Str, 0x85)) {
        const auto waterTable = StringTable::Read(build, *waterChunk);
        const auto waterStrings = waterTable.ForLanguage(language);
        const auto parse = [&](int index) { return Base::TryParseInt32(Base::Trim(waterTable.GetString(index, language))); };
        std::optional<int> price;
        if (waterStrings.size() >= 1 && (price = parse(0))) catalog.prices_.Set(PoolPattern, *price);
        if (waterStrings.size() >= 4 && (price = parse(3)))
            catalog.prices_.Set(WaterPattern, *price);
        else if (waterStrings.size() >= 3 && (price = parse(2)))
            catalog.prices_.Set(WaterPattern, *price);
    }
    if (dynamicFloors)
        for (const auto& [pattern, price] : *dynamicFloors)
            if (pattern > 0 && pattern < WaterPattern) catalog.prices_.Set(pattern, price);
    return catalog;
}

FloorCatalog FloorCatalog::Open(const std::string& game, std::uint8_t language,
                                const std::optional<MaterialPrices>& dynamicFloors) {
    const auto build = TryOpenCoreIff(game, "Build.iff");
    if (!build) throw Base::FileNotFoundException("Build.iff was not found");
    return Read(*build, language,
                dynamicFloors ? dynamicFloors : std::optional<MaterialPrices>(ReadDynamicFloors(game, language)));
}

MaterialPrices FloorCatalog::ReadDynamicFloors(const std::string& gameOrGameData, std::uint8_t language) {
    MaterialPrices prices;
    for (const auto& entry : DynamicEntries(gameOrGameData)) {
        int price = 0;
        if (!MaterialFiles::TryReadPrice(entry, language, price)) continue;
        prices.emplace_back(entry.PatternId, price);
    }
    return prices;
}

std::vector<std::pair<int, std::string>> FloorCatalog::DynamicFiles(const std::string& gameData) {
    std::vector<std::pair<int, std::string>> result;
    const auto root = ObjectRegistry::Resolve(gameData, "Floors");
    if (!root) return result;
    int pattern = 256;
    for (const auto& path : MaterialFiles::FilesByRelativePath(*root, ".flr")) {
        if (pattern >= WaterPattern) break;
        result.emplace_back(pattern++, path);
    }
    return result;
}

const std::vector<DynamicMaterialEntry>& FloorCatalog::DynamicEntries(const std::string& gameOrGameData) {
    return BuildDynamicMaterialEntries(gameOrGameData, "Floors", ".flr", WaterPattern, FloorArchiveCache,
                                       OpenedFloorCache, DynamicFloorEntriesCache);
}

std::string FloorCatalog::NormalizeGameRoot(const std::string& gameOrGameData) {
    if (IsNullOrWhiteSpace(gameOrGameData)) return gameOrGameData;
    const auto full = Base::GetFullPath(gameOrGameData);
    auto trimmed = full;
    while (!trimmed.empty() && (trimmed.back() == '/'
#ifdef _WIN32
                                || trimmed.back() == '\\'
#endif
                                ))
        trimmed.pop_back();
    if (Base::EqualsOrdinalIgnoreCase(Path::GetFileName(trimmed), "GameData")) {
        const auto parent = Path::GetDirectoryName(trimmed);
        if (parent && !parent->empty()) return *parent;
    }
    return full;
}

std::shared_ptr<const IffFile> FloorCatalog::TryOpenCoreIff(const std::string& gameOrGameData,
                                                            const std::string& fileName) {
    if (IsNullOrWhiteSpace(gameOrGameData) || IsNullOrWhiteSpace(fileName)) return nullptr;
    const auto gameRoot = NormalizeGameRoot(gameOrGameData);
#ifdef _WIN32
    const auto rootKey = MaterialFiles::ToLowerInvariant(gameRoot);
#else
    const auto& rootKey = gameRoot;
#endif
    const auto fileKey = MaterialFiles::ToLowerInvariant(Base::Trim(fileName));
    if (const auto* cached = CoreIffCache.Find({rootKey, fileKey})) return *cached;

    auto opened = OpenCoreIffUncached(gameOrGameData, gameRoot, fileName);
    return CoreIffCache.GetOrAdd({rootKey, fileKey}, std::move(opened));
}

std::shared_ptr<const IffFile> FloorCatalog::OpenCoreIffUncached(const std::string& gameOrGameData,
                                                                 const std::string& gameRoot,
                                                                 const std::string& fileName) {
    for (const auto& folder : {ObjectRegistry::Resolve(gameRoot, "GameData"), std::optional<std::string>(gameRoot),
                               std::optional<std::string>(gameOrGameData)}) {
        if (!folder || !Directory::Exists(*folder)) continue;
        for (const auto& file : Directory::EnumerateFiles(*folder)) {
            if (!Base::EqualsOrdinalIgnoreCase(Path::GetFileName(file), fileName)) continue;
            try {
                // Of these files a lot uses a few sprites: the large chunks are read when asked for.
                return std::make_shared<const IffFile>(IffFile::OpenLazyReadOnly(file));
            } catch (const std::exception&) {
            }
            break;
        }
    }

    for (const auto& dir : {ObjectRegistry::Resolve(gameRoot, "GameData"),
                            ObjectRegistry::Resolve(gameRoot, "GameData\\Global"),
                            ObjectRegistry::Resolve(gameRoot, "GameData\\Textures"),
                            std::optional<std::string>(gameRoot)}) {
        if (!dir || !Directory::Exists(*dir)) continue;
        for (const auto& farPath : FarFiles(*dir)) {
            try {
                const auto archive = FarArchive::Open(farPath);
                for (const auto& e : archive->Entries())
                    if (Base::EqualsOrdinalIgnoreCase(Path::GetFileName(ReplaceBackslashes(std::string(e.Name))), fileName))
                        return std::make_shared<const IffFile>(archive->ReadIff(e));
            } catch (const std::exception&) {
            }
        }
    }
    return nullptr;
}

const std::vector<DynamicMaterialEntry>& FloorCatalog::BuildDynamicMaterialEntries(
    const std::string& gameOrGameData, const std::string& subdir, const std::string& extension, int maxExclusivePattern,
    MaterialIndexCache& archiveIndexCache, OpenedMaterialCache& openedCache, MaterialEntriesCache& entriesCache) {
    static const std::vector<DynamicMaterialEntry> none;
    if (IsNullOrWhiteSpace(gameOrGameData)) return none;
    const auto gameRoot = NormalizeGameRoot(gameOrGameData);
    if (!Directory::Exists(gameRoot)) return none;

    return entriesCache.GetOrCreate(gameRoot, [&] {
        const auto& root = gameRoot;
        std::vector<DynamicMaterialEntry> list;
        std::set<std::string, Base::OrdinalIgnoreCaseLess> seenNames;
        int pattern = 256;

        const auto gameData = ObjectRegistry::Resolve(root, "GameData").value_or(root);
        const auto looseRoot = ObjectRegistry::Resolve(gameData, subdir);
        if (looseRoot && Directory::Exists(*looseRoot)) {
            for (const auto& path : MaterialFiles::FilesByRelativePath(*looseRoot, extension)) {
                if (pattern >= maxExclusivePattern) return list;
                const auto fileName = Path::GetFileName(path);
                const auto key = MaterialFiles::ToLowerInvariant(fileName);
                seenNames.insert(key);
                list.push_back({pattern++, fileName, path, [&openedCache, root, key, path] {
                                    return openedCache.GetOrCreate({root, key}, [&] { return OpenShared(path); });
                                }});
            }
        }

        const auto& index = archiveIndexCache.GetOrCreate(
            root, [&] { return BuildMaterialIndex(root, subdir, extension); });
        for (const auto& [key, loader] : index) {
            if (pattern >= maxExclusivePattern) break;
            if (!seenNames.insert(key).second) continue;
            list.push_back({pattern++, key, std::nullopt, [&openedCache, root, key = key, loader = loader] {
                                return openedCache.GetOrCreate({root, key}, loader);
                            }});
        }

        return list;
    });
}

std::vector<int> FloorCatalog::Patterns() const {
    std::vector<int> keys;
    for (const auto& [pattern, price] : prices_) keys.push_back(pattern);
    return keys;
}

bool FloorCatalog::TryOpenFloorIffByName(const std::string& gameRoot, const std::string& fileName,
                                         std::shared_ptr<const IffFile>& iff) {
    return TryOpenMaterialByName(gameRoot, "Floors", ".flr", fileName, FloorArchiveCache, OpenedFloorCache, iff);
}

bool FloorCatalog::TryOpenMaterialByName(const std::string& gameRoot, const std::string& gameDataSubdir,
                                         const std::string& extension, const std::string& fileName,
                                         MaterialIndexCache& indexCache, OpenedMaterialCache& openedCache,
                                         std::shared_ptr<const IffFile>& iff) {
    iff = nullptr;
    if (IsNullOrWhiteSpace(gameRoot) || IsNullOrWhiteSpace(fileName)) return false;

    const auto baseName = Path::GetFileName(ReplaceBackslashes(fileName));
    const auto normalizedBase = MaterialFiles::ToLowerInvariant(Base::Trim(baseName));
    if (normalizedBase.empty()) return false;

    if (const auto* cached = openedCache.Find({gameRoot, normalizedBase})) {
        iff = *cached;
        return true;
    }

    const auto& index = indexCache.GetOrCreate(
        gameRoot, [&] { return BuildMaterialIndex(gameRoot, gameDataSubdir, extension); });
    const auto loader = index.find(normalizedBase);
    if (loader == index.end()) return false;

    try {
        auto opened = loader->second();
        iff = openedCache.GetOrAdd({gameRoot, normalizedBase}, std::move(opened));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

MaterialIndex FloorCatalog::BuildMaterialIndex(const std::string& gameRoot, const std::string& gameDataSubdir,
                                               const std::string& extension) {
    MaterialIndex map;
    if (!Directory::Exists(gameRoot)) return map;

    const auto addLooseDirectory = [&](const std::optional<std::string>& dir) {
        if (!dir || !Directory::Exists(*dir)) return;
        for (const auto& path : Directory::Ordered(MaterialFiles::EnumerateAllFiles(*dir, true))) {
            if (!Base::EqualsOrdinalIgnoreCase(Path::GetExtension(path), extension)) continue;
            const auto key = MaterialFiles::ToLowerInvariant(Path::GetFileName(path));
            map.try_emplace(key, [path] { return OpenShared(path); });
        }
    };

    const auto addFarArchive = [&](const std::string& farPath) {
        std::shared_ptr<FarArchive> archive;
        try {
            archive = FarArchive::Open(farPath);
        } catch (const std::exception&) {
            return;
        }

        for (const auto& entry : archive->Entries()) {
            const auto entryNorm = ReplaceBackslashes(std::string(entry.Name));
            if (!EndsWithIgnoreCase(entryNorm, extension)) continue;
            const auto key = MaterialFiles::ToLowerInvariant(Path::GetFileName(entryNorm));
            map.try_emplace(key, [archive, entry] { return std::make_shared<const IffFile>(archive->ReadIff(entry)); });
        }
    };

    const auto gameData = ObjectRegistry::Resolve(gameRoot, "GameData");
    const auto materialDir = gameData ? ObjectRegistry::Resolve(*gameData, gameDataSubdir) : std::nullopt;
    const auto downloadsDir = ObjectRegistry::Resolve(gameRoot, "Downloads");

    addLooseDirectory(materialDir);
    addLooseDirectory(downloadsDir);

    for (const auto& farPath : FarFiles(gameRoot)) {
        const auto fileName = Path::GetFileName(farPath);
        if (IsExpansionName(fileName) || Base::EqualsOrdinalIgnoreCase(fileName, "Downloads.far")) addFarArchive(farPath);
    }

    for (const auto& dir : Directory::Ordered(Directory::EnumerateDirectories(gameRoot))) {
        const auto dirName = Path::GetFileName(dir);
        if (!IsExpansionName(dirName)) continue;

        for (const auto& farPath : Directory::Ordered(MaterialFiles::EnumerateAllFiles(dir, true)))
            if (EndsWithIgnoreCase(farPath, ".far")) addFarArchive(farPath);
    }

    for (const auto& scopedDir : {materialDir, downloadsDir}) {
        if (!scopedDir || !Directory::Exists(*scopedDir)) continue;
        for (const auto& farPath : Directory::Ordered(MaterialFiles::EnumerateAllFiles(*scopedDir, true)))
            if (EndsWithIgnoreCase(farPath, ".far")) addFarArchive(farPath);
    }

    return map;
}

}  // namespace SimsEngine::World
