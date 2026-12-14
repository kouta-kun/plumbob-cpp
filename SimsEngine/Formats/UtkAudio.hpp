#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "Base/Memory.hpp"
#include "SimsEngine/Formats/XaAudio.hpp"

namespace SimsEngine::Formats {

class UtkAudio {
private:
    static const std::array<float, 64> RcTable;
    static const std::array<std::array<std::uint8_t, 256>, 2> Codebooks;

    struct Command {
        int NextModel;
        int CodeSize;
        float PulseValue;
    };

    static const std::array<Command, 29> Commands;
    static const std::array<std::uint8_t, 8> Bitmasks;

    class BitReader {
    public:
        BitReader(Base::Bytes buffer, int offset) : buffer_(std::move(buffer)), pos(offset) {}

        void InitBits();
        std::uint8_t PeekBits(int count) const;
        std::uint8_t ReadBits(int count);
        void ConsumeBits(int count) { ReadBits(count); }
        bool HasMoreBytes() const { return pos < Length() || bitsCount > 0; }

    private:
        int Length() const { return static_cast<int>(buffer_.size()); }

        Base::Bytes buffer_;
        int pos;
        std::uint32_t bitsValue = 0;
        int bitsCount = 0;
    };

public:
    static bool IsUtk(Base::ByteSpan data);
    static Base::Bytes DecodeToWav(Base::ByteSpan data);
    static DecodedAudio Decode(Base::ByteSpan data);

private:
    static void DecodeExcitation(BitReader& br, bool useMultipulse, std::span<float> outBuf, int start, int stride);
    static void InterpolateRest(std::span<float> excitation, int start);
    static void RcToLpc(std::span<const float> rcData, std::span<float> lpc);
    static void LpSynthesisFilter(std::span<float> samples, int offset, int blocks, std::span<const float> rcData,
                                  std::span<float> synthHistory);
};

}  // namespace SimsEngine::Formats
