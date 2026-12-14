#include <doctest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "Base/BinaryPrimitives.hpp"
#include "ChunkBuilder.hpp"
#include "SimsEngine/Formats/Family.hpp"
#include "SimsEngine/Formats/FamilyHistory.hpp"
#include "SimsEngine/Formats/House.hpp"
#include "SimsEngine/Formats/LotArray.hpp"
#include "SimsEngine/Formats/LotObjects.hpp"
#include "SimsEngine/Formats/Neighbors.hpp"
#include "SimsEngine/Formats/SimulationState.hpp"
#include "SimsEngine/Formats/TypeAttributes.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;
namespace BinaryPrimitives = Base::BinaryPrimitives;
using Shorts = std::vector<std::int16_t>;
using Ints = std::vector<std::int32_t>;
using Guids = std::vector<std::uint32_t>;

namespace {
ChunkBuilder Persist(int version, const std::string& tag, bool swap = false) {
    return ChunkBuilder().U8(swap ? 1 : 0).U8(0).U8(0).U8(0).S32(version).Tag(std::string(tag.rbegin(), tag.rend()));
}

IffFile Loaded(const std::vector<ChunkBuilder::Chunk>& chunks, const std::string& name) {
    return IffFile(ChunkBuilder::File(chunks), name);
}

class FieldWriter {
public:
    FieldWriter& Field(int value, int widthIndex, int width) {
        if (value == 0) return Bits(0, 1);
        return Bits(1, 1).Bits(static_cast<std::uint32_t>(widthIndex), 2).Bits(static_cast<std::uint32_t>(value), width);
    }

    FieldWriter& Bits(std::uint32_t value, int count) {
        for (int bit = count - 1; bit >= 0; bit--) bits_.push_back(((value >> bit) & 1) != 0);
        return *this;
    }

    Base::Bytes ToBytes() const {
        Base::Bytes bytes((bits_.size() + 7) / 8);
        for (std::size_t index = 0; index < bits_.size(); index++)
            if (bits_[index]) bytes[index / 8] |= static_cast<std::uint8_t>(0x80 >> (index % 8));
        return bytes;
    }

private:
    std::vector<bool> bits_;
};

Objd Definition(std::uint16_t type, std::uint16_t masterId) {
    std::vector<std::uint16_t> fields(16);
    fields[static_cast<int>(ObjdField::Type)] = type;
    fields[static_cast<int>(ObjdField::MasterId)] = masterId;
    fields[static_cast<int>(ObjdField::Guid1)] = 0xABCD;
    auto builder = ChunkBuilder();
    for (const auto field : fields) builder.U16(field);
    const auto loaded = builder.InFile("OBJD");
    return Objd::Read(*loaded.File, loaded.Chunk());
}

LotObjects::Definitions Find(const Objd& definition) {
    return [definition](std::uint32_t guid) {
        return guid == definition.Guid() ? std::optional<Objd>(definition) : std::nullopt;
    };
}
}  // namespace

TEST_SUITE("HouseFileTests") {
    TEST_CASE("FamilyVersion7ReadsBudgetFlagsAndMembers") {
        const auto loaded = Persist(7, "FAMI")
            .S32(3).S32(12).S32(20000).S32(45000).S32(0).U32(1)
            .U32(2).U32(0x1234).U32(0x5678)
            .InFile("FAMI", 5);
        const auto family = Family::Read(*loaded.File, loaded.Chunk());
        CHECK(family.Version() == 7);
        CHECK(family.HouseNumber() == 3);
        CHECK_FALSE(family.Name().has_value());
        CHECK(family.FamilyNumber() == 12);
        CHECK(family.Budget() == 20000);
        CHECK(family.Value() == 45000);
        CHECK(family.Flags() == 1u);
        CHECK(family.Members() == Guids{0x1234u, 0x5678u});
    }

    TEST_CASE("FamilyChunkZeroHasNoMemberList") {
        const auto loaded = Persist(7, "FAMI").S32(0).S32(0).S32(0).S32(0).S32(0).U32(0).U32(0).InFile("FAMI", 0);
        CHECK(Family::Read(*loaded.File, loaded.Chunk()).Members().empty());
    }

    TEST_CASE("FamilyBeforeVersion7ReadsFlagBytesAndName") {
        const auto loaded = Persist(4, "FAMI")
            .S32(1).EvenString("Newbie").S32(2).S32(100).S32(200).S32(0).U8(0).U8(1)
            .U32(0)
            .InFile("FAMI", 1);
        const auto family = Family::Read(*loaded.File, loaded.Chunk());
        CHECK(family.Name() == std::optional<std::string>("Newbie"));
        CHECK(family.Flags() == 2u);
    }

    TEST_CASE("FamilyVersion9WriterRoundTripsTenRecordsAndTheEmptySentinel") {
        const auto loaded = Persist(7, "FAMI")
            .S32(3).S32(12).S32(20000).S32(45000).S32(0).U32(1)
            .U32(2).U32(0x1234).U32(0x5678)
            .InFile("FAMI", 5);
        const auto source = Family::Read(*loaded.File, loaded.Chunk());
        const auto sentinel = source.WithMembership(0, {});
        std::vector<Family> expected;
        for (int index = 1; index <= 10; index++)
            expected.push_back(source.WithMembership(100 + index, {static_cast<std::uint32_t>(0xA0000000u + index)}));
        std::vector<ChunkBuilder::Chunk> chunks{{"FAMI", 0, sentinel.Write(0)}};
        for (std::size_t index = 0; index < expected.size(); index++) {
            const auto id = static_cast<std::uint16_t>(index + 1);
            chunks.push_back({"FAMI", id, expected[index].Write(id)});
        }

        const auto file = Loaded(chunks, "ten-families.iff");
        std::vector<std::pair<std::uint16_t, Family>> decoded;
        for (const auto* chunk : file.OfType(ResourceType::Parse("FAMI")))
            decoded.emplace_back(chunk->Id, Family::Read(file, *chunk));

        REQUIRE(decoded.size() == 11);
        CHECK(decoded[0].second.Members().empty());
        CHECK(decoded[0].first == 0);
        for (std::size_t index = 0; index < expected.size(); index++) {
            const auto& [id, actual] = decoded[index + 1];
            const auto& wanted = expected[index];
            CHECK(id == static_cast<std::uint16_t>(index + 1));
            CHECK(actual.Version() == 9);
            CHECK_FALSE(actual.Name().has_value());
            CHECK(actual.HouseNumber() == wanted.HouseNumber());
            CHECK(actual.FamilyNumber() == wanted.FamilyNumber());
            CHECK(actual.Budget() == wanted.Budget());
            CHECK(actual.Value() == wanted.Value());
            CHECK(actual.Field0x120() == wanted.Field0x120());
            CHECK(actual.Flags() == wanted.Flags());
            CHECK(actual.Members() == wanted.Members());
            CHECK(actual.Field0x13C() == wanted.Field0x13C());
            CHECK(actual.Field0x14E() == wanted.Field0x14E());
        }
    }

    TEST_CASE("FamilyVersion9WriterRejectsMembersOnTheChunkZeroSentinel") {
        const auto loaded = Persist(7, "FAMI")
            .S32(0).S32(0).S32(0).S32(0).S32(0).U32(0).U32(0)
            .InFile("FAMI", 0);
        const auto family = Family::Read(*loaded.File, loaded.Chunk()).WithMembership(0, {0x1234});

        CHECK_THROWS_AS(family.Write(0), Base::InvalidDataException);
    }

    TEST_CASE("FamilyBudgetUpdatePreservesTheSourceRecordFields") {
        const auto loaded = Persist(7, "FAMI")
            .S32(3).S32(12).S32(20000).S32(45000).S32(9).U32(1)
            .U32(2).U32(0x1234).U32(0x5678)
            .InFile("FAMI", 5);
        const auto source = Family::Read(*loaded.File, loaded.Chunk());

        const auto changed = source.WithBudget(12500);

        CHECK(changed.Budget() == 12500);
        CHECK(changed.HouseNumber() == source.HouseNumber());
        CHECK(changed.FamilyNumber() == source.FamilyNumber());
        CHECK(changed.Value() == source.Value());
        CHECK(changed.Field0x120() == source.Field0x120());
        CHECK(changed.Flags() == source.Flags());
        CHECK(changed.Members() == source.Members());
        CHECK(changed.Field0x13C() == source.Field0x13C());
        CHECK(changed.Field0x14E() == (source.Field0x14E().size() == 6 ? source.Field0x14E() : Shorts(6)));
        const auto written = Loaded({{"FAMI", 5, changed.Write(5)}}, "family-budget.iff");
        const auto* chunk = written.Find(ResourceType::Parse("FAMI"), 5);
        REQUIRE(chunk != nullptr);
        CHECK(Family::Read(written, *chunk).Budget() == 12500);
    }

    TEST_CASE("FamilyVersion9WriterSupportsSwappedResourceStreams") {
        const auto loaded = Persist(7, "FAMI", true)
            .Raw(B({0, 0, 0, 3})).Raw(B({0, 0, 0, 12})).Raw(B({0, 0, 0x4E, 0x20}))
            .Raw(B({0, 0, 0xAF, 0xC8})).Raw(B({0, 0, 0, 7})).Raw(B({0, 0, 0, 1}))
            .Raw(B({0, 0, 0, 1})).Raw(B({0x12, 0x34, 0x56, 0x78}))
            .InFile("FAMI", 5);
        const auto source = Family::Read(*loaded.File, loaded.Chunk());

        const auto written = source.Write(5, true);
        const auto again = ChunkBuilder().Raw(written).InFile("FAMI", 5);
        const auto roundTrip = Family::Read(*again.File, again.Chunk());

        CHECK(roundTrip.Version() == 9);
        CHECK(roundTrip.FamilyNumber() == source.FamilyNumber());
        CHECK(roundTrip.Budget() == source.Budget());
        CHECK(roundTrip.Value() == source.Value());
        CHECK(roundTrip.Flags() == source.Flags());
        CHECK(roundTrip.Members() == source.Members());
    }

    TEST_CASE("SwapFlagMakesValuesBigEndian") {
        const auto loaded = Persist(7, "FAMI", true)
            .Raw(B({0, 0, 0, 9})).Raw(B({0, 0, 0, 1})).Raw(B({0, 0, 0x4E, 0x20})).Raw(Base::Bytes(12))
            .Raw(Base::Bytes(4))
            .InFile("FAMI", 0);
        const auto family = Family::Read(*loaded.File, loaded.Chunk());
        CHECK(family.HouseNumber() == 9);
        CHECK(family.Budget() == 20000);
    }

    TEST_CASE("NeighborsSkipEmptySlotsAndReadSlottedRelationships") {
        auto builder = Persist(0x45, "NBRS").U32(2)
            .U32(0)
            .U32(1).S32(4).EvenString("Bob").S32(0).S32(1);
        for (int index = 0; index < 0x50; index++) builder.S16(static_cast<std::int16_t>(index));
        builder.S16(7).U32(0xABCD)
            .S32(-1).U32(2).U32(0).U32(1).S32(9).U32(2).S32(50).S32(-20);
        const auto loaded = builder.InFile("NBRS");
        const auto neighbors = Neighbors::Read(*loaded.File, loaded.Chunk());
        CHECK(neighbors.SlotCount() == 2);
        REQUIRE(neighbors.Entries().size() == 1);
        const auto& bob = neighbors.Entries()[0];
        CHECK(bob.Slot == 1);
        CHECK(bob.Name == std::optional<std::string>("Bob"));
        REQUIRE(bob.PersonData.has_value());
        CHECK(bob.PersonData->size() == 0x50);
        CHECK(bob.NeighborId == 7);
        CHECK(bob.Guid == 0xABCDu);
        CHECK(bob.Relationships.At(9) == Ints{50, -20});
    }

    TEST_CASE("Version73NeighborsReadMixedRecordFormatsWithoutLosingSlots") {
        const auto builder = Persist(0x49, "NBRS").U32(3)
            .U32(1).S32(10).S32(9).EvenString("New format").S32(17).S32(0).S16(21).U32(0x12345678).S32(0)
            .U32(0)
            .U32(1).S32(4).EvenString("Legacy").S32(18).S32(0).S16(22).U32(0x87654321).S32(0);

        const auto loaded = builder.InFile("NBRS");
        const auto neighbors = Neighbors::Read(*loaded.File, loaded.Chunk());

        CHECK(neighbors.SlotCount() == 3);
        std::vector<int> slots;
        std::vector<int> versions;
        for (const auto& entry : neighbors.Entries()) {
            slots.push_back(entry.Slot);
            versions.push_back(entry.RecordVersion);
        }
        REQUIRE(slots == std::vector<int>{0, 2});
        CHECK(versions == std::vector<int>{9, 4});
        CHECK(neighbors.Entries()[0].Name == std::optional<std::string>("New format"));
        CHECK(neighbors.Entries()[0].Field0x1C == 17);
        CHECK(neighbors.Entries()[1].NeighborId == 22);
        CHECK(neighbors.Entries()[1].Guid == 0x87654321u);
    }

    TEST_CASE("Version73NeighborsRead80ShortPersonDataForRecordVersionBelow8EvenWithLargeRemainingBytes") {
        auto builder = Persist(0x49, "NBRS").U32(2)
            .U32(1).S32(10).S32(4).EvenString("OlderSim").S32(0).S32(1);
        for (int index = 0; index < 0x50; index++) builder.S16(static_cast<std::int16_t>(index + 1));
        builder.S16(5).U32(0x11112222).S32(-1).U32(0);

        builder.U32(1).S32(10).S32(9).EvenString("NewerSim").S32(0).S32(1);
        for (int index = 0; index < 0x100; index++) builder.S16(static_cast<std::int16_t>(index + 10));
        builder.S16(6).U32(0x33334444).S32(-1).U32(0);

        const auto loaded = builder.InFile("NBRS");
        const auto neighbors = Neighbors::Read(*loaded.File, loaded.Chunk());

        REQUIRE(neighbors.Entries().size() == 2);
        CHECK(neighbors.Entries()[0].Name == std::optional<std::string>("OlderSim"));
        REQUIRE(neighbors.Entries()[0].PersonData.has_value());
        CHECK(neighbors.Entries()[0].PersonData->size() == 0x50);
        CHECK(neighbors.Entries()[0].NeighborId == 5);
        CHECK(neighbors.Entries()[1].Name == std::optional<std::string>("NewerSim"));
        REQUIRE(neighbors.Entries()[1].PersonData.has_value());
        CHECK(neighbors.Entries()[1].PersonData->size() == 0x100);
        CHECK(neighbors.Entries()[1].NeighborId == 6);
    }

    TEST_CASE("NeighborhoodDataReadsSixteenValues") {
        auto builder = Persist(0x3e, "NGBH");
        for (std::int16_t index = 0; index < 16; index++) builder.S16(index);
        const auto loaded = builder.InFile("NGBH");
        const auto data = NeighborhoodData::Read(*loaded.File, loaded.Chunk());
        REQUIRE(data.Data().size() == 16);
        CHECK(data.Data()[15] == 15);
        Shorts wanted;
        for (std::int16_t index = 0; index < 16; index++) wanted.push_back(index);
        CHECK(data.ToVariables() == wanted);
    }

    TEST_CASE("NeighborhoodDataOldVersionLeavesRemainingScriptVariablesAtZero") {
        const auto loaded = Persist(0x13, "NGBH").S16(173).InFile("NGBH");
        const auto data = NeighborhoodData::Read(*loaded.File, loaded.Chunk());
        const auto variables = data.ToVariables();
        REQUIRE_FALSE(variables.empty());
        CHECK(variables[0] == 173);
        for (std::size_t index = 1; index < variables.size(); index++) CHECK(variables[index] == 0);
    }

    TEST_CASE("NeighborhoodDataReadsScriptValuesAndReportsVersion73Extension") {
        auto builder = Persist(0x49, "NGBH");
        for (int index = 0; index < 16; index++) builder.S16(static_cast<std::int16_t>(index + 100));
        builder.Raw(Base::Bytes(16));
        const auto loaded = builder.InFile("NGBH");
        const auto data = NeighborhoodData::Read(*loaded.File, loaded.Chunk());
        CHECK(data.HasUnparsedExtendedObjectList());
        Shorts wanted;
        for (std::int16_t index = 100; index < 116; index++) wanted.push_back(index);
        CHECK(data.ToVariables() == wanted);
    }

    TEST_CASE("NeighborhoodDataPreservesRepeatedInventoryGuidsAndRecordOrder") {
        auto builder = Persist(0x49, "NGBH");
        for (std::int16_t index = 0; index < 16; index++) builder.S16(index);
        builder.S32(2)
            .S32(1).S16(34).S32(3)
            .S32(0).U32(0x80000001).U16(3)
            .S32(0).U32(0x80000001).U16(9)
            .S32(8).U32(7).U16(0)
            .S32(1).S16(35).S32(1)
            .S32(7).U32(0x12345678).U16(4);
        const auto loaded = builder.InFile("NGBH");

        const auto data = NeighborhoodData::Read(*loaded.File, loaded.Chunk());

        using Items = std::vector<NeighborhoodData::InventoryItem>;
        Shorts keys;
        for (const auto& [key, items] : data.Inventories()) keys.push_back(key);
        std::sort(keys.begin(), keys.end());
        REQUIRE(keys == Shorts{34, 35});
        CHECK((data.Inventories().At(34) == Items{{0, 0x80000001, 3}, {0, 0x80000001, 9}, {8, 7, 0}}));
        REQUIRE(data.Inventories().At(35).size() == 1);
        CHECK((data.Inventories().At(35)[0] == NeighborhoodData::InventoryItem{7, 0x12345678, 4}));
    }

    TEST_CASE("HouseReadsRotationAndRoof") {
        const auto loaded = Persist(0x45, "HOUS")
            .U32(0x100).S32(1).S32(2).S32(-3).S16(2).S16(1).S16(1).F32(0.5f).EvenString("roof")
            .InFile("HOUS", 128);
        const auto house = House::Read(*loaded.File, loaded.Chunk());
        CHECK(house.Flag0x48());
        CHECK_FALSE(house.Flag0x49());
        CHECK(house.Global6F0084() == -3);
        CHECK(house.CameraRotation() == std::optional<std::int16_t>(2));
        CHECK(house.Flag0x51());
        CHECK(house.RoofPitch() == std::optional<float>(0.5f));
        CHECK(house.RoofName() == std::optional<std::string>("roof"));
    }

    TEST_CASE("SimulationStateReadsGlobalsValuesAndBudgetDays") {
        auto builder = Persist(0x45, "SIMI");
        for (std::int16_t index = 0; index < 0x40; index++) builder.S16(index);
        builder.S32(101232).S16(0).S32(5).S32(6).S32(7).S32(8).S32(4500).S32(1000).S32(2000);
        builder.U32(1);
        for (int index = 0; index < 8; index++) builder.S32(index);
        for (int day = 0; day < 5; day++) {
            builder.U32(0);
            for (int index = 0; index < 7; index++) builder.S32(0);
        }
        const auto loaded = builder.InFile("SIMI", 1);
        const auto state = SimulationState::Read(*loaded.File, loaded.Chunk());
        CHECK(state.Globals().size() == 0x40);
        CHECK(state.Field0x98() == 101232);
        CHECK(state.Field0xAC() == 6);
        CHECK(state.Field0x9C() == 4500);
        CHECK(state.Field0xA4() == 2000);
        REQUIRE(state.BudgetDays().size() == 6);
        CHECK(state.BudgetDays()[0].Values.size() == 8);
        CHECK(state.BudgetDays()[1].Values.size() == 7);
        CHECK(state.WriteChunkData() == builder.ToArray());

        const auto withNewSeed = Loaded({{"SIMI", 1, state.WriteChunkData(0xdeadbeef)}}, "roundtrip.iff");
        REQUIRE(withNewSeed.Chunks().size() == 1);
        const auto reread = SimulationState::Read(withNewSeed, withNewSeed.Chunks()[0]);
        CHECK(reread.Field0xAC() == static_cast<std::int32_t>(0xdeadbeefu));
        CHECK(reread.Globals() == state.Globals());
        REQUIRE(reread.BudgetDays().size() == state.BudgetDays().size());
        for (std::size_t day = 0; day < state.BudgetDays().size(); day++) {
            CHECK(reread.BudgetDays()[day].Valid == state.BudgetDays()[day].Valid);
            CHECK(reread.BudgetDays()[day].Values == state.BudgetDays()[day].Values);
        }
    }

    TEST_CASE("PreVersion14SimulationStateHasNoStoredRandomSeed") {
        auto builder = Persist(0x0d, "SIMI");
        for (std::int16_t index = 0; index < 0x10; index++) builder.S16(index);
        builder.U32(0).S32(0).S16(0).S32(0);
        const auto loaded = builder.InFile("SIMI", 1);

        const auto state = SimulationState::Read(*loaded.File, loaded.Chunk());

        CHECK(state.Version() == 0x0d);
        CHECK(state.Field0xAC() == 0);
    }

    TEST_CASE("SimulationStateWriterPreservesSwappedStreamAndUpdatesTheSeed") {
        constexpr int version = 0x0e;
        Base::Bytes body(12 + 0x10 * 2 + 4 + 4 + 2 + 4 + 4 + 4);
        body[0] = 1;
        BinaryPrimitives::WriteInt32LittleEndian(std::span(body).subspan(4), version);
        const auto tag = Ascii("IMIS");
        std::copy(tag.begin(), tag.end(), body.begin() + 8);
        std::size_t offset = 12;
        const auto write16 = [&](std::int16_t value) {
            BinaryPrimitives::WriteInt16BigEndian(std::span(body).subspan(offset), value);
            offset += 2;
        };
        const auto write32 = [&](std::int32_t value) {
            BinaryPrimitives::WriteInt32BigEndian(std::span(body).subspan(offset), value);
            offset += 4;
        };
        for (std::int16_t index = 0; index < 0x10; index++) write16(index);
        write32(99);
        write32(100);
        write16(101);
        write32(102);
        write32(103);
        write32(104);
        const auto loaded = ChunkBuilder().Raw(body).InFile("SIMI");
        const auto state = SimulationState::Read(*loaded.File, loaded.Chunk());

        CHECK(state.Swap());
        CHECK(state.WriteChunkData() == body);

        const auto updated = Loaded({{"SIMI", 1, state.WriteChunkData(0x12345678)}}, "swapped-roundtrip.iff");
        REQUIRE(updated.Chunks().size() == 1);
        const auto reread = SimulationState::Read(updated, updated.Chunks()[0]);
        CHECK(reread.Field0xAC() == static_cast<std::int32_t>(0x12345678u));
        CHECK(reread.StoredTime() == 104);
    }

    TEST_CASE("LotArrayDecodesRunsWithEvenPadding") {
        constexpr std::uint8_t repeatPadByte = 0xEE;
        const auto loaded = ChunkBuilder().S16(0).S16(0).S32(2).S32(3).S32(1).U32(1)
            .U16(0x8004).U8(7).U8(repeatPadByte).U16(2).U8(1).U8(2)
            .InFile("Arry", 8);
        const auto array = LotArray::Read(*loaded.File, loaded.Chunk());
        CHECK_FALSE(array.OldLayout());
        CHECK(array.Data() == B({7, 7, 7, 7, 1, 2}));
        CHECK(array.Element(1, 2)[0] == 2);
    }

    TEST_CASE("LotArrayReadsRawAndOldLayouts") {
        constexpr int legacyRowOffsetTableBytes = 10;
        const auto raw = ChunkBuilder().S16(0).S16(0).S32(1).S32(2).S32(2).U32(0).Raw(B({1, 2, 3, 4})).InFile("Arry", 0);
        CHECK(LotArray::Read(*raw.File, raw.Chunk()).Data() == B({1, 2, 3, 4}));

        const auto old = ChunkBuilder().S16(1).S16(2).S16(2).Raw(Base::Bytes(legacyRowOffsetTableBytes))
            .Raw(B({5, 6, 7, 8})).InFile("Arry", 0);
        const auto array = LotArray::Read(*old.File, old.Chunk());
        CHECK(array.OldLayout());
        CHECK(array.Data() == B({5, 6, 7, 8}));
    }

    TEST_CASE("LotArrayWritesItsShapeBackWithoutRunCoding") {
        const auto loaded = ChunkBuilder().S16(0).S16(0).S32(2).S32(3).S32(1).U32(1)
            .U16(0x8004).U8(7).U8(0xEE).U16(2).U8(1).U8(2)
            .InFile("Arry", 8);
        const auto array = LotArray::Read(*loaded.File, loaded.Chunk());
        const auto rewritten = array.ToChunkData(B({9, 8, 7, 6, 5, 4}));
        const auto again = ChunkBuilder().Raw(rewritten).InFile("Arry", 8);
        const auto reread = LotArray::Read(*again.File, again.Chunk());
        CHECK_FALSE(reread.RunLengthCoded());
        CHECK(reread.Rows() == 2);
        CHECK(reread.Width() == 3);
        CHECK(reread.ElementSize() == 1);
        CHECK(reread.Data() == B({9, 8, 7, 6, 5, 4}));
        CHECK_THROWS_AS(array.ToChunkData(Base::Bytes(5)), Base::ArgumentException);
    }

    TEST_CASE("LotArrayRejectsARunPastTheEnd") {
        const auto loaded = ChunkBuilder().S16(0).S16(0).S32(1).S32(2).S32(1).U32(1).U16(0x8003).U8(1).U8(0)
            .InFile("Arry", 0);
        CHECK_THROWS_AS(LotArray::Read(*loaded.File, loaded.Chunk()), ResourceFormatException);
    }

    TEST_CASE("TypeAttributesReadCodedFieldsWithSignExtension") {
        auto fields = FieldWriter();
        fields.Field(1, 0, 6)
            .Field(0x12345678, 3, 32)
            .Field(2, 0, 6)
            .Field(-1, 0, 5).Field(300, 2, 13);
        const auto loaded = Persist(0, "TATT").U8(1).Raw(fields.ToBytes()).InFile("TATT", 0);
        const auto attributes = TypeAttributes::Read(*loaded.File, loaded.Chunk());
        CHECK(attributes.AttributesByGuid().At(0x12345678) == Shorts{-1, 300});
    }

    TEST_CASE("TypeAttributesReadUncodedWhenTheFlagIsClear") {
        const auto loaded = Persist(0, "TATT").U8(0).U32(1).U32(7).U32(1).S16(-5).InFile("TATT", 0);
        CHECK(TypeAttributes::Read(*loaded.File, loaded.Chunk()).AttributesByGuid().At(7) == Shorts{-5});
    }

    TEST_CASE("CodedStreamReadsAStringFromTheNextWholeByte") {
        auto fields = FieldWriter();
        fields.Field(1, 0, 2);
        const auto loaded = Persist(0, "TEST").Raw(fields.ToBytes()).EvenString("ab").U8(0x84).InFile("TEST", 0);
        PersistReader stream(*loaded.File, loaded.Chunk());
        stream.BeginFieldCoding();
        CHECK(stream.Byte() == 1);
        CHECK(stream.String() == "ab");
        CHECK(stream.Int16() == 4);
    }

    TEST_CASE("FamilyHistoryWidensVersion0Values") {
        auto builder = Persist(0, "FAMh").U8(0).U32(1);
        for (std::int16_t index = 0; index < 8; index++) builder.S16(index);
        builder.S16(-2).S16(3);
        for (std::int16_t index = 0; index < 7; index++) builder.S16(index);
        for (int index = 0; index < 6; index++) builder.S16(static_cast<std::int16_t>(index - 3));
        builder.S32(100000).S32(-100000);
        for (std::int16_t index = 0; index < 5; index++) builder.S16(index);
        const auto loaded = builder.InFile("FAMh", 0);
        const auto history = FamilyHistory::Read(*loaded.File, loaded.Chunk());
        REQUIRE(history.Entries().size() == 1);
        const auto& entry = history.Entries()[0];
        CHECK(entry.Values0x10 == Ints{-2, 3});
        CHECK(entry.Values0x28 == Ints{-3, -2, -1, 0, 1, 2});
        CHECK(entry.Values0x40 == Ints{100000, -100000});
        REQUIRE(entry.Values0x48.size() > 4);
        CHECK(entry.Values0x48[4] == 4);
    }

    TEST_CASE("ObjectTypeTableStopsAtGuidZeroAndReadsVersionedFields") {
        const auto loaded = Persist(3, "objt")
            .U32(0xABCD).U32(1).U32(2).S16(1).S16(2).EvenString("*Person").S32(9)
            .U32(0).InFile("objt", 0);
        const auto table = ObjectTypeTable::Read(*loaded.File, loaded.Chunk());
        REQUIRE(table.Entries().size() == 1);
        CHECK((table.Entries()[0] == ObjectTypeEntry{0xABCD, 1, 2, 1, 2, "*Person", 9}));

        const auto old = Persist(0, "objt").U32(7).S16(4).EvenString("x").U32(0).InFile("objt", 0);
        const auto oldTable = ObjectTypeTable::Read(*old.File, old.Chunk());
        REQUIRE(oldTable.Entries().size() == 1);
        CHECK((oldTable.Entries()[0] == ObjectTypeEntry{7, 0, 0, 4, -1, "x", 0}));
    }

    TEST_CASE("ObjectTypeTableWriterPreservesVersionedFieldsAndAddsEntries") {
        for (const auto& [version, swap] : std::vector<std::pair<int, bool>>{{0, false}, {1, true}, {2, false}, {3, true}}) {
            CAPTURE(version);
            CAPTURE(swap);
            auto builder = Persist(version, "objt").U32(0x12345678);
            if (version > 0) builder.U32(4).U32(5);
            builder.S16(2);
            if (version >= 2) builder.S16(4);
            builder.EvenString("chair");
            if (version >= 3) builder.S32(42);
            const auto loaded = builder.U32(0).InFile("objt");
            const auto table = ObjectTypeTable::Read(*loaded.File, loaded.Chunk());
            CHECK(table.Write(false, "tjbo") == loaded.Chunk().Data().ToArray());
            auto entries = table.Entries();
            REQUIRE_FALSE(entries.empty());
            auto added = entries[0];
            added.Guid = 0x23456789;
            added.TypeIndex = 7;
            entries.push_back(added);
            const auto rewritten = Loaded({{"objt", 0, table.Write(swap, "tjbo", &entries)}}, "types-save.iff");
            const auto chunks = rewritten.OfType(ResourceType::Parse("objt"));
            REQUIRE(chunks.size() == 1);
            CHECK((ObjectTypeTable::Read(rewritten, *chunks[0]).Entries() == entries));
        }
    }

    TEST_CASE("LotObjectsReadTheListThenOneBlockPerObject") {
        const auto loaded = Persist(0x45, "ObjM").U8(0).S16(5).S16(2).S16(0)
            .U32(26 - PersistReader::HeaderSize).Raw(B({0xAA, 0xBB, 0xCC})).U32(0)
            .S16(7).U32(1).S16(9).EvenString("n")
            .InFile("ObjM", 1);
        const auto objects = LotObjects::Read(*loaded.File, loaded.Chunk());
        REQUIRE(objects.Objects().size() == 1);
        const auto& item = objects.Objects()[0];
        CHECK(item.ObjectId == 5);
        CHECK(item.TypeIndex == 2);
        CHECK(item.State == B({0xAA, 0xBB, 0xCC}));
        CHECK_FALSE(item.Head.has_value());
        CHECK(objects.Object0xA8() == 7);
        CHECK(objects.ObjectList0x38() == Shorts{9});
        CHECK(objects.Name() == std::optional<std::string>("n"));
        CHECK(objects.UnreadBytes() == 0);
    }

    TEST_CASE("LotObjectsRejectABlockOutsideTheChunk") {
        const auto loaded = Persist(0x45, "ObjM").U8(0).S16(5).S16(2).S16(0).U32(500).InFile("ObjM", 1);
        CHECK_THROWS_AS(LotObjects::Read(*loaded.File, loaded.Chunk()), ResourceFormatException);
    }

    TEST_CASE("LotObjectsDecodeAnObjectStateToTheBlockEnd") {
        std::vector<std::int16_t> data(0x48);
        data[1] = 2;
        auto state = ChunkBuilder().S32(1).S32(2).S32(3).S32(4).S32(48).S32(64).S32(5).S16(1)
            .S16(2).S16(3).S16(4);
        for (int index = 0; index < 8; index++) state.S16(static_cast<std::int16_t>(index));
        for (const auto value : data) state.S16(value);
        state.S16(0)
            .U32(1).S32(64).S16(5).S16(4096).S16(3).U8(1).U8(2).S16(10).S16(11).S16(12).S32(7).S16(1)
            .S32(-1).U32(2).U32(0).U32(1).S32(9).U32(2).S32(20).S32(30)
            .S16(1).S16(0).S16(6)
            .S16(1).S16(8);
        const auto objectState = ChunkBuilder().Raw(state.ToArray()).S32(99);
        auto head = Persist(0x45, "ObjM").U8(0).S16(5).S16(1).S16(0);
        const int end = head.Length() + 4 + objectState.Length();
        const auto loaded = head.U32(static_cast<std::uint32_t>(end - PersistReader::HeaderSize))
            .Raw(objectState.ToArray()).U32(0)
            .S16(0).U32(0).EvenString("").InFile("ObjM", 1);
        const auto typeLoaded = Persist(3, "objt").U32(0xABCD).U32(0).U32(0).S16(1).S16(4).EvenString("chair").S32(0)
            .U32(0).InFile("objt", 0);
        const auto types = ObjectTypeTable::Read(*typeLoaded.File, typeLoaded.Chunk());
        const auto chair = Definition(4, 0);

        const auto undecoded = LotObjects::Read(*loaded.File, loaded.Chunk(), &types);
        REQUIRE(undecoded.Objects().size() == 1);
        CHECK_FALSE(undecoded.Objects()[0].Decoded.has_value());
        const auto objects = LotObjects::Read(*loaded.File, loaded.Chunk(), &types, Find(chair));
        REQUIRE(objects.Objects().size() == 1);
        REQUIRE(objects.Objects()[0].Decoded.has_value());
        const auto& decoded = *objects.Objects()[0].Decoded;
        CHECK(decoded.Values0x108 == Ints{1, 2, 3, 4, 48, 64});
        CHECK(decoded.Value0x110 == 5);
        CHECK_FALSE(decoded.Value0x114.has_value());
        CHECK(decoded.Attributes == Shorts{3, 4});
        REQUIRE(decoded.Temps.size() > 7);
        CHECK(decoded.Temps[7] == 7);
        REQUIRE(decoded.Data.size() > 1);
        CHECK(decoded.Data[1] == 2);
        CHECK(decoded.StackSize == 64);
        REQUIRE(decoded.Stack.size() == 1);
        const auto& frame = decoded.Stack[0];
        CHECK(frame.StackObject == 5);
        CHECK(frame.Tree == 4096);
        CHECK(frame.Node == 3);
        CHECK(frame.Parameters == Shorts{10, 11});
        CHECK(frame.Locals == Shorts{12});
        CHECK(frame.Value0x08 == 7);
        CHECK(frame.CodeOwner == 1);
        REQUIRE(decoded.Relationships.size() == 2);
        CHECK_FALSE(decoded.Relationships[0].has_value());
        REQUIRE(decoded.Relationships[1].has_value());
        const auto& relationship = *decoded.Relationships[1];
        CHECK(relationship.Value0x0C == 9);
        CHECK(relationship.Values == Ints{20, 30});
        CHECK(decoded.Slots == Shorts{6});
        CHECK(decoded.Values0x34 == Shorts{8});
        CHECK(decoded.ManagerFlags == std::optional<int>(99));
        CHECK_FALSE(decoded.Person.has_value());
        CHECK_FALSE(decoded.MultiTile.has_value());

        const auto shortLoaded = Persist(0x45, "ObjM").U8(0).S16(5).S16(1).S16(0)
            .U32(static_cast<std::uint32_t>(end + 2 - PersistReader::HeaderSize)).Raw(objectState.ToArray()).S16(0).U32(0)
            .S16(0).U32(0).EvenString("").InFile("ObjM", 1);
        CHECK_THROWS_AS(LotObjects::Read(*shortLoaded.File, shortLoaded.Chunk(), &types, Find(chair)),
                        ResourceFormatException);

        const auto portalState = ChunkBuilder().Raw(state.ToArray()).S32(1).S32(2).S32(3).S32(4).S32(5).S32(6).S16(5)
            .U32(1).F32(2.5f).S32(99);
        auto portalHead = Persist(0x45, "ObjM").U8(0).S16(5).S16(1).S16(0);
        const int portalEnd = portalHead.Length() + 4 + portalState.Length();
        const auto portalLoaded = portalHead.U32(static_cast<std::uint32_t>(portalEnd - PersistReader::HeaderSize))
            .Raw(portalState.ToArray()).U32(0).S16(0).U32(0).EvenString("").InFile("ObjM", 1);
        const auto portalObjects =
            LotObjects::Read(*portalLoaded.File, portalLoaded.Chunk(), &types, Find(Definition(8, 3)));
        REQUIRE(portalObjects.Objects().size() == 1);
        REQUIRE(portalObjects.Objects()[0].Decoded.has_value());
        const auto& portal = *portalObjects.Objects()[0].Decoded;
        REQUIRE(portal.MultiTile.has_value());
        const auto& tile = *portal.MultiTile;
        CHECK(tile.Value0x1A0 == 1);
        CHECK(tile.Value0x1A4 == 2);
        CHECK(tile.Value0x1A8 == std::optional<int>(3));
        CHECK(tile.Value0x194 == 4);
        CHECK(tile.Value0x198 == 5);
        CHECK(tile.Value0x19C == 6);
        CHECK(tile.LeadObject == 5);
        CHECK(tile.PortalValues == std::optional<std::vector<float>>(std::vector<float>{2.5f}));
        CHECK(portal.ManagerFlags == std::optional<int>(99));
    }

    TEST_CASE("ObjectClassFollowsTheDefinitionTypeAndMasterId") {
        const std::vector<std::tuple<int, int, std::optional<ObjectClass>>> cases{
            {2, 0, ObjectClass::Person},     {4, 0, ObjectClass::Object},          {8, 0, std::nullopt},
            {9, 0, std::nullopt},            {8, 1, ObjectClass::Portal},          {2, 1, ObjectClass::MultiTileObject}};
        for (const auto& [type, masterId, expected] : cases) {
            CAPTURE(type);
            CAPTURE(masterId);
            CHECK((LotObjects::ClassOf(Definition(static_cast<std::uint16_t>(type),
                                                  static_cast<std::uint16_t>(masterId))) == expected));
        }
    }

    TEST_CASE("PlaceholderDefinitionsAreTheFourSimsExeSubstitutes") {
        CHECK(LotObjects::IsPlaceholder(0x3C08965F));
        CHECK(LotObjects::IsPlaceholder(0x7BEA0977));
        CHECK_FALSE(LotObjects::IsPlaceholder(0xABCD));
    }
}
