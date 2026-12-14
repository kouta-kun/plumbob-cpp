#pragma once

#include <cstdint>
#include <optional>

#include "Base/Memory.hpp"
#include "SimsEngine/Formats/IffFile.hpp"

namespace SimsEngine::Formats {

class LotArray {
public:
    bool OldLayout() const { return oldLayout_; }
    std::int16_t Field0() const { return field0_; }
    std::int16_t Field1() const { return field1_; }
    int Rows() const { return rows_; }
    int Width() const { return width_; }
    int ElementSize() const { return elementSize_; }
    bool RunLengthCoded() const { return runLengthCoded_; }
    Base::Bytes& Data() { return data_; }
    const Base::Bytes& Data() const { return data_; }

    static LotArray CreateEmpty(int rows, int width, int elementSize);
    Base::ByteSpan Element(int row, int column) const;
    static LotArray Read(const IffFile& file, const IffChunk& chunk);
    Base::Bytes ToChunkData(Base::ByteSpan data, std::optional<int> elementSize = std::nullopt) const;

private:
    LotArray(bool oldLayout, std::int16_t field0, std::int16_t field1, int rows, int width, int elementSize, bool coded,
             Base::Bytes data)
        : oldLayout_(oldLayout), field0_(field0), field1_(field1), rows_(rows), width_(width), elementSize_(elementSize),
          runLengthCoded_(coded), data_(std::move(data)) {}
    static int Size(const ResourceReader& reader, int rows, int width, int elementSize);

    bool oldLayout_;
    std::int16_t field0_;
    std::int16_t field1_;
    int rows_;
    int width_;
    int elementSize_;
    bool runLengthCoded_;
    Base::Bytes data_;
};

}  // namespace SimsEngine::Formats
