#pragma once

#include <cstdint>

#include "Base/Memory.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/LotArray.hpp"

namespace SimsEngine::World {

class LotTerrain {
public:
    static LotTerrain Read(const Formats::IffFile& lot);

    // Valid until the next Restore.
    Base::ByteSpan Corners(int x, int y) const;
    std::uint8_t ReferenceHeight(int x, int y) const;
    bool EditableTile(int x, int y) const;
    bool IsFlatAt(int x, int y, std::uint8_t reference) const;
    std::uint8_t Height(int x, int y) const;
    void SetHeight(int x, int y, std::uint8_t height);
    Base::Bytes Snapshot() const { return data_; }
    void Restore(const Base::Bytes& snapshot) { data_ = snapshot; }
    Formats::IffFile WriteTo(const Formats::IffFile& lot) const;

private:
    explicit LotTerrain(Formats::LotArray array) : array_(std::move(array)), data_(array_.Data()) {}

    Formats::LotArray array_;
    Base::Bytes data_;
};

}  // namespace SimsEngine::World
