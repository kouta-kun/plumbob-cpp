#include "SimsEngine/World/LotGrass.hpp"

#include <algorithm>
#include <utility>

#include "Base/BinaryPrimitives.hpp"
#include "SimsEngine/World/LotSupport.hpp"

namespace SimsEngine::World {

using Formats::IffFile;
using Formats::LotArray;
using Formats::ResourceType;
namespace BinaryPrimitives = Base::BinaryPrimitives;

LotGrass::LotGrass(std::optional<LotArray> array) : shape_(std::move(array)) {
    if (!shape_) return;
    for (int x = 0; x < LotWalls::Size; x++)
        for (int y = 0; y < LotWalls::Size; y++) raw_[x * LotWalls::Size + y] = shape_->Element(x, y)[0];
}

LotGrass LotGrass::Read(const IffFile& lot) {
    const auto* chunk = lot.Find(ResourceType::Parse("Arry"), 6);
    if (!chunk) return LotGrass(std::nullopt);
    auto array = LotArray::Read(lot, *chunk);
    return array.Rows() == LotWalls::Size && array.Width() == LotWalls::Size && array.ElementSize() >= 1 &&
                   !array.OldLayout()
               ? LotGrass(std::move(array))
               : LotGrass(std::nullopt);
}

int LotGrass::At(int x, int y) const {
    return 127 - static_cast<std::int8_t>(LotSupport::At(raw_, x * LotWalls::Size + y));
}

void LotGrass::Set(int x, int y, int value) {
    LotSupport::At(raw_, x * LotWalls::Size + y) =
        static_cast<std::uint8_t>(static_cast<std::int8_t>(127 - std::clamp(value, 0, 255)));
}

IffFile LotGrass::WriteTo(const IffFile& lot) const {
    const int elementSize = shape_ ? shape_->ElementSize() : 1;
    const int count = static_cast<int>(raw_.size());
    Base::Bytes data(raw_.size() * elementSize);
    for (int index = 0; index < count; index++) data[index * elementSize] = raw_[index];
    if (shape_ && elementSize > 1)
        for (int index = 0; index < count; index++) {
            const auto rest = shape_->Element(index / LotWalls::Size, index % LotWalls::Size).subspan(1);
            std::copy(rest.begin(), rest.end(), data.begin() + (index * elementSize + 1));
        }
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
    return lot.Find(type, 6) != nullptr ? lot.WithChunkDataResized(type, 6, std::move(body))
                                        : lot.WithAddedChunk(type, 6, std::move(body));
}

}  // namespace SimsEngine::World
