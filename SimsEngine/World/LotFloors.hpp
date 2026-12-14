#pragma once

#include <cstdint>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/LotArray.hpp"

namespace SimsEngine::World {

class LotFloors {
public:
    static constexpr int Size = 64;

    int Level() const { return level_; }
    bool HasAnyPattern() const;

    static std::uint16_t LegacyChunkId(int level);
    static std::uint16_t AdvancedChunkId(int level);
    static bool HasStoredArray(const Formats::IffFile& lot, int level);
    static bool HasNonEmptyFloor(const Formats::IffFile& lot, int level);
    static LotFloors Read(const Formats::IffFile& lot, int level);

    // this[x, y]
    std::uint16_t At(int x, int y) const;
    void Set(int x, int y, std::uint16_t value);

    Formats::IffFile WriteTo(const Formats::IffFile& lot) const;

private:
    LotFloors(std::uint16_t chunkId, Formats::LotArray shape) : chunkId_(chunkId), shape_(std::move(shape)) {}

    std::vector<std::uint16_t> patterns_ = std::vector<std::uint16_t>(Size * Size);
    std::uint16_t chunkId_;
    Formats::LotArray shape_;
    int level_ = 0;
};

}  // namespace SimsEngine::World
