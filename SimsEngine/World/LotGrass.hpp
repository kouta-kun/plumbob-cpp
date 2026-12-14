#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/LotArray.hpp"
#include "SimsEngine/World/LotWalls.hpp"

namespace SimsEngine::World {

// Arry 6 grass state: 0 is greenest, 255 is bare, default 127.
class LotGrass {
public:
    static LotGrass Read(const Formats::IffFile& lot);

    // this[x, y]
    int At(int x, int y) const;
    void Set(int x, int y, int value);

    Formats::IffFile WriteTo(const Formats::IffFile& lot) const;

private:
    explicit LotGrass(std::optional<Formats::LotArray> array);

    std::optional<Formats::LotArray> shape_;
    std::vector<std::uint8_t> raw_ = std::vector<std::uint8_t>(LotWalls::Size * LotWalls::Size);
};

}  // namespace SimsEngine::World
