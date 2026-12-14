#include "SimsEngine/World/LotTerrain.hpp"

#include <string>

#include "SimsEngine/World/LotSupport.hpp"
#include "SimsEngine/World/LotWalls.hpp"

namespace SimsEngine::World {

using Formats::IffFile;
using Formats::LotArray;
using Formats::ResourceType;

LotTerrain LotTerrain::Read(const IffFile& lot) {
    const auto* chunk = lot.Find(ResourceType::Parse("Arry"), 0);
    if (!chunk) throw Base::InvalidDataException("The lot has no terrain array");
    auto array = LotArray::Read(lot, *chunk);
    if (array.Rows() != LotWalls::Size || array.Width() != LotWalls::Size || array.ElementSize() != 4)
        throw Base::InvalidDataException("Terrain array is " + std::to_string(array.Rows()) + "x" +
                                         std::to_string(array.Width()) + " of " + std::to_string(array.ElementSize()) +
                                         "-byte tiles");
    return LotTerrain(std::move(array));
}

Base::ByteSpan LotTerrain::Corners(int x, int y) const {
    return LotSupport::Slice(Base::ByteSpan(data_), (x * array_.Width() + y) * 4, 4);
}

std::uint8_t LotTerrain::ReferenceHeight(int x, int y) const { return Corners(x, y)[1]; }

bool LotTerrain::EditableTile(int x, int y) const {
    return x >= 1 && x <= LotWalls::Size - 2 && y >= 1 && y <= LotWalls::Size - 2;
}

bool LotTerrain::IsFlatAt(int x, int y, std::uint8_t reference) const {
    for (const auto corner : Corners(x, y))
        if (corner != reference) return false;
    return true;
}

std::uint8_t LotTerrain::Height(int x, int y) const { return Corners(x, y)[1]; }

void LotTerrain::SetHeight(int x, int y, std::uint8_t height) {
    const auto put = [&](int tileX, int tileY, int corner) {
        if (static_cast<std::uint32_t>(tileX) < static_cast<std::uint32_t>(array_.Rows()) &&
            static_cast<std::uint32_t>(tileY) < static_cast<std::uint32_t>(array_.Width()))
            data_[(tileX * array_.Width() + tileY) * 4 + corner] = height;
    };
    put(x, y, 1);
    put(x - 1, y, 2);
    put(x, y - 1, 0);
    put(x - 1, y - 1, 3);
}

IffFile LotTerrain::WriteTo(const IffFile& lot) const {
    const auto type = ResourceType::Parse("Arry");
    return lot.WithChunkDataResized(type, 0, array_.ToChunkData(data_));
}

}  // namespace SimsEngine::World
