#include "SimsEngine/World/LotWalls.hpp"

#include <algorithm>
#include <string>
#include <utility>

#include "Base/BinaryPrimitives.hpp"
#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/World/LotSupport.hpp"

namespace SimsEngine::World {

using Formats::IffFile;
using Formats::LotArray;
using Formats::ResourceType;
using LotSupport::At;
using LotSupport::Slice;
using Simulation::LotGeometry;
namespace BinaryPrimitives = Base::BinaryPrimitives;

namespace {
bool AllZero(std::span<const std::uint8_t> bytes) {
    return std::all_of(bytes.begin(), bytes.end(), [](std::uint8_t value) { return value == 0; });
}

// checked((ushort)value)
std::uint16_t CheckedUInt16(int value) {
    if (value < 0 || value > 0xFFFF) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    return static_cast<std::uint16_t>(value);
}
}  // namespace

LotWalls::LotWalls(std::uint16_t chunkId, LotArray shape, std::uint16_t advancedChunkId,
                   std::optional<LotArray> advancedShape)
    : chunkId_(chunkId), advancedChunkId_(advancedChunkId), hasAdvanced_(advancedShape.has_value()),
      shape_(std::move(shape)), advancedShape_(std::move(advancedShape)) {}

bool LotWalls::HasAnySegment() const { return !AllZero(records_); }

std::uint16_t LotWalls::LegacyChunkId(int level) { return CheckedUInt16((level - 1) * 100 + 2); }

std::uint16_t LotWalls::AdvancedChunkId(int level) { return CheckedUInt16((level - 1) * 100 + 12); }

bool LotWalls::HasStoredArray(const IffFile& lot, int level) {
    return level >= 1 && level <= LotGeometry::MaxSupportedStories &&
           (lot.Find(ResourceType::Parse("Arry"), LegacyChunkId(level)) != nullptr ||
            lot.Find(ResourceType::Parse("Arry"), AdvancedChunkId(level)) != nullptr);
}

bool LotWalls::HasNonEmptyWalls(const IffFile& lot, int level) {
    if (!HasStoredArray(lot, level)) return false;
    const auto type = ResourceType::Parse("Arry");
    const std::pair<std::uint16_t, int> candidates[] = {{LegacyChunkId(level), RecordSize},
                                                        {AdvancedChunkId(level), AdvancedRecordSize}};
    for (const auto& [id, elemSize] : candidates) {
        const auto* chunk = lot.Find(type, id);
        if (!chunk) continue;
        const auto array = LotArray::Read(lot, *chunk);
        if (array.Rows() != Size || array.Width() != Size || array.ElementSize() != elemSize) continue;
        for (int x = 0; x < Size; x++)
            for (int y = 0; y < Size; y++)
                if ((array.Element(x, y)[0] & 0x3f) != 0) return true;
    }
    return false;
}

LotWalls LotWalls::Read(const IffFile& lot, int level) {
    if (level < 1 || level > LotGeometry::MaxSupportedStories)
        throw Base::ArgumentOutOfRangeException("Wall level must be between 1 and " +
                                                std::to_string(LotGeometry::MaxSupportedStories) + ".");

    const auto type = ResourceType::Parse("Arry");
    const auto id = LegacyChunkId(level);
    const auto advancedId = AdvancedChunkId(level);

    std::optional<LotArray> array;
    if (const auto* chunk = lot.Find(type, id)) {
        array = LotArray::Read(lot, *chunk);
        if (array->Rows() != Size || array->Width() != Size || array->ElementSize() != RecordSize)
            throw Base::InvalidDataException("Wall array " + std::to_string(id) + " is " + std::to_string(array->Rows()) +
                                             "x" + std::to_string(array->Width()) + " of " +
                                             std::to_string(array->ElementSize()) + "-byte records");
    }

    std::optional<LotArray> advancedArray;
    if (const auto* advancedChunk = lot.Find(type, advancedId)) {
        auto candidate = LotArray::Read(lot, *advancedChunk);
        if (candidate.Rows() == Size && candidate.Width() == Size && candidate.ElementSize() == AdvancedRecordSize)
            advancedArray = std::move(candidate);
    }

    if (!array && !advancedArray) {
        if (level >= 2) {
            const auto* templateChunk = lot.Find(type, 2);
            if (!templateChunk) templateChunk = lot.Find(type, 1);
            auto templateShape = templateChunk ? LotArray::Read(lot, *templateChunk)
                                               : LotArray::CreateEmpty(Size, Size, RecordSize);
            if (templateShape.OldLayout() || templateShape.Rows() != Size || templateShape.Width() != Size)
                templateShape = LotArray::CreateEmpty(Size, Size, RecordSize);
            LotWalls empty(id, std::move(templateShape), advancedId, std::nullopt);
            empty.level_ = level;
            return empty;
        }
        throw Base::InvalidDataException("The lot has no wall array for level " + std::to_string(level));
    }

    LotWalls walls(id, array ? *array : *advancedArray, advancedId, advancedArray);
    walls.level_ = level;
    for (int x = 0; x < Size; x++)
        for (int y = 0; y < Size; y++) {
            const int cellIdx = x * Size + y;
            const int recOffset = cellIdx * RecordSize;
            if (array) {
                const auto element = array->Element(x, y);
                std::copy(element.begin(), element.end(), walls.records_.begin() + recOffset);
            }

            if (advancedArray) {
                const auto adv = advancedArray->Element(x, y);
                walls.advancedFlags_[cellIdx] = adv[1];
                walls.styles0_[cellIdx] = BinaryPrimitives::ReadUInt16LittleEndian(adv.subspan(2, 2));
                walls.styles1_[cellIdx] = BinaryPrimitives::ReadUInt16LittleEndian(adv.subspan(4, 2));
                for (int p = 0; p < 4; p++)
                    walls.patterns_[cellIdx * 4 + p] = BinaryPrimitives::ReadUInt16LittleEndian(adv.subspan(6 + p * 2, 2));
                if (!array) {
                    walls.records_[recOffset] = adv[0];
                    walls.records_[recOffset + 1] = adv[1];
                    walls.records_[recOffset + 2] = static_cast<std::uint8_t>(walls.styles0_[cellIdx]);
                    walls.records_[recOffset + 3] = static_cast<std::uint8_t>(walls.styles1_[cellIdx]);
                    for (int p = 0; p < 4; p++)
                        walls.records_[recOffset + 4 + p] = static_cast<std::uint8_t>(walls.patterns_[cellIdx * 4 + p]);
                }
            } else {
                walls.styles0_[cellIdx] = walls.records_[recOffset + 2];
                walls.styles1_[cellIdx] = walls.records_[recOffset + 3];
                for (int p = 0; p < 4; p++)
                    walls.patterns_[cellIdx * 4 + p] = walls.records_[recOffset + 4 + p];
            }
        }
    walls.initialRecords_ = walls.records_;
    return walls;
}

std::span<std::uint8_t> LotWalls::At(int x, int y) {
    return Slice(std::span<std::uint8_t>(records_), (x * Size + y) * RecordSize, RecordSize);
}

std::uint16_t LotWalls::GetStyle(int x, int y, int side) {
    if (side != 0 && side != 1) throw Base::ArgumentOutOfRangeException("side");
    const int cellIdx = x * Size + y;
    const int recOffset = cellIdx * RecordSize;
    const int byteIdx = recOffset + (side == 0 ? 2 : 3);
    auto& styleArray = side == 0 ? styles0_ : styles1_;
    if (LotSupport::At(records_, byteIdx) != initialRecords_[byteIdx]) {
        styleArray[cellIdx] = records_[byteIdx];
        initialRecords_[byteIdx] = records_[byteIdx];
    }
    return LotSupport::At(styleArray, cellIdx);
}

void LotWalls::SetStyle(int x, int y, int side, std::uint16_t value) {
    if (side != 0 && side != 1) throw Base::ArgumentOutOfRangeException("side");
    const int cellIdx = x * Size + y;
    const int byteIdx = cellIdx * RecordSize + (side == 0 ? 2 : 3);
    LotSupport::At(side == 0 ? styles0_ : styles1_, cellIdx) = value;
    const auto low = static_cast<std::uint8_t>(value);
    records_[byteIdx] = low;
    initialRecords_[byteIdx] = low;
}

std::uint16_t LotWalls::GetPattern(int x, int y, int slot) {
    if (slot < 4 || slot > 7) throw Base::ArgumentOutOfRangeException("slot");
    const int cellIdx = x * Size + y;
    const int byteIdx = cellIdx * RecordSize + slot;
    const int patIdx = cellIdx * 4 + (slot - 4);
    if (LotSupport::At(records_, byteIdx) != initialRecords_[byteIdx]) {
        patterns_[patIdx] = records_[byteIdx];
        initialRecords_[byteIdx] = records_[byteIdx];
    }
    return LotSupport::At(patterns_, patIdx);
}

void LotWalls::SetPattern(int x, int y, int slot, std::uint16_t value) {
    if (slot < 4 || slot > 7) throw Base::ArgumentOutOfRangeException("slot");
    const int cellIdx = x * Size + y;
    const int byteIdx = cellIdx * RecordSize + slot;
    LotSupport::At(patterns_, cellIdx * 4 + (slot - 4)) = value;
    const auto low = static_cast<std::uint8_t>(value);
    records_[byteIdx] = low;
    initialRecords_[byteIdx] = low;
}

void LotWalls::SyncFromRawRecords() {
    for (int cellIdx = 0; cellIdx < Size * Size; cellIdx++) {
        const int recOffset = cellIdx * RecordSize;
        const auto curSeg = records_[recOffset];
        const auto initSeg = initialRecords_[recOffset];
        if ((curSeg & 4) == 0 && (initSeg & 4) != 0 && records_[recOffset + 7] == 0) patterns_[cellIdx * 4 + 3] = 0;
        if ((curSeg & 8) == 0 && (initSeg & 8) != 0 && records_[recOffset + 6] == 0) patterns_[cellIdx * 4 + 2] = 0;

        if (curSeg == 0 && initSeg != 0 &&
            AllZero(std::span<const std::uint8_t>(records_).subspan(recOffset, RecordSize))) {
            advancedFlags_[cellIdx] = 0;
            styles0_[cellIdx] = 0;
            styles1_[cellIdx] = 0;
            for (int p = 0; p < 4; p++) patterns_[cellIdx * 4 + p] = 0;
            continue;
        }

        if (records_[recOffset + 2] != initialRecords_[recOffset + 2]) styles0_[cellIdx] = records_[recOffset + 2];
        if (records_[recOffset + 3] != initialRecords_[recOffset + 3]) styles1_[cellIdx] = records_[recOffset + 3];
        for (int p = 0; p < 4; p++) {
            if (records_[recOffset + 4 + p] != initialRecords_[recOffset + 4 + p])
                patterns_[cellIdx * 4 + p] = records_[recOffset + 4 + p];
        }
    }
}

IffFile LotWalls::WriteTo(const IffFile& lot) {
    SyncFromRawRecords();
    const auto type = ResourceType::Parse("Arry");
    auto baseBody = shape_.ToChunkData(records_, RecordSize);
    auto updated = lot.Find(type, chunkId_) != nullptr ? lot.WithChunkDataResized(type, chunkId_, std::move(baseBody))
                                                       : lot.WithAddedChunk(type, chunkId_, std::move(baseBody));

    const auto wide = [](std::uint16_t value) { return value > 0xFF; };
    const bool writeAdvanced = hasAdvanced_ || std::any_of(styles0_.begin(), styles0_.end(), wide) ||
                               std::any_of(styles1_.begin(), styles1_.end(), wide) ||
                               std::any_of(patterns_.begin(), patterns_.end(), wide);
    if (writeAdvanced) {
        Base::Bytes advData(Size * Size * AdvancedRecordSize);
        const std::span<std::uint8_t> adv(advData);
        for (int cellIdx = 0; cellIdx < Size * Size; cellIdx++) {
            const int recOffset = cellIdx * RecordSize;
            const int advOffset = cellIdx * AdvancedRecordSize;
            advData[advOffset] = records_[recOffset];
            advData[advOffset + 1] = hasAdvanced_ ? advancedFlags_[cellIdx] : records_[recOffset + 1];
            BinaryPrimitives::WriteUInt16LittleEndian(adv.subspan(advOffset + 2, 2), styles0_[cellIdx]);
            BinaryPrimitives::WriteUInt16LittleEndian(adv.subspan(advOffset + 4, 2), styles1_[cellIdx]);
            for (int p = 0; p < 4; p++)
                BinaryPrimitives::WriteUInt16LittleEndian(adv.subspan(advOffset + 6 + p * 2, 2), patterns_[cellIdx * 4 + p]);
        }
        auto advBody = (advancedShape_ ? *advancedShape_ : shape_).ToChunkData(advData, AdvancedRecordSize);
        updated = updated.Find(type, advancedChunkId_) != nullptr
                      ? updated.WithChunkDataResized(type, advancedChunkId_, std::move(advBody))
                      : updated.WithAddedChunk(type, advancedChunkId_, std::move(advBody));
    }

    initialRecords_ = records_;
    return updated;
}

}  // namespace SimsEngine::World
