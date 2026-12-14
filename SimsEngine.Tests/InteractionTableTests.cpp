#include <doctest.h>

#include <vector>

#include "Base/BinaryPrimitives.hpp"
#include "ChunkBuilder.hpp"
#include "SimsEngine/Formats/InteractionTable.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;

namespace {
class BitWriter {
public:
    BitWriter& Value(int value, const std::uint8_t (&widths)[4]) {
        if (value == 0) return Bits(0, 1);
        for (std::uint32_t index = 0; index < 4; index++) {
            const int width = widths[index];
            if (!(width == 32 || (value >= -(1 << (width - 1)) && value < 1 << (width - 1)))) continue;
            Bits(1, 1);
            Bits(index, 2);
            return Bits(static_cast<std::uint32_t>(value) & (width == 32 ? 0xFFFFFFFFu : (1u << width) - 1), width);
        }
        throw Base::ArgumentOutOfRangeException("value");
    }
    BitWriter& Short(int value) { return Value(value, {5, 8, 13, 16}); }
    BitWriter& Int(int value) { return Value(value, {6, 11, 21, 32}); }
    Base::Bytes ToArray() const { return bytes_; }

private:
    BitWriter& Bits(std::uint32_t value, int count) {
        for (int index = count - 1; index >= 0; index--) {
            if (bit_ == 0) {
                bytes_.push_back(0);
                bit_ = 0x80;
            }
            if ((value >> index & 1) != 0) bytes_.back() = static_cast<std::uint8_t>(bytes_.back() | bit_);
            bit_ >>= 1;
        }
        return *this;
    }
    Base::Bytes bytes_;
    int bit_ = 0;
};

InteractionTable Read(const ChunkBuilder& chunk) {
    const auto loaded = chunk.InFile("TTAB");
    return InteractionTable::Read(*loaded.File, loaded.Chunk());
}
}  // namespace

TEST_SUITE("InteractionTableTests") {
    TEST_CASE("Version9FieldEncodingDecodesSignedValues") {
        BitWriter bits;
        bits.Short(4100).Short(4101).Int(1).Int(0x10).Int(3).Int(2)
            .Int(Base::BinaryPrimitives::SingleToInt32Bits(0.5f)).Int(-30).Int(-1)
            .Short(10).Short(-20).Short(5);
        const auto table = Read(ChunkBuilder().S16(1).S16(9).U8(1).Raw(bits.ToArray()));
        CHECK(table.FieldEncoded());
        REQUIRE(table.Interactions().size() == 1);
        const auto& entry = table.Interactions()[0];
        CHECK(entry.ActionTree == 4100);
        CHECK(entry.GuardTree == 4101);
        CHECK(entry.Flags == 0x10);
        CHECK(entry.TtaIndex == 3);
        CHECK(entry.AttenuationCode == 2);
        CHECK(entry.AttenuationValue == 0.5f);
        CHECK(entry.AutonomyThreshold == static_cast<std::uint32_t>(-30));
        CHECK(entry.JoiningIndex == -1);
        REQUIRE(entry.Motives.size() == 1);
        CHECK(entry.Motives[0] == MotiveAdvertisement{10, -20, 5});
    }

    TEST_CASE("Version8IsPlain") {
        const auto table = Read(ChunkBuilder().S16(1).S16(8).U16(4100).U16(0).S32(1).U32(1).S32(0).U32(0).F32(0).U32(0).S32(-1)
                                    .S16(1).S16(2).S16(3));
        CHECK_FALSE(table.FieldEncoded());
        REQUIRE(table.Interactions().size() == 1);
        REQUIRE(table.Interactions()[0].Motives.size() == 1);
        CHECK(table.Interactions()[0].Motives[0] == MotiveAdvertisement{1, 2, 3});
    }

    TEST_CASE("Version5AlignsItsIntegersAndConvertsMaximaToDeltas") {
        const std::uint16_t alignmentPadding = 0xFFFF;
        const auto table = Read(ChunkBuilder().S16(1).S16(5).U16(4100).U16(4101).S16(2).U16(alignmentPadding)
                                    .U32(1).S32(7).F32(0.25f).U32(30).S32(-1).S16(40).S16(-10));
        REQUIRE(table.Interactions().size() == 1);
        const auto& entry = table.Interactions()[0];
        CHECK(entry.Flags == 1);
        CHECK(entry.TtaIndex == 7);
        CHECK(entry.AutonomyThreshold == 30);
        CHECK(entry.JoiningIndex == -1);
        CHECK(entry.Motives == std::vector<MotiveAdvertisement>{{0, 40, 0}, {0, -10, 0}});
    }

    TEST_CASE("Version1StoresMotiveNumbers") {
        const auto table = Read(ChunkBuilder().S16(1).S16(1).U16(4100).U16(4101).S16(1).S16(3).S16(50));
        REQUIRE(table.Interactions().size() == 1);
        const auto& entry = table.Interactions()[0];
        CHECK(entry.TtaIndex == 0);
        REQUIRE(entry.Motives.size() == 4);
        CHECK(entry.Motives[3].Delta == 50);
    }

    TEST_CASE("EmptyChunkIsAnEmptyTable") { CHECK(Read(ChunkBuilder()).Interactions().empty()); }
}
