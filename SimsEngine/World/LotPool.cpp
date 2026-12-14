#include "SimsEngine/World/LotPool.hpp"

#include <algorithm>

#include "Base/BinaryPrimitives.hpp"
#include "SimsEngine/World/LotSupport.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"

namespace SimsEngine::World {

using Formats::IffFile;
using Formats::LotArray;
using Formats::ResourceType;
namespace BinaryPrimitives = Base::BinaryPrimitives;

LotPool::LotPool(std::optional<LotArray> array) : shape_(std::move(array)) {
    if (!shape_) return;
    for (int x = 0; x < LotWalls::Size; x++)
        for (int y = 0; y < LotWalls::Size; y++) tiles_[x * LotWalls::Size + y] = shape_->Element(x, y)[0];
}

LotPool LotPool::Read(const IffFile& lot) {
    const auto* chunk = lot.Find(ResourceType::Parse("Arry"), 9);
    if (!chunk) return LotPool(std::nullopt);
    auto array = LotArray::Read(lot, *chunk);
    return array.Rows() == LotWalls::Size && array.Width() == LotWalls::Size && array.ElementSize() == 1
               ? LotPool(std::move(array))
               : LotPool(std::nullopt);
}

bool LotPool::IsPool(int x, int y, int level) const {
    return level == 1 && InBounds(x, y) && tiles_[x * LotWalls::Size + y] < PoolDeck;
}

bool LotPool::Occupies(int x, int y, int level) const {
    return level == 1 && InBounds(x, y) && tiles_[x * LotWalls::Size + y] != NoPool;
}

bool LotPool::IsDeck(int x, int y, int level) const {
    return level == 1 && InBounds(x, y) && tiles_[x * LotWalls::Size + y] == PoolDeck;
}

void LotPool::ClearDeck(int x, int y) {
    if (InBounds(x, y) && tiles_[x * LotWalls::Size + y] == PoolDeck) tiles_[x * LotWalls::Size + y] = NoPool;
}

void LotPool::AddPool(int x, int y) {
    const int cell = x * LotWalls::Size + y;
    if (LotSupport::At(tiles_, cell) >= PoolDeck) tiles_[cell] = 0;
    for (int direction = 0; direction < 4; direction++) {
        const auto [dx, dy] = DeckNeighbours[direction];
        const int nx = x + dx;
        const int ny = y + dy;
        if (!InBounds(nx, ny)) continue;
        const int neighbour = nx * LotWalls::Size + ny;
        if (tiles_[neighbour] >= PoolDeck) continue;
        tiles_[neighbour] |= NeighbourEdgeFlags[direction];
        tiles_[cell] |= PoolEdgeFlags[(direction + 2) & 3];
    }
}

void LotPool::RemovePool(int x, int y) {
    const int cell = x * LotWalls::Size + y;
    if (LotSupport::At(tiles_, cell) >= PoolDeck) return;
    tiles_[cell] = NoPool;
    for (int direction = 0; direction < 4; direction++) {
        const auto [dx, dy] = DeckNeighbours[direction];
        const int nx = x + dx;
        const int ny = y + dy;
        if (!InBounds(nx, ny)) continue;
        const int neighbour = nx * LotWalls::Size + ny;
        if (tiles_[neighbour] < PoolDeck)
            tiles_[neighbour] = static_cast<std::uint8_t>(tiles_[neighbour] & ~PoolEdgeFlags[direction]);
    }
}

void LotPool::RebuildDeck(const LotTiles& lotTiles, const LotTerrain& terrain, LotWalls& walls,
                          const std::function<bool(int, int)>& hasBlockingObject) {
    for (std::size_t i = 0; i < tiles_.size(); i++)
        if (tiles_[i] == PoolDeck) tiles_[i] = NoPool;
    for (int x = 0; x < LotWalls::Size; x++)
        for (int y = 0; y < LotWalls::Size; y++) {
            if (!IsPool(x, y, 1)) continue;
            std::array<bool, 8> supported{};
            for (int direction = 0; direction < static_cast<int>(DeckNeighbours.size()); direction++) {
                const auto [dx, dy] = DeckNeighbours[direction];
                const int nx = x + dx;
                const int ny = y + dy;
                if (!InBounds(nx, ny)) continue;
                const int neighbourIndex = nx * LotWalls::Size + ny;
                if (tiles_[neighbourIndex] <= PoolDeck) {
                    supported[direction] = true;
                    continue;
                }
                if (CanSupportDeck(nx, ny, direction, supported, lotTiles, terrain, walls, hasBlockingObject)) {
                    supported[direction] = true;
                    tiles_[neighbourIndex] = PoolDeck;
                }
            }
        }
}

bool LotPool::CanSupportDeck(int x, int y, int direction, const std::array<bool, 8>& supported,
                             const LotTiles& lotTiles, const LotTerrain& terrain, LotWalls& walls,
                             const std::function<bool(int, int)>& hasBlockingObject) {
    if (!lotTiles.InsideLot(x, y) || !lotTiles.Buildable(x, y, 1) || (hasBlockingObject && hasBlockingObject(x, y)))
        return false;
    const auto corners = terrain.Corners(x, y);
    if (corners[0] != corners[1] || corners[0] != corners[2] || corners[0] != corners[3]) return false;

    const auto wall = walls.At(x, y)[0];
    if ((wall & 0x30) != 0) return false;
    int segment = 0;
    switch (direction) {
        case 0: segment = 0x02; break;
        case 1: segment = 0x08; break;
        case 2: segment = 0x01; break;
        case 3: segment = 0x04; break;
        case 4:
        case 5: segment = 0x20; break;
        case 6:
        case 7: segment = 0x10; break;
        default: segment = 0; break;
    }
    const int opposite = segment == 0x10 ? 0x20 : segment == 0x20 ? 0x10 : 0;
    if (opposite == 0x10) {
        return direction == 7 ? supported[2] && supported[1] : supported[0] && supported[3];
    }
    if (opposite == 0x20) {
        return direction == 4 ? supported[2] && supported[0] : supported[1] && supported[3];
    }
    return (wall & segment) == 0;
}

bool LotPool::InBounds(int x, int y) { return x >= 0 && x < LotWalls::Size && y >= 0 && y < LotWalls::Size; }

IffFile LotPool::WriteTo(const IffFile& lot) const {
    constexpr int elementSize = 1;
    Base::Bytes data(tiles_.size());
    for (int x = 0; x < LotWalls::Size; x++)
        for (int y = 0; y < LotWalls::Size; y++) data[x * LotWalls::Size + y] = tiles_[x * LotWalls::Size + y];
    Base::Bytes body;
    if (shape_ && !shape_->OldLayout()) {
        body = shape_->ToChunkData(data, elementSize);
    } else {
        body = Base::Bytes(20 + data.size());
        const std::span<std::uint8_t> span(body);
        BinaryPrimitives::WriteInt32LittleEndian(span.subspan(4), LotWalls::Size);
        BinaryPrimitives::WriteInt32LittleEndian(span.subspan(8), LotWalls::Size);
        BinaryPrimitives::WriteInt32LittleEndian(span.subspan(12), elementSize);
        std::copy(data.begin(), data.end(), body.begin() + 20);
    }
    const auto type = ResourceType::Parse("Arry");
    return lot.Find(type, 9) != nullptr ? lot.WithChunkDataResized(type, 9, std::move(body))
                                        : lot.WithAddedChunk(type, 9, std::move(body));
}

}  // namespace SimsEngine::World
