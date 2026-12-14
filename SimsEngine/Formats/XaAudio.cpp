#include "SimsEngine/Formats/XaAudio.hpp"

#include <algorithm>
#include <new>
#include <string>
#include <vector>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"

namespace SimsEngine::Formats {

namespace BinaryPrimitives = Base::BinaryPrimitives;

bool XaAudio::IsXa(Base::ByteSpan data) {
    if (data.size() < 24) return false;
    return data[0] == 'X' && data[1] == 'A';
}

Base::Bytes XaAudio::DecodeToWav(Base::ByteSpan data) {
    auto decoded = Decode(data);
    return std::move(decoded.WavBytes);
}

DecodedAudio XaAudio::Decode(Base::ByteSpan data) {
    if (!IsXa(data)) throw Base::ArgumentException("Invalid EA XA header magic");

    const std::uint32_t decompressedSize = BinaryPrimitives::ReadUInt32LittleEndian(data.subspan(4, 4));
    [[maybe_unused]] const std::uint16_t formatTag = BinaryPrimitives::ReadUInt16LittleEndian(data.subspan(8, 2));
    const std::uint16_t channels = BinaryPrimitives::ReadUInt16LittleEndian(data.subspan(10, 2));
    std::uint32_t sampleRate = BinaryPrimitives::ReadUInt32LittleEndian(data.subspan(12, 4));
    [[maybe_unused]] const std::uint32_t avgByteRate = BinaryPrimitives::ReadUInt32LittleEndian(data.subspan(16, 4));
    [[maybe_unused]] const std::uint16_t blockAlign = BinaryPrimitives::ReadUInt16LittleEndian(data.subspan(20, 2));
    std::uint16_t bitsPerSample = BinaryPrimitives::ReadUInt16LittleEndian(data.subspan(22, 2));

    if (channels != 1 && channels != 2)
        throw Base::NotSupportedException("Unsupported channel count: " + std::to_string(channels));
    if (sampleRate == 0) sampleRate = 22050;
    if (bitsPerSample == 0) bitsPerSample = 16;

    const Base::ByteSpan payload = data.subspan(24);
    const int sampleCapacity = static_cast<int>(
        std::max(decompressedSize / 2, static_cast<std::uint32_t>(static_cast<int>(payload.size()) * 2)));
    // List<short>(capacity) past Array.MaxLength is an OutOfMemoryException.
    if (sampleCapacity > 0x7FFFFFC7) throw std::bad_alloc();
    std::vector<std::int16_t> samples;
    samples.reserve(static_cast<std::size_t>(sampleCapacity));

    if (channels == 1) {
        int curSample = 0;
        int prevSample = 0;
        for (std::size_t offset = 0; offset + 15 <= payload.size(); offset += 15) {
            const std::uint8_t hdr = payload[offset];
            const int hi = (hdr >> 4) & 0x03;
            const int c1 = EaC1[hi];
            const int c2 = EaC2[hi];
            const int shift = (hdr & 0x0F) + 8;

            for (int i = 1; i < 15; i++) {
                const std::uint8_t b = payload[offset + i];

                int nibble = (b >> 4) & 0x0F;
                int val = (nibble << 28) >> shift;
                int predicted = (val + curSample * c1 + prevSample * c2 + 0x80) >> 8;
                int s = std::clamp(predicted, -32768, 32767);
                prevSample = curSample;
                curSample = s;
                samples.push_back(static_cast<std::int16_t>(s));

                nibble = b & 0x0F;
                val = (nibble << 28) >> shift;
                predicted = (val + curSample * c1 + prevSample * c2 + 0x80) >> 8;
                s = std::clamp(predicted, -32768, 32767);
                prevSample = curSample;
                curSample = s;
                samples.push_back(static_cast<std::int16_t>(s));
            }
        }
    } else {
        int curLeft = 0, prevLeft = 0;
        int curRight = 0, prevRight = 0;
        for (std::size_t offset = 0; offset + 30 <= payload.size(); offset += 30) {
            const std::uint8_t hdrLeft = payload[offset];
            const int hiLeft = (hdrLeft >> 4) & 0x03;
            const int c1Left = EaC1[hiLeft];
            const int c2Left = EaC2[hiLeft];
            const int shiftLeft = (hdrLeft & 0x0F) + 8;

            const std::uint8_t hdrRight = payload[offset + 1];
            const int hiRight = (hdrRight >> 4) & 0x03;
            const int c1Right = EaC1[hiRight];
            const int c2Right = EaC2[hiRight];
            const int shiftRight = (hdrRight & 0x0F) + 8;

            for (int i = 2; i < 30; i += 2) {
                const std::uint8_t bLeft = payload[offset + i];
                const std::uint8_t bRight = payload[offset + i + 1];

                int nLeft = (bLeft >> 4) & 0x0F;
                int valLeft = (nLeft << 28) >> shiftLeft;
                int predLeft = (valLeft + curLeft * c1Left + prevLeft * c2Left + 0x80) >> 8;
                int sLeft = std::clamp(predLeft, -32768, 32767);
                prevLeft = curLeft;
                curLeft = sLeft;

                int nRight = (bRight >> 4) & 0x0F;
                int valRight = (nRight << 28) >> shiftRight;
                int predRight = (valRight + curRight * c1Right + prevRight * c2Right + 0x80) >> 8;
                int sRight = std::clamp(predRight, -32768, 32767);
                prevRight = curRight;
                curRight = sRight;

                samples.push_back(static_cast<std::int16_t>(sLeft));
                samples.push_back(static_cast<std::int16_t>(sRight));

                nLeft = bLeft & 0x0F;
                valLeft = (nLeft << 28) >> shiftLeft;
                predLeft = (valLeft + curLeft * c1Left + prevLeft * c2Left + 0x80) >> 8;
                sLeft = std::clamp(predLeft, -32768, 32767);
                prevLeft = curLeft;
                curLeft = sLeft;

                nRight = bRight & 0x0F;
                valRight = (nRight << 28) >> shiftRight;
                predRight = (valRight + curRight * c1Right + prevRight * c2Right + 0x80) >> 8;
                sRight = std::clamp(predRight, -32768, 32767);
                prevRight = curRight;
                curRight = sRight;

                samples.push_back(static_cast<std::int16_t>(sLeft));
                samples.push_back(static_cast<std::int16_t>(sRight));
            }
        }
    }

    const int sampleCount = static_cast<int>(samples.size());
    int targetSampleCount = decompressedSize > 0 ? static_cast<int>(decompressedSize / 2) : sampleCount;
    if (targetSampleCount > sampleCount) targetSampleCount = sampleCount;
    const int frameCount = targetSampleCount / channels;
    const int finalSampleCount = frameCount * channels;

    Base::Bytes pcm(static_cast<std::size_t>(finalSampleCount) * 2);
    for (int i = 0; i < finalSampleCount; i++) {
        BinaryPrimitives::WriteInt16LittleEndian(std::span(pcm).subspan(static_cast<std::size_t>(i) * 2, 2),
                                                 samples[i]);
    }

    auto wav = CreateRiffWav(static_cast<int>(sampleRate), static_cast<std::int16_t>(channels), 16, pcm);
    const float duration = static_cast<float>(frameCount) / static_cast<float>(sampleRate);
    return {std::move(wav), static_cast<int>(sampleRate), channels, frameCount, duration};
}

Base::Bytes XaAudio::CreateRiffWav(int sampleRate, std::int16_t channels, std::int16_t bitsPerSample,
                                   Base::ByteSpan pcmData) {
    const int totalDataLen = static_cast<int>(pcmData.size());
    const int totalLength = totalDataLen + 36;
    const int byteRate = sampleRate * channels * (bitsPerSample / 8);
    const auto blockAlign = static_cast<std::int16_t>(channels * (bitsPerSample / 8));

    Base::Bytes header(static_cast<std::size_t>(44 + totalDataLen));
    const std::span<std::uint8_t> span(header);
    header[0] = 'R'; header[1] = 'I'; header[2] = 'F'; header[3] = 'F';
    BinaryPrimitives::WriteInt32LittleEndian(span.subspan(4, 4), totalLength);
    header[8] = 'W'; header[9] = 'A'; header[10] = 'V'; header[11] = 'E';
    header[12] = 'f'; header[13] = 'm'; header[14] = 't'; header[15] = ' ';
    BinaryPrimitives::WriteInt32LittleEndian(span.subspan(16, 4), 16);
    BinaryPrimitives::WriteInt16LittleEndian(span.subspan(20, 2), 1);
    BinaryPrimitives::WriteInt16LittleEndian(span.subspan(22, 2), channels);
    BinaryPrimitives::WriteInt32LittleEndian(span.subspan(24, 4), sampleRate);
    BinaryPrimitives::WriteInt32LittleEndian(span.subspan(28, 4), byteRate);
    BinaryPrimitives::WriteInt16LittleEndian(span.subspan(32, 2), blockAlign);
    BinaryPrimitives::WriteInt16LittleEndian(span.subspan(34, 2), bitsPerSample);
    header[36] = 'd'; header[37] = 'a'; header[38] = 't'; header[39] = 'a';
    BinaryPrimitives::WriteInt32LittleEndian(span.subspan(40, 4), totalDataLen);
    std::copy(pcmData.begin(), pcmData.end(), header.begin() + 44);
    return header;
}

}  // namespace SimsEngine::Formats
