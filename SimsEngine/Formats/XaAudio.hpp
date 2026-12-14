#pragma once

#include <array>
#include <cstdint>

#include "Base/Memory.hpp"

namespace SimsEngine::Formats {

// The (WavBytes, SampleRate, Channels, TotalSamples, Duration) tuple that XaAudio.Decode and UtkAudio.Decode return.
struct DecodedAudio {
    Base::Bytes WavBytes;
    int SampleRate = 0;
    int Channels = 0;
    int TotalSamples = 0;
    float Duration = 0;
};

class XaAudio {
private:
    static constexpr std::array<int, 4> EaC1 = {0, 240, 460, 392};
    static constexpr std::array<int, 4> EaC2 = {0, 0, -208, -220};

public:
    static bool IsXa(Base::ByteSpan data);
    static Base::Bytes DecodeToWav(Base::ByteSpan data);
    static DecodedAudio Decode(Base::ByteSpan data);
    static Base::Bytes CreateRiffWav(int sampleRate, std::int16_t channels, std::int16_t bitsPerSample,
                                     Base::ByteSpan pcmData);
};

}  // namespace SimsEngine::Formats
