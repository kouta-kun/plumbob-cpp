#include <doctest.h>

#include <cmath>
#include <initializer_list>
#include <vector>

#include "CharacterWriter.hpp"
#include "SimsEngine/Formats/AnimationCurves.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;

namespace {
Base::Bytes Float(float value) {
    return CharacterWriter::U32(static_cast<std::uint32_t>(Base::BinaryPrimitives::SingleToInt32Bits(value)));
}

Base::Bytes Stream(std::initializer_list<Base::Bytes> parts) {
    Base::Bytes bytes;
    for (const auto& part : parts) bytes.insert(bytes.end(), part.begin(), part.end());
    return bytes;
}

void AssertClose(const std::vector<float>& expected, const std::vector<float>& actual) {
    REQUIRE(expected.size() == actual.size());
    for (std::size_t index = 0; index < expected.size(); index++) CHECK(std::fabs(expected[index] - actual[index]) < 1e-5f);
}

void RejectsAt(const Base::Bytes& data, const std::string& name, int offset) {
    try {
        AnimationCurveFile::Read(data, name, 1, 0);
        FAIL("no error");
    } catch (const ResourceFormatException& error) {
        CHECK(error.File() == name);
        CHECK(error.Offset() == offset);
    }
}
}  // namespace

TEST_SUITE("AnimationCurveTests") {
    TEST_CASE("AbsoluteFloatsAndDeltaCodesAccumulate") {
        // CFP opcodes: 0xFF = f32 literal, 0xFC = +0.1 delta, 0x7E = 0 delta.
        const auto data = Stream({B({0xFF}), Float(1.0f), B({0xFC}), B({0x7E})});
        const auto curves = AnimationCurveFile::Read(data, "absolute.cfp", 1, 0);
        AssertClose({1.0f, 1.1f, 1.1f}, curves.Translations);
        CHECK(curves.Rotations.empty());
    }

    TEST_CASE("RepeatCodeHoldsTheValueWithoutReadingMoreCodes") {
        // CFP opcode 0xFE followed by u16 N repeats the current value across the current frame plus N subsequent frames.
        const auto data = Stream({B({0xFE, 0x01, 0x00}), B({0xFF}), Float(3.0f), B({0x00}), B({0xFF}), Float(5.0f), B({0xFE, 0x00, 0x00})});
        const auto curves = AnimationCurveFile::Read(data, "repeat.cfp", 2, 0);
        AssertClose({0.0f, 3.0f, 5.0f, 0.0f, 2.9f, 5.0f}, curves.Translations);
    }

    TEST_CASE("EachRunStartsFromZeroAndChannelsShareTheValue") {
        // CFP shares one accumulator across translation channels, then resets to 0 for rotation channels.
        const auto data = Stream({B({0xFF}), Float(2.0f), B({0x00}), B({0x00}), B({0xFC}), B({0xFE, 0x00, 0x00}),
                                  B({0xFE, 0x00, 0x00}), B({0xFE, 0x00, 0x00})});
        const auto curves = AnimationCurveFile::Read(data, "restart.cfp", 1, 1);
        AssertClose({2.0f, 1.9f, 1.8f}, curves.Translations);
        AssertClose({0.1f, 0.1f, 0.1f, 0.1f}, curves.Rotations);
    }

    TEST_CASE("LeftoverBytesAreRejected") {
        RejectsAt(Stream({B({0xFF}), Float(1.0f), B({0x00}), B({0x00}), B({0x00})}), "extra.cfp", 7);
    }

    TEST_CASE("TruncatedAbsoluteFloatIsRejectedWithItsOffset") {
        RejectsAt(Stream({B({0xFF}), B({0x00, 0x00})}), "short.cfp", 1);
    }

    TEST_CASE("FrameCountsAboveTheLimitAreRejected") {
        CHECK_THROWS_AS(AnimationCurveFile::Read(B({0}), "big.cfp", AnimationCurveFile::MaximumFrames + 1, 0),
                        ResourceFormatException);
    }
}
