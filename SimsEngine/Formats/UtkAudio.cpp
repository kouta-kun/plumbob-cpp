#include "Base/FloatClass.hpp"
#include "SimsEngine/Formats/UtkAudio.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

namespace {
// (int)double as .NET 9 does it: NaN is 0 and out of range saturates.
int ToInt32(double value) {
    if (Base::IsNaN(value)) return 0;
    if (value >= 2147483647.0) return std::numeric_limits<int>::max();
    if (value <= -2147483648.0) return std::numeric_limits<int>::min();
    return static_cast<int>(value);
}
}  // namespace

const std::array<float, 64> UtkAudio::RcTable = {
    +0.000000f, -0.996776f, -0.990327f, -0.983879f,
    -0.977431f, -0.970982f, -0.964534f, -0.958085f,
    -0.951637f, -0.930754f, -0.904960f, -0.879167f,
    -0.853373f, -0.827579f, -0.801786f, -0.775992f,
    -0.750198f, -0.724405f, -0.698611f, -0.670635f,
    -0.619048f, -0.567460f, -0.515873f, -0.464286f,
    -0.412698f, -0.361111f, -0.309524f, -0.257937f,
    -0.206349f, -0.154762f, -0.103175f, -0.051587f,
    +0.000000f, +0.051587f, +0.103175f, +0.154762f,
    +0.206349f, +0.257937f, +0.309524f, +0.361111f,
    +0.412698f, +0.464286f, +0.515873f, +0.567460f,
    +0.619048f, +0.670635f, +0.698611f, +0.724405f,
    +0.750198f, +0.775992f, +0.801786f, +0.827579f,
    +0.853373f, +0.879167f, +0.904960f, +0.930754f,
    +0.951637f, +0.958085f, +0.964534f, +0.970982f,
    +0.977431f, +0.983879f, +0.990327f, +0.996776f
};

const std::array<std::array<std::uint8_t, 256>, 2> UtkAudio::Codebooks = {{
    {{
        4,  6,  5,  9,  4,  6,  5, 13,  4,  6,  5, 10,  4,  6,  5, 17,
        4,  6,  5,  9,  4,  6,  5, 14,  4,  6,  5, 10,  4,  6,  5, 21,
        4,  6,  5,  9,  4,  6,  5, 13,  4,  6,  5, 10,  4,  6,  5, 18,
        4,  6,  5,  9,  4,  6,  5, 14,  4,  6,  5, 10,  4,  6,  5, 25,
        4,  6,  5,  9,  4,  6,  5, 13,  4,  6,  5, 10,  4,  6,  5, 17,
        4,  6,  5,  9,  4,  6,  5, 14,  4,  6,  5, 10,  4,  6,  5, 22,
        4,  6,  5,  9,  4,  6,  5, 13,  4,  6,  5, 10,  4,  6,  5, 18,
        4,  6,  5,  9,  4,  6,  5, 14,  4,  6,  5, 10,  4,  6,  5,  0,
        4,  6,  5,  9,  4,  6,  5, 13,  4,  6,  5, 10,  4,  6,  5, 17,
        4,  6,  5,  9,  4,  6,  5, 14,  4,  6,  5, 10,  4,  6,  5, 21,
        4,  6,  5,  9,  4,  6,  5, 13,  4,  6,  5, 10,  4,  6,  5, 18,
        4,  6,  5,  9,  4,  6,  5, 14,  4,  6,  5, 10,  4,  6,  5, 26,
        4,  6,  5,  9,  4,  6,  5, 13,  4,  6,  5, 10,  4,  6,  5, 17,
        4,  6,  5,  9,  4,  6,  5, 14,  4,  6,  5, 10,  4,  6,  5, 22,
        4,  6,  5,  9,  4,  6,  5, 13,  4,  6,  5, 10,  4,  6,  5, 18,
        4,  6,  5,  9,  4,  6,  5, 14,  4,  6,  5, 10,  4,  6,  5,  2
    }},
    {{
        4, 11,  7, 15,  4, 12,  8, 19,  4, 11,  7, 16,  4, 12,  8, 23,
        4, 11,  7, 15,  4, 12,  8, 20,  4, 11,  7, 16,  4, 12,  8, 27,
        4, 11,  7, 15,  4, 12,  8, 19,  4, 11,  7, 16,  4, 12,  8, 24,
        4, 11,  7, 15,  4, 12,  8, 20,  4, 11,  7, 16,  4, 12,  8,  1,
        4, 11,  7, 15,  4, 12,  8, 19,  4, 11,  7, 16,  4, 12,  8, 23,
        4, 11,  7, 15,  4, 12,  8, 20,  4, 11,  7, 16,  4, 12,  8, 28,
        4, 11,  7, 15,  4, 12,  8, 19,  4, 11,  7, 16,  4, 12,  8, 24,
        4, 11,  7, 15,  4, 12,  8, 20,  4, 11,  7, 16,  4, 12,  8,  3,
        4, 11,  7, 15,  4, 12,  8, 19,  4, 11,  7, 16,  4, 12,  8, 23,
        4, 11,  7, 15,  4, 12,  8, 20,  4, 11,  7, 16,  4, 12,  8, 27,
        4, 11,  7, 15,  4, 12,  8, 19,  4, 11,  7, 16,  4, 12,  8, 24,
        4, 11,  7, 15,  4, 12,  8, 20,  4, 11,  7, 16,  4, 12,  8,  1,
        4, 11,  7, 15,  4, 12,  8, 19,  4, 11,  7, 16,  4, 12,  8, 23,
        4, 11,  7, 15,  4, 12,  8, 20,  4, 11,  7, 16,  4, 12,  8, 28,
        4, 11,  7, 15,  4, 12,  8, 19,  4, 11,  7, 16,  4, 12,  8, 24,
        4, 11,  7, 15,  4, 12,  8, 20,  4, 11,  7, 16,  4, 12,  8,  3
    }},
}};

const std::array<UtkAudio::Command, 29> UtkAudio::Commands = {{
    {1, 8,  0.0f},
    {1, 7,  0.0f},
    {0, 8,  0.0f},
    {0, 7,  0.0f},
    {0, 2,  0.0f},
    {0, 2, -1.0f},
    {0, 2, +1.0f},
    {0, 3, -1.0f},
    {0, 3, +1.0f},
    {1, 4, -2.0f},
    {1, 4, +2.0f},
    {1, 3, -2.0f},
    {1, 3, +2.0f},
    {1, 5, -3.0f},
    {1, 5, +3.0f},
    {1, 4, -3.0f},
    {1, 4, +3.0f},
    {1, 6, -4.0f},
    {1, 6, +4.0f},
    {1, 5, -4.0f},
    {1, 5, +4.0f},
    {1, 7, -5.0f},
    {1, 7, +5.0f},
    {1, 6, -5.0f},
    {1, 6, +5.0f},
    {1, 8, -6.0f},
    {1, 8, +6.0f},
    {1, 7, -6.0f},
    {1, 7, +6.0f},
}};

const std::array<std::uint8_t, 8> UtkAudio::Bitmasks = {0x01, 0x03, 0x07, 0x0F, 0x1F, 0x3F, 0x7F, 0xFF};

void UtkAudio::BitReader::InitBits() {
    if (bitsCount == 0) {
        if (pos >= Length()) throw Base::EndOfStreamException("Unexpected end of UTK bitstream");
        bitsValue = buffer_[pos++];
        bitsCount = 8;
    }
}

std::uint8_t UtkAudio::BitReader::PeekBits(int count) const {
    const std::uint8_t mask = Bitmasks[count - 1];
    return static_cast<std::uint8_t>(bitsValue & mask);
}

std::uint8_t UtkAudio::BitReader::ReadBits(int count) {
    if (bitsCount < count && pos < Length()) {
        bitsValue |= static_cast<std::uint32_t>(buffer_[pos++]) << bitsCount;
        bitsCount += 8;
    }
    if (bitsCount < count) throw Base::EndOfStreamException("Unexpected end of UTK bitstream");

    const std::uint8_t mask = Bitmasks[count - 1];
    const auto ret = static_cast<std::uint8_t>(bitsValue & mask);
    bitsValue >>= count;
    bitsCount -= count;

    if (bitsCount < 8 && pos < Length()) {
        bitsValue |= static_cast<std::uint32_t>(buffer_[pos++]) << bitsCount;
        bitsCount += 8;
    }

    return ret;
}

bool UtkAudio::IsUtk(Base::ByteSpan data) {
    if (data.size() < 32) return false;
    return data[0] == 'U' && data[1] == 'T' && data[2] == 'M' && data[3] == '0';
}

Base::Bytes UtkAudio::DecodeToWav(Base::ByteSpan data) { return Decode(data).WavBytes; }

DecodedAudio UtkAudio::Decode(Base::ByteSpan data) {
    if (!IsUtk(data)) throw Base::ArgumentException("Invalid UTK / UTM0 header magic");
    if (data.size() <= 0x20) throw Base::ArgumentException("Truncated UTK / UTM0 payload");

    const std::uint32_t pcmBytes = BinaryPrimitives::ReadUInt32LittleEndian(data.subspan(4, 4));
    std::uint16_t channels = BinaryPrimitives::ReadUInt16LittleEndian(data.subspan(14, 2));
    std::uint32_t sampleRate = BinaryPrimitives::ReadUInt32LittleEndian(data.subspan(16, 4));

    if (sampleRate == 0) sampleRate = 22050;
    if (channels == 0) channels = 1;

    BitReader br(Base::Bytes(data.begin(), data.end()), 0x20);
    br.InitBits();

    const bool reducedBandwidth = br.ReadBits(1) == 1;
    const int baseThre = br.ReadBits(4);
    const int baseGain = br.ReadBits(4);
    const int baseMult = br.ReadBits(6);

    const int multipulseThreshold = 32 - baseThre;
    std::array<float, 64> fixedGains{};
    fixedGains[0] = 8.0f * static_cast<float>(1 + baseGain);
    const float multiplier = 1.04f + static_cast<float>(baseMult) * 0.001f;
    for (int i = 1; i < 64; i++) fixedGains[i] = fixedGains[i - 1] * multiplier;

    std::array<float, 12> rcData{};
    std::array<float, 12> synthHistory{};
    std::array<float, 324 + 432> subframes{};  // Indices 0..323 store the adaptive codebook; 324..755 store speech samples.

    const int targetSamples =
        pcmBytes > 0 ? static_cast<int>(std::min(
                           pcmBytes / 2, static_cast<std::uint32_t>(std::numeric_limits<int>::max() / 2)))
                     : 22050;
    std::vector<std::int16_t> pcmSamples;
    pcmSamples.reserve(static_cast<std::size_t>(std::min(targetSamples, 65536)));

    while (static_cast<int>(pcmSamples.size()) < targetSamples && br.HasMoreBytes()) {
        bool useMultipulse = false;
        std::array<float, 5 + 108 + 5> excitation{};
        std::array<float, 12> rcDelta{};

        for (int i = 0; i < 12; i++) {
            int idx;
            if (i == 0) {
                idx = br.ReadBits(6);
                if (idx < multipulseThreshold) useMultipulse = true;
            } else if (i < 4) {
                idx = br.ReadBits(6);
            } else {
                idx = 16 + br.ReadBits(5);
            }
            rcDelta[i] = (RcTable[idx] - rcData[i]) * 0.25f;
        }

        for (int sub = 0; sub < 4; sub++) {
            const int pitchLag = br.ReadBits(8);
            const int pitchVal = br.ReadBits(4);
            const int gainIdx = br.ReadBits(6);

            const float pitchGain = static_cast<float>(pitchVal) / 15.0f;
            float fixedGain = fixedGains[gainIdx];

            if (!reducedBandwidth) {
                DecodeExcitation(br, useMultipulse, excitation, 5, 1);
            } else {
                const int align = br.ReadBits(1);
                const int zeroFlag = br.ReadBits(1);
                DecodeExcitation(br, useMultipulse, excitation, 5 + align, 2);

                if (zeroFlag != 0) {
                    for (int j = 0; j < 54; j++) excitation[5 + (1 - align) + 2 * j] = 0.0f;
                } else {
                    std::fill_n(excitation.begin(), 5, 0.0f);
                    std::fill_n(excitation.begin() + 5 + 108, 5, 0.0f);
                    InterpolateRest(excitation, 5 + (1 - align));
                    fixedGain *= 0.5f;
                }
            }

            for (int j = 0; j < 108; j++) {
                int idx = 108 * sub + 216 - pitchLag + j;
                if (idx < 0) idx = 0;
                const float tmp1 = fixedGain * excitation[5 + j];
                const float tmp2 = pitchGain * subframes[idx];
                subframes[324 + 108 * sub + j] = tmp1 + tmp2;
            }
        }

        for (int i = 0; i < 324; i++) subframes[i] = subframes[324 + 108 + i];

        for (int i = 0; i < 4; i++) {
            for (int j = 0; j < 12; j++) rcData[j] += rcDelta[j];
            const int blocks = i < 3 ? 1 : 33;
            LpSynthesisFilter(subframes, 324 + 12 * i, blocks, rcData, synthHistory);
        }

        for (int i = 0; i < 432 && static_cast<int>(pcmSamples.size()) < targetSamples; i++) {
            const float s = subframes[324 + i];
            // Math.Round is to even, which is nearbyint in the default rounding mode.
            const auto sample =
                static_cast<std::int16_t>(std::clamp(ToInt32(std::nearbyint(static_cast<double>(s))), -32768, 32767));
            pcmSamples.push_back(sample);
        }
    }

    const int count = static_cast<int>(pcmSamples.size());
    Base::Bytes pcmBuffer(static_cast<std::size_t>(count) * 2);
    for (int i = 0; i < count; i++) {
        BinaryPrimitives::WriteInt16LittleEndian(std::span(pcmBuffer).subspan(static_cast<std::size_t>(i) * 2, 2),
                                                 pcmSamples[i]);
    }

    auto wav = XaAudio::CreateRiffWav(static_cast<int>(sampleRate), static_cast<std::int16_t>(channels), 16, pcmBuffer);
    const float duration = static_cast<float>(count) / static_cast<float>(sampleRate);
    return {std::move(wav), static_cast<int>(sampleRate), static_cast<int>(channels), count, duration};
}

void UtkAudio::DecodeExcitation(BitReader& br, bool useMultipulse, std::span<float> outBuf, int start, int stride) {
    int i = 0;
    if (useMultipulse) {
        int model = 0;
        while (i < 108) {
            const int huffmanCode = br.PeekBits(8);
            const int cmd = Codebooks[model][huffmanCode];
            model = Commands[cmd].NextModel;
            br.ConsumeBits(Commands[cmd].CodeSize);

            if (cmd > 3) {
                outBuf[start + i] = Commands[cmd].PulseValue;
                i += stride;
            } else if (cmd > 1) {
                int count = 7 + br.ReadBits(6);
                if (i + count * stride > 108) count = (108 - i) / stride;
                while (count > 0) {
                    outBuf[start + i] = 0.0f;
                    i += stride;
                    count--;
                }
            } else {
                int x = 7;
                while (br.ReadBits(1) != 0) x++;
                if (br.ReadBits(1) == 0) x *= -1;
                outBuf[start + i] = static_cast<float>(x);
                i += stride;
            }
        }
    } else {
        while (i < 108) {
            const int huffmanCode = br.PeekBits(2);
            float val = 0.0f;
            int bits = 1;
            switch (huffmanCode) {
                case 0:
                case 2:
                    val = 0.0f;
                    bits = 1;
                    break;
                case 1:
                    val = -2.0f;
                    bits = 2;
                    break;
                case 3:
                    val = 2.0f;
                    bits = 2;
                    break;
            }
            br.ConsumeBits(bits);
            outBuf[start + i] = val;
            i += stride;
        }
    }
}

void UtkAudio::InterpolateRest(std::span<float> excitation, int start) {
    for (int i = 0; i < 108; i += 2) {
        const int idx = start + i;
        const float tmp1 = (excitation[idx - 5] + excitation[idx + 5]) * 0.01803268f;
        const float tmp2 = (excitation[idx - 3] + excitation[idx + 3]) * 0.11459156f;
        const float tmp3 = (excitation[idx - 1] + excitation[idx + 1]) * 0.59738597f;
        excitation[idx] = tmp1 - tmp2 + tmp3;
    }
}

void UtkAudio::RcToLpc(std::span<const float> rcData, std::span<float> lpc) {
    std::array<float, 12> tmp1{};
    std::array<float, 12> tmp2{};

    for (int i = 10; i >= 0; i--) tmp2[i + 1] = rcData[i];
    tmp2[0] = 1.0f;

    for (int i = 0; i < 12; i++) {
        float x = -(rcData[11] * tmp2[11]);
        for (int j = 10; j >= 0; j--) {
            x -= rcData[j] * tmp2[j];
            tmp2[j + 1] = x * rcData[j] + tmp2[j];
        }
        tmp2[0] = x;
        tmp1[i] = x;

        for (int j = 0; j < i; j++) {
            x -= tmp1[i - 1 - j] * lpc[j];
        }
        lpc[i] = x;
    }
}

void UtkAudio::LpSynthesisFilter(std::span<float> samples, int offset, int blocks, std::span<const float> rcData,
                                 std::span<float> synthHistory) {
    std::array<float, 12> lpc{};
    RcToLpc(rcData, lpc);

    int ptr = offset;
    for (int i = 0; i < blocks; i++) {
        for (int j = 0; j < 12; j++) {
            float x = samples[ptr];
            int k;
            for (k = 0; k < j; k++) x += lpc[k] * synthHistory[k - j + 12];
            for (; k < 12; k++) x += lpc[k] * synthHistory[k - j + 0];

            synthHistory[11 - j] = x;
            samples[ptr++] = x;
        }
    }
}

}  // namespace SimsEngine::Formats
