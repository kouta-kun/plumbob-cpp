#include "SimsEngine/World/LotWater.hpp"

#include <algorithm>
#include <utility>

#include "Base/BinaryPrimitives.hpp"

namespace SimsEngine::World {

using Formats::IffFile;
using Formats::LotArray;
using Formats::ResourceType;
namespace BinaryPrimitives = Base::BinaryPrimitives;

LotWater::LotWater(std::optional<LotArray> array) : shape_(std::move(array)) {
    if (!shape_) return;
    const bool emptyZero = shape_->Element(0, 0)[0] == 0x00;
    for (int x = 0; x < LotWalls::Size; x++)
        for (int y = 0; y < LotWalls::Size; y++) {
            const auto value = shape_->Element(x, y)[0];
            tiles_[x * LotWalls::Size + y] = emptyZero && value == 0x00 ? NoWater : value;
        }
}

LotWater LotWater::Read(const IffFile& lot) {
    const auto* chunk = lot.Find(ResourceType::Parse("Arry"), 10);
    if (!chunk) return LotWater(std::nullopt);
    auto array = LotArray::Read(lot, *chunk);
    return array.Rows() == LotWalls::Size && array.Width() == LotWalls::Size && array.ElementSize() == 1
               ? LotWater(std::move(array))
               : LotWater(std::nullopt);
}

std::uint8_t LotWater::At(int x, int y) const { return InBounds(x, y) ? tiles_[x * LotWalls::Size + y] : NoWater; }

void LotWater::Set(int x, int y, std::uint8_t value) {
    if (InBounds(x, y)) tiles_[x * LotWalls::Size + y] = value;
}

bool LotWater::IsWater(int x, int y, int level) const {
    return level == 1 && InBounds(x, y) && tiles_[x * LotWalls::Size + y] != NoWater;
}

void LotWater::SetWater(int x, int y) {
    if (!InBounds(x, y) || At(x, y) != NoWater) return;
    Set(x, y, 0);
    const auto add = [this](int tx, int ty, int bits) { Set(tx, ty, static_cast<std::uint8_t>(At(tx, ty) | bits)); };
    if (IsWater(x - 1, y)) {
        add(x - 1, y, 8);
        add(x, y, 2);
    }
    if (IsWater(x, y - 1)) {
        add(x, y - 1, 4);
        add(x, y, 1);
    }
    if (IsWater(x + 1, y)) {
        add(x + 1, y, 2);
        add(x, y, 8);
    }
    if (IsWater(x, y + 1)) {
        add(x, y + 1, 1);
        add(x, y, 4);
    }
}

void LotWater::ClearWater(int x, int y) {
    if (!IsWater(x, y)) return;
    Set(x, y, NoWater);
    const auto keep = [this](int tx, int ty, int mask) { Set(tx, ty, static_cast<std::uint8_t>(At(tx, ty) & mask)); };
    if (IsWater(x - 1, y)) keep(x - 1, y, ~8);
    if (IsWater(x, y - 1)) keep(x, y - 1, ~4);
    if (IsWater(x + 1, y)) keep(x + 1, y, ~2);
    if (IsWater(x, y + 1)) keep(x, y + 1, ~1);
}

bool LotWater::InBounds(int x, int y) { return x >= 0 && x < LotWalls::Size && y >= 0 && y < LotWalls::Size; }

IffFile LotWater::WriteTo(const IffFile& lot) const {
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
    return lot.Find(type, 10) != nullptr ? lot.WithChunkDataResized(type, 10, std::move(body))
                                         : lot.WithAddedChunk(type, 10, std::move(body));
}

}  // namespace SimsEngine::World
