#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/LotArray.hpp"
#include "SimsEngine/World/LotWalls.hpp"

namespace SimsEngine::World {

class LotTerrain;
class LotTiles;

class LotPool {
public:
    static LotPool Read(const Formats::IffFile& lot);

    bool IsPool(int x, int y, int level) const;
    bool Occupies(int x, int y, int level) const;
    bool IsDeck(int x, int y, int level) const;
    void ClearDeck(int x, int y);
    void AddPool(int x, int y);
    void RemovePool(int x, int y);
    void RebuildDeck(const LotTiles& lotTiles, const LotTerrain& terrain, LotWalls& walls,
                     const std::function<bool(int, int)>& hasBlockingObject = nullptr);
    Formats::IffFile WriteTo(const Formats::IffFile& lot) const;

private:
    static constexpr std::uint8_t NoPool = 0xff;
    static constexpr std::uint8_t PoolDeck = 0x10;
    static constexpr std::array<std::pair<int, int>, 8> DeckNeighbours{
        {{-1, 0}, {0, -1}, {1, 0}, {0, 1}, {-1, -1}, {1, -1}, {1, 1}, {-1, 1}}};
    static constexpr std::array<std::uint8_t, 4> NeighbourEdgeFlags{2, 0, 3, 1};
    static constexpr std::array<std::uint8_t, 4> PoolEdgeFlags{8, 4, 2, 1};

    explicit LotPool(std::optional<Formats::LotArray> array);
    static bool CanSupportDeck(int x, int y, int direction, const std::array<bool, 8>& supported,
                               const LotTiles& lotTiles, const LotTerrain& terrain, LotWalls& walls,
                               const std::function<bool(int, int)>& hasBlockingObject);
    static bool InBounds(int x, int y);

    std::optional<Formats::LotArray> shape_;
    std::vector<std::uint8_t> tiles_ = std::vector<std::uint8_t>(LotWalls::Size * LotWalls::Size, NoPool);
};

}  // namespace SimsEngine::World
