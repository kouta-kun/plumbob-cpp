#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/LotArray.hpp"

namespace SimsEngine::World {

// Arry (L-1)*100+2 8-byte record: [0] segment mask (0x01 -x, 0x02 -y, 0x04 +x, 0x08 +y, 0x10/0x20 diag), [2..3] styles, [4..7] patterns.
// Arry (L-1)*100+12 14-byte record: [0] segment mask, [1] flags, [2..3] style0 (uint16), [4..5] style1 (uint16), [6..13] patterns (4x uint16).
class LotWalls {
public:
    static constexpr int Size = 64;
    static constexpr int RecordSize = 8;
    static constexpr int AdvancedRecordSize = 14;

    int Level() const { return level_; }
    bool HasAnySegment() const;

    static std::uint16_t LegacyChunkId(int level);
    static std::uint16_t AdvancedChunkId(int level);
    static bool HasStoredArray(const Formats::IffFile& lot, int level);
    static bool HasNonEmptyWalls(const Formats::IffFile& lot, int level);
    static LotWalls Read(const Formats::IffFile& lot, int level);

    // this[x, y]: the raw record, writable.
    std::span<std::uint8_t> At(int x, int y);

    std::uint16_t GetStyle(int x, int y, int side);
    void SetStyle(int x, int y, int side, std::uint16_t value);
    std::uint16_t GetPattern(int x, int y, int slot);
    void SetPattern(int x, int y, int slot, std::uint16_t value);
    Formats::IffFile WriteTo(const Formats::IffFile& lot);

private:
    LotWalls(std::uint16_t chunkId, Formats::LotArray shape, std::uint16_t advancedChunkId,
             std::optional<Formats::LotArray> advancedShape);
    void SyncFromRawRecords();

    std::vector<std::uint8_t> records_ = std::vector<std::uint8_t>(Size * Size * RecordSize);
    std::vector<std::uint8_t> initialRecords_ = std::vector<std::uint8_t>(Size * Size * RecordSize);
    std::vector<std::uint8_t> advancedFlags_ = std::vector<std::uint8_t>(Size * Size);
    std::vector<std::uint16_t> styles0_ = std::vector<std::uint16_t>(Size * Size);
    std::vector<std::uint16_t> styles1_ = std::vector<std::uint16_t>(Size * Size);
    std::vector<std::uint16_t> patterns_ = std::vector<std::uint16_t>(Size * Size * 4);
    std::uint16_t chunkId_;
    std::uint16_t advancedChunkId_;
    bool hasAdvanced_;
    Formats::LotArray shape_;
    std::optional<Formats::LotArray> advancedShape_;
    int level_ = 0;
};

}  // namespace SimsEngine::World
