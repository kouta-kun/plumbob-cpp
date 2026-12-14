#include <doctest.h>

#include <vector>

#include "ChunkBuilder.hpp"
#include "SimsEngine/Formats/SlotTable.hpp"
#include "SimsEngine/Formats/TreeLabels.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;
using Strings = std::vector<std::string>;

namespace {
ChunkBuilder SlotHeader(int version, int count) { return ChunkBuilder().U32(0).S32(version).Tag("TOLS").S32(count); }

ChunkBuilder SlotBase(ChunkBuilder chunk, std::uint32_t flags) {
    return chunk.U16(3).F32(1.5f).F32(-2.0f).F32(0.25f).S32(1).S32(2).S32(3).U32(flags);
}

Slot OnlySlot(const ChunkBuilder& chunk) {
    const auto loaded = chunk.InFile("SLOT");
    const auto table = SlotTable::Read(*loaded.File, loaded.Chunk());
    REQUIRE(table.Slots().size() == 1);
    return table.Slots()[0];
}
}  // namespace

TEST_SUITE("TreeResourceTests") {
    TEST_CASE("SlotVersion10ReadsEveryField") {
        const auto slot = OnlySlot(SlotBase(SlotHeader(10, 1), 0x10)
                                       .S32(7).S32(1).S32(2).S32(3).S32(40).S32(9).F32(0.5f).S32(4).S32(2).S32(32));
        CHECK(slot == Slot{3, 1.5f, -2.0f, 0.25f, 1, 2, 3, 0x10, 7, 1, 2, 3, 40, 9, 0.5f, 4, 2, 32});
    }

    TEST_CASE("SlotBelowVersion9TakesFacingFromFlagsAndScalesProximities") {
        const auto slot = OnlySlot(SlotBase(SlotHeader(6, 1), 0x201).S32(-1).S32(1).S32(2).S32(3).S32(0).S32(0));
        CHECK(slot.Facing == -3);
        CHECK(slot.Flags == 1);
        CHECK(slot.MinProximity == 16);
        CHECK(slot.MaxProximity == 32);
        CHECK(slot.OptimalProximity == 48);
        CHECK(slot.Gradient == 0.1875f * 0.0625f);
        CHECK(slot.Resolution == 16);
    }

    TEST_CASE("SlotVersion3UsesScaledDefaults") {
        const auto slot = OnlySlot(SlotBase(SlotHeader(3, 1), 0x400));
        CHECK(slot.SnapTargetSlot == -1);
        CHECK(slot.Facing == -1);
        CHECK(slot.Flags == 0);
        CHECK(slot.MinProximity == 256);
        CHECK(slot.MaxProximity == 256);
        CHECK(slot.OptimalProximity == 256);
    }

    TEST_CASE("SlotCountBeyondTheDataIsAnError") {
        const auto loaded = SlotHeader(10, 5).InFile("SLOT");
        CHECK_THROWS_AS(SlotTable::Read(*loaded.File, loaded.Chunk()), ResourceFormatException);
    }

    TEST_CASE("TprpVersion4SkipsEvenPadding") {
        const auto loaded = ChunkBuilder().U32(0).S32(4).Tag("PRPT").S32(2).S32(1)
            .EvenString("Random").EvenString("param 1", 0).EvenString("Temp")
            .U32(1).U8(1).U8(0).U32(5).U32(6)
            .InFile("TPRP");
        const auto names = TreeParameterNames::Read(*loaded.File, loaded.Chunk());
        CHECK(names.ParameterNames() == Strings{"Random", "param 1"});
        CHECK(names.LocalNames() == Strings{"Temp"});
        CHECK(names.Flag());
        CHECK(names.ParameterFlags() == B({1, 0}));
        CHECK(names.Value1fc() == 5);
        CHECK(names.Value08() == 6);
        CHECK(names.ReadBySimsExe());
    }

    TEST_CASE("TprpVersion1DefaultsParameterFlagsToOne") {
        const auto loaded =
            ChunkBuilder().U32(0).S32(1).Tag("PRPT").S32(2).S32(0).EvenString("a").EvenString("b").U32(0).InFile("TPRP");
        const auto names = TreeParameterNames::Read(*loaded.File, loaded.Chunk());
        CHECK_FALSE(names.Flag());
        CHECK(names.ParameterFlags() == B({1, 1}));
    }

    TEST_CASE("TprpVersion5UsesTheOnlineLayoutWithoutTag") {
        const auto loaded = ChunkBuilder().U32(0).S32(5).U32(0).S32(1).S32(1)
            .VarString("param 0").VarString("Größe").U8(1).U8(1).U32(5).U32(0)
            .InFile("TPRP");
        const auto names = TreeParameterNames::Read(*loaded.File, loaded.Chunk());
        CHECK(names.ParameterNames() == Strings{"param 0"});
        CHECK(names.LocalNames() == Strings{"Größe"});
        CHECK(names.Flag());
        CHECK_FALSE(names.ReadBySimsExe());
    }

    TEST_CASE("TrcnVersion0UsesTheDefaultRange") {
        const auto loaded =
            ChunkBuilder().U32(0).S32(0).Tag("NCRT").S32(1).U32(1).U32(2).EvenString("standing").EvenString("").InFile("TRCN");
        const auto labels = ConstantLabels::Read(*loaded.File, loaded.Chunk());
        REQUIRE(labels.Entries().size() == 1);
        CHECK(labels.Entries()[0] == ConstantLabel{1, 2, "standing", "", false, 0, 100});
    }

    TEST_CASE("TrcnVersion1ReadsTheRange") {
        const auto loaded = ChunkBuilder().U32(0).S32(1).Tag("NCRT").S32(1).U32(1).U32(0x4b2)
            .EvenString("Fine Amount").EvenString("").U8(1).S16(-5).S16(250)
            .InFile("TRCN");
        const auto labels = ConstantLabels::Read(*loaded.File, loaded.Chunk());
        REQUIRE(labels.Entries().size() == 1);
        CHECK(labels.Entries()[0] == ConstantLabel{1, 0x4b2, "Fine Amount", "", true, -5, 250});
        CHECK(labels.ReadBySimsExe());
    }

    TEST_CASE("TrcnVersion2UsesTheOnlineLayout") {
        const auto loaded = ChunkBuilder().U32(0).S32(2).Tag("NCRT").S32(1).U32(1).U32(0x4b2)
            .VarString("Floral").VarString("").U8(0).S16(0).S16(100)
            .InFile("TRCN");
        const auto labels = ConstantLabels::Read(*loaded.File, loaded.Chunk());
        REQUIRE(labels.Entries().size() == 1);
        CHECK(labels.Entries()[0].Label == "Floral");
        CHECK_FALSE(labels.ReadBySimsExe());
    }
}
