#include <doctest.h>

#include <algorithm>
#include <span>

#include "Base/BinaryPrimitives.hpp"
#include "SimsEngine/Formats/UtkAudio.hpp"

using namespace SimsEngine::Formats;
namespace BinaryPrimitives = Base::BinaryPrimitives;

// Only the decoder test so far; the rest of the C# class needs the HIT VM and the audio runtime.
TEST_SUITE("HitVmAndAudioParityTests") {
    TEST_CASE("UtkAudio_TruncatedUtm0_ThrowsWithoutFabricatingZeros") {
        Base::Bytes headerOnly(32);
        headerOnly[0] = 'U';
        headerOnly[1] = 'T';
        headerOnly[2] = 'M';
        headerOnly[3] = '0';
        BinaryPrimitives::WriteUInt32LittleEndian(std::span(headerOnly).subspan(4, 4), 88200);
        BinaryPrimitives::WriteUInt16LittleEndian(std::span(headerOnly).subspan(14, 2), 1);
        BinaryPrimitives::WriteUInt32LittleEndian(std::span(headerOnly).subspan(16, 4), 22050);

        CHECK_THROWS_AS(UtkAudio::Decode(headerOnly), Base::ArgumentException);

        Base::Bytes truncatedPayload(34);
        std::copy(headerOnly.begin(), headerOnly.end(), truncatedPayload.begin());
        truncatedPayload[32] = 0x55;
        truncatedPayload[33] = 0xAA;

        CHECK_THROWS_AS(UtkAudio::Decode(truncatedPayload), Base::EndOfStreamException);
    }
}
