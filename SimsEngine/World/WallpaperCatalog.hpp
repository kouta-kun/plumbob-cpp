#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Base/Collections.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"

namespace SimsEngine::World {

class WallpaperCatalog {
public:
    void SetDynamicPrice(int pattern, int price);

    static WallpaperCatalog Read(const Formats::IffFile& build, std::uint8_t language = 1,
                                 const std::optional<MaterialPrices>& dynamicWalls = std::nullopt);
    static WallpaperCatalog Open(const std::string& game, std::uint8_t language = 1,
                                 const std::optional<MaterialPrices>& dynamicWalls = std::nullopt);
    // (pattern, path)
    static std::vector<std::pair<int, std::string>> DynamicFiles(const std::string& gameData);

    bool Contains(int pattern) const { return prices_.ContainsKey(pattern); }
    int Price(int pattern) const { return prices_.GetValueOrDefault(pattern); }

    static const std::vector<DynamicMaterialEntry>& DynamicEntries(const std::string& gameOrGameData);
    static bool TryOpenWallpaperIffByName(const std::string& gameRoot, const std::string& fileName,
                                          std::shared_ptr<const Formats::IffFile>& iff);

private:
    WallpaperCatalog() = default;

    static MaterialPrices ReadDynamicWalls(const std::string& gameOrGameData, std::uint8_t language);

    Base::Dictionary<int, int> prices_;
};

}  // namespace SimsEngine::World
