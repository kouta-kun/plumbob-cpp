#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "Base/Collections.hpp"
#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::World {

class WallCatalog {
public:
    static WallCatalog Read(const Formats::IffFile& build, std::uint8_t language = 1);
    static WallCatalog Open(const std::string& game, std::uint8_t language = 1);

    bool Contains(int style) const { return prices_.ContainsKey(style); }
    std::vector<int> Styles() const;
    int Price(int style) const { return prices_.GetValueOrDefault(style); }

private:
    WallCatalog() = default;

    static constexpr std::array<int, 5> StyleOrder{1, 2, 13, 12, 14};
    Base::Dictionary<int, int> prices_;
};

}  // namespace SimsEngine::World
