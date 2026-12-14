#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/LotArray.hpp"
#include "SimsEngine/World/LotWalls.hpp"

namespace SimsEngine::World {

class LotWater {
public:
    static constexpr std::uint8_t NoWater = 0xff;

    static LotWater Read(const Formats::IffFile& lot);

    int Width() const { return LotWalls::Size; }
    int Height() const { return LotWalls::Size; }

    // this[x, y]
    std::uint8_t At(int x, int y) const;
    void Set(int x, int y, std::uint8_t value);

    bool IsWater(int x, int y, int level = 1) const;
    void SetWater(int x, int y);
    void ClearWater(int x, int y);
    Formats::IffFile WriteTo(const Formats::IffFile& lot) const;

private:
    explicit LotWater(std::optional<Formats::LotArray> array);
    static bool InBounds(int x, int y);

    std::optional<Formats::LotArray> shape_;
    std::vector<std::uint8_t> tiles_ = std::vector<std::uint8_t>(LotWalls::Size * LotWalls::Size, NoWater);
};

}  // namespace SimsEngine::World
