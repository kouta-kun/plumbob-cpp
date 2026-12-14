#include "SimsEngine/World/LotFloors.hpp"

#include <algorithm>
#include <string>

#include "Base/BinaryPrimitives.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/World/LotSupport.hpp"

namespace SimsEngine::World {

using Formats::IffFile;
using Formats::LotArray;
using Formats::ResourceType;
using Simulation::LotGeometry;
namespace BinaryPrimitives = Base::BinaryPrimitives;

namespace {
// checked((ushort)value)
std::uint16_t CheckedUInt16(int value) {
    if (value < 0 || value > 0xFFFF) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<std::uint16_t>(value);
}
}  // namespace

bool LotFloors::HasAnyPattern() const {
    return std::any_of(patterns_.begin(), patterns_.end(), [](std::uint16_t pattern) { return pattern != 0; });
}

std::uint16_t LotFloors::LegacyChunkId(int level) { return CheckedUInt16((level - 1) * 100 + 1); }

std::uint16_t LotFloors::AdvancedChunkId(int level) { return CheckedUInt16((level - 1) * 100 + 11); }

bool LotFloors::HasStoredArray(const IffFile& lot, int level) {
    return level >= 1 && level <= LotGeometry::MaxSupportedStories &&
           (lot.Find(ResourceType::Parse("Arry"), AdvancedChunkId(level)) != nullptr ||
            lot.Find(ResourceType::Parse("Arry"), LegacyChunkId(level)) != nullptr);
}

bool LotFloors::HasNonEmptyFloor(const IffFile& lot, int level) {
    if (!HasStoredArray(lot, level)) return false;
    const auto type = ResourceType::Parse("Arry");
    for (const auto id : {AdvancedChunkId(level), LegacyChunkId(level)}) {
        const auto* chunk = lot.Find(type, id);
        if (!chunk) continue;
        const auto array = LotArray::Read(lot, *chunk);
        if (array.Rows() != Size || array.Width() != Size || (array.ElementSize() != 1 && array.ElementSize() != 2))
            continue;
        return std::any_of(array.Data().begin(), array.Data().end(), [](std::uint8_t value) { return value != 0; });
    }
    return false;
}

LotFloors LotFloors::Read(const IffFile& lot, int level) {
    if (level < 1 || level > LotGeometry::MaxSupportedStories)
        throw Base::ArgumentOutOfRangeException("Floor level must be between 1 and " +
                                                std::to_string(LotGeometry::MaxSupportedStories) + ".");

    const auto arryType = ResourceType::Parse("Arry");
    const auto legacyId = LegacyChunkId(level);
    const auto advancedId = AdvancedChunkId(level);
    for (const auto id : {advancedId, legacyId}) {
        const auto* chunk = lot.Find(arryType, id);
        if (!chunk) continue;
        const auto array = LotArray::Read(lot, *chunk);
        if (array.Rows() != Size || array.Width() != Size || (array.ElementSize() != 1 && array.ElementSize() != 2))
            continue;
        LotFloors floors(id, array);
        floors.level_ = level;
        for (int x = 0; x < Size; x++)
            for (int y = 0; y < Size; y++) {
                const auto element = array.Element(x, y);
                floors.patterns_[x * Size + y] =
                    array.ElementSize() == 2 ? BinaryPrimitives::ReadUInt16LittleEndian(element) : element[0];
            }
        return floors;
    }

    if (level >= 2) {
        const auto* templateChunk = lot.Find(arryType, 1);
        if (!templateChunk) templateChunk = lot.Find(arryType, 11);
        if (!templateChunk) templateChunk = lot.Find(arryType, 2);
        auto templateShape = templateChunk ? LotArray::Read(lot, *templateChunk) : LotArray::CreateEmpty(Size, Size, 1);
        if (templateShape.OldLayout() || templateShape.Rows() != Size || templateShape.Width() != Size)
            templateShape = LotArray::CreateEmpty(Size, Size, 1);
        LotFloors floors(legacyId, std::move(templateShape));
        floors.level_ = level;
        return floors;
    }

    throw Base::InvalidDataException("The lot has no floor array for level " + std::to_string(level));
}

std::uint16_t LotFloors::At(int x, int y) const { return LotSupport::At(patterns_, x * Size + y); }

void LotFloors::Set(int x, int y, std::uint16_t value) { LotSupport::At(patterns_, x * Size + y) = value; }

IffFile LotFloors::WriteTo(const IffFile& lot) const {
    const int elementSize =
        shape_.ElementSize() == 2 ||
                std::any_of(patterns_.begin(), patterns_.end(), [](std::uint16_t pattern) { return pattern > 0xFF; })
            ? 2
            : 1;
    const auto targetId = elementSize == 2 ? AdvancedChunkId(level_) : chunkId_;
    Base::Bytes data(Size * Size * elementSize);
    for (std::size_t index = 0; index < patterns_.size(); index++) {
        if (elementSize == 2)
            BinaryPrimitives::WriteUInt16LittleEndian(std::span<std::uint8_t>(data).subspan(index * 2), patterns_[index]);
        else
            data[index] = static_cast<std::uint8_t>(patterns_[index]);
    }
    const auto type = ResourceType::Parse("Arry");
    auto body = shape_.ToChunkData(data, elementSize);
    return lot.Find(type, targetId) != nullptr ? lot.WithChunkDataResized(type, targetId, std::move(body))
                                               : lot.WithAddedChunk(type, targetId, std::move(body));
}

}  // namespace SimsEngine::World
