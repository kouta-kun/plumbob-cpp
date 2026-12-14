#include <doctest.h>

#include <algorithm>
#include <cstdint>

#include "ChunkBuilder.hpp"
#include "SimsEngine/Formats/LotArray.hpp"
#include "SimsEngine/Formats/ResourceMap.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;
using SimsEngine::World::LotFloors;

namespace {
Base::Bytes Array(int elementSize, const Base::Bytes& data) {
    return ChunkBuilder().S16(0).S16(0).S32(64).S32(64).S32(elementSize).S32(0).Raw(data).ToArray();
}
}  // namespace

// UpperRoomClassificationUsesTheWholeFloorWord waits for RoomMap.
TEST_SUITE("LotFloorsTests") {
    TEST_CASE("DynamicPatternPromotesWithoutTruncatingOtherCellsOrChangingLegacyPlane") {
        for (const int level : {1, 2}) {
            const auto legacyId = static_cast<std::uint16_t>(level == 1 ? 1 : 101);
            const auto advancedId = static_cast<std::uint16_t>(legacyId + 10);
            Base::Bytes data(64 * 64);
            data[4 * 64 + 5] = 29;
            const IffFile original(ChunkBuilder::File({{"Arry", legacyId, Array(1, data)},
                                                       {"KEEP", 7, B({42})},
                                                       {"rsmp", 0, ResourceMap::Write({})}}),
                                   "legacy-floor.iff");
            auto floors = LotFloors::Read(original, level);
            floors.Set(9, 12, 256);
            floors.Set(12, 9, 65533);

            const auto saved = floors.WriteTo(original);
            auto loaded = LotFloors::Read(IffFile(saved.Bytes(), "native-save.iff"), level);

            CHECK(loaded.At(9, 12) == 256);
            CHECK(loaded.At(12, 9) == 65533);
            CHECK(loaded.At(4, 5) == 29);
            CHECK(loaded.At(5, 4) == 0);
            CHECK(original.Find(ResourceType::Parse("Arry"), legacyId)->Data().ToArray() ==
                  saved.Find(ResourceType::Parse("Arry"), legacyId)->Data().ToArray());
            CHECK(saved.Find(ResourceType::Parse("KEEP"), 7)->Data().ToArray() == B({42}));
            const auto* advanced = saved.Find(ResourceType::Parse("Arry"), advancedId);
            REQUIRE(advanced != nullptr);
            CHECK(LotArray::Read(saved, *advanced).ElementSize() == 2);
            const auto index = ResourceMap::Read(*saved.Find(ResourceType::Rsmp, 0));
            const auto group = std::find_if(index.begin(), index.end(),
                                            [](const auto& g) { return g.Type == ResourceType::Parse("Arry"); });
            REQUIRE(group != index.end());
            const auto indexed = std::find_if(group->Entries.begin(), group->Entries.end(),
                                              [&](const auto& entry) { return entry.Id == advancedId; });
            REQUIRE(indexed != group->Entries.end());
            CHECK(advanced->Offset == indexed->Offset);
            loaded.Set(9, 12, 1);
            const auto edited = loaded.WriteTo(saved);
            CHECK(LotFloors::Read(edited, level).At(9, 12) == 1);
            CHECK(LotFloors::Read(edited, level).At(12, 9) == 65533);
            const auto arrays = edited.OfType(ResourceType::Parse("Arry"));
            CHECK(std::count_if(arrays.begin(), arrays.end(),
                                [&](const IffChunk* chunk) { return chunk->Id == advancedId; }) == 1);
        }
    }

    TEST_CASE("ByteOnlyEditsRetainTheirExistingPlane") {
        const IffFile original(ChunkBuilder::File({{"Arry", 1, Array(1, Base::Bytes(64 * 64))}}), "byte-floor.iff");
        auto floors = LotFloors::Read(original, 1);
        floors.Set(3, 8, 29);
        const auto saved = floors.WriteTo(original);
        CHECK(saved.Find(ResourceType::Parse("Arry"), 11) == nullptr);
        CHECK(LotFloors::Read(saved, 1).At(3, 8) == 29);
    }
}
