#include "SimsEngine/World/WallpaperCatalog.hpp"

#include "Base/Number.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/World/MaterialFiles.hpp"

namespace SimsEngine::World {

using Formats::IffFile;
using Formats::ResourceType;
using Formats::StringTable;

namespace {
MaterialIndexCache WallArchiveCache;
OpenedMaterialCache OpenedWallCache;
MaterialEntriesCache DynamicWallEntriesCache;
}  // namespace

void WallpaperCatalog::SetDynamicPrice(int pattern, int price) {
    if (pattern >= 256 && pattern < 65534) prices_.Set(pattern, price);
}

WallpaperCatalog WallpaperCatalog::Read(const IffFile& build, std::uint8_t language,
                                        const std::optional<MaterialPrices>& dynamicWalls) {
    WallpaperCatalog catalog;
    const auto* chunk = build.Find(ResourceType::Str, 0x83);
    if (!chunk) throw Base::InvalidDataException("Build.iff has no wall pattern STR# 0x83");
    const auto table = StringTable::Read(build, *chunk);
    const auto strings = table.ForLanguage(language);
    std::vector<int> ids;
    for (int id = 0; id < 31; id++) ids.push_back(id);
    for (int id = 0xf8; id < 0xf8 + 8; id++) ids.push_back(id);
    for (const int id : ids) {
        const int index = 3 * (id - 1);
        const std::string rawPrice =
            id > 0 && index < static_cast<int>(strings.size()) ? table.GetString(index, language) : std::string();
        catalog.prices_.Set(id, id > 0 ? Base::TryParseInt32(Base::Trim(rawPrice)).value_or(0) : 0);
    }
    if (dynamicWalls)
        for (const auto& [pattern, price] : *dynamicWalls)
            if (pattern > 0 && pattern < 65534) catalog.prices_.Set(pattern, price);
    return catalog;
}

WallpaperCatalog WallpaperCatalog::Open(const std::string& game, std::uint8_t language,
                                        const std::optional<MaterialPrices>& dynamicWalls) {
    const auto build = FloorCatalog::TryOpenCoreIff(game, "Build.iff");
    if (!build) throw Base::FileNotFoundException("Build.iff was not found");
    return Read(*build, language,
                dynamicWalls ? dynamicWalls : std::optional<MaterialPrices>(ReadDynamicWalls(game, language)));
}

MaterialPrices WallpaperCatalog::ReadDynamicWalls(const std::string& gameOrGameData, std::uint8_t language) {
    MaterialPrices prices;
    for (const auto& entry : DynamicEntries(gameOrGameData)) {
        int price = 0;
        if (!MaterialFiles::TryReadPrice(entry, language, price)) continue;
        prices.emplace_back(entry.PatternId, price);
    }
    return prices;
}

std::vector<std::pair<int, std::string>> WallpaperCatalog::DynamicFiles(const std::string& gameData) {
    std::vector<std::pair<int, std::string>> result;
    const auto root = Content::ObjectRegistry::Resolve(gameData, "Walls");
    if (!root) return result;
    int pattern = 256;
    for (const auto& path : MaterialFiles::FilesByRelativePath(*root, ".wll")) {
        if (pattern >= 65534) break;
        result.emplace_back(pattern++, path);
    }
    return result;
}

const std::vector<DynamicMaterialEntry>& WallpaperCatalog::DynamicEntries(const std::string& gameOrGameData) {
    return FloorCatalog::BuildDynamicMaterialEntries(gameOrGameData, "Walls", ".wll", 65534, WallArchiveCache,
                                                     OpenedWallCache, DynamicWallEntriesCache);
}

bool WallpaperCatalog::TryOpenWallpaperIffByName(const std::string& gameRoot, const std::string& fileName,
                                                 std::shared_ptr<const IffFile>& iff) {
    return FloorCatalog::TryOpenMaterialByName(gameRoot, "Walls", ".wll", fileName, WallArchiveCache, OpenedWallCache,
                                               iff);
}

}  // namespace SimsEngine::World
