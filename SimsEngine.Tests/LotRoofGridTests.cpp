#include <doctest.h>

#include <functional>
#include <string>
#include <vector>

#include "SimsEngine/Simulation/LotGeometry.hpp"
#include "SimsEngine/World/LotRoofGrid.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsEngine/World/RoofFootprint.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsEngine.Tests/ChunkBuilder.hpp"

// AlternateBuildTypeThreeRequiresUpperOccupancyAndUsesGroundObjects and
// VisibleCategoryEightOverridesOutsideForNonzeroRoomAndRebuildClearsIt need live objects.
using namespace SimsEngine::World;
using SimsEngine::Formats::IffFile;
using SimsEngine::Tests::ChunkBuilder;

namespace {

struct Options {
    bool Diagonal = false;
    bool Partition = false;
    std::function<Base::Bytes(int, int)> Terrain{};
    std::function<std::uint16_t(int, int)> UpperFloor{};
    bool OmitUpperFloorPlanes = false;
};

Base::Bytes Layer(int size, const std::function<Base::Bytes(int, int)>& value) {
    ChunkBuilder body;
    body.S16(0).S16(0).S32(64).S32(64).S32(size).U32(0);
    for (int x = 0; x < 64; x++)
        for (int y = 0; y < 64; y++) body.Raw(value(x, y));
    return body.ToArray();
}

IffFile Lot(const Options& options = {}) {
    const auto walls = [&](int x, int y) {
        std::uint8_t bits = 0;
        if (options.Partition) {
            if (x == 9) bits |= 4;
            if (x == 10) bits |= 1;
        } else {
            if (y >= 4 && y <= 8) {
                if (x == 4 || x == 9) bits |= 1;
                if (x == 3 || x == 8) bits |= 4;
            }
            if (x >= 4 && x <= 8) {
                if (y == 4 || y == 9) bits |= 2;
                if (y == 3 || y == 8) bits |= 8;
            }
            if (options.Diagonal && x == 4 && y == 4) bits |= 0x10;
        }
        return Base::Bytes{bits, 0x0f, 1, 1, 0, 0, 0, 0};
    };
    const auto terrain = options.Terrain ? options.Terrain : [](int, int) { return Base::Bytes{0, 0, 0, 0}; };
    std::vector<ChunkBuilder::Chunk> chunks{
        {"Arry", 0, Layer(4, terrain)},
        {"Arry", 1, Layer(1, [](int, int) { return Base::Bytes{0}; })},
        {"Arry", 2, Layer(8, walls)},
        {"Arry", 8, Layer(1,
                          [](int x, int y) {
                              const bool inside = x >= 4 && x <= 8 && y >= 4 && y <= 8;
                              return Base::Bytes{static_cast<std::uint8_t>(inside ? 0x10 : 0x14)};
                          })},
        {"Arry", 102, Layer(8, walls)}};
    if (!options.OmitUpperFloorPlanes) {
        chunks.push_back({"Arry", 101, Layer(1, [](int, int) { return Base::Bytes{0}; })});
        chunks.push_back({"Arry", 111, Layer(2, [&](int x, int y) {
                              const std::uint16_t value = options.UpperFloor ? options.UpperFloor(x, y) : 0;
                              return Base::Bytes{static_cast<std::uint8_t>(value),
                                                 static_cast<std::uint8_t>(value >> 8)};
                          })});
    }
    return IffFile(ChunkBuilder::File(chunks), "roof.iff");
}

std::uint16_t FloorAtSixFive(int x, int y) { return x == 6 && y == 5 ? 256 : 0; }

void Tile(const RoofGrid& grid, int x, int y, bool roofed, bool blocked = false) {
    for (int dy = 0; dy < 2; dy++)
        for (int dx = 0; dx < 2; dx++) {
            CHECK(grid.Has(2 * y + dy, 2 * x + dx) == roofed);
            CHECK(((grid.Flags(2 * y + dy, 2 * x + dx) & 8) != 0) == blocked);
        }
}

}  // namespace

TEST_SUITE("LotRoofGridTests") {
    TEST_CASE("OutsideStateComesFromTileFlagBitTwoAtTheRoomsFirstTile") {
        const auto map = RoomMap::Build(Lot(), 1, 64, 64);

        CHECK_FALSE(map.IsOutside(map.RoomAt(6, 6)));
        CHECK(map.IsOutside(map.RoomAt(0, 0)));
    }

    TEST_CASE("RoomSeedsFourCellsPerTileAndBuildAddsEaves") {
        const auto lot = Lot();
        const auto seed = LotRoofGrid::Seed(lot, 1, {});
        Tile(seed, 5, 6, true);
        Tile(seed, 6, 5, true);
        Tile(seed, 3, 6, false);
        const auto plan = LotRoofGrid::Build(lot, 1, {});
        CHECK(plan.Has(12, 7));
        CHECK_FALSE(plan.Has(12, 6));
        CHECK(plan.Height(12, 12) > 0);
    }

    TEST_CASE("OneSlopedTileSuppressesTheWholeRoomButDifferentFlatTileHeightsDoNot") {
        const auto slope = Lot({.Terrain = [](int x, int y) {
            return Base::Bytes{static_cast<std::uint8_t>(x == 6 && y == 6 ? 1 : 0), 0, 0, 0};
        }});
        Tile(LotRoofGrid::Seed(slope, 1, {}), 5, 5, false);
        Tile(LotRoofGrid::Build(slope, 1, {}), 5, 5, false);
        const auto stepped = Lot({.Terrain = [](int x, int y) {
            const auto h = static_cast<std::uint8_t>(x == 6 && y == 6 ? 1 : 0);
            return Base::Bytes{h, h, h, h};
        }});
        Tile(LotRoofGrid::Seed(stepped, 1, {}), 5, 5, true);
    }

    TEST_CASE("EitherAdjacentRoomRoofsAllFourCellsOfADiagonalTile") {
        const auto lot = Lot({.Diagonal = true});
        const auto rooms = RoomMap::Build(lot, 1, 64, 64);
        CHECK(rooms.RoomAt(4, 4) == RoomMap::NoRoom);
        const auto pair = rooms.AdjacentRoomsAtTile(4, 4);
        REQUIRE(pair.has_value());
        CHECK(rooms.IsOutside(pair->first) != rooms.IsOutside(pair->second));
        Tile(LotRoofGrid::Seed(lot, 1, {}), 4, 4, true);
    }

    TEST_CASE("UpperFloorWordBlocksLowerRoofAndGrowthButNotTheUpperRoof") {
        const auto lot = Lot({.UpperFloor = FloorAtSixFive});
        Tile(LotRoofGrid::Seed(lot, 1, {}), 6, 5, false, true);
        Tile(LotRoofGrid::Build(lot, 1, {}), 6, 5, false, true);
        Tile(LotRoofGrid::Seed(lot, 1, {}), 5, 6, true);
        Tile(LotRoofGrid::Seed(lot, 2, {}), 6, 5, true);
    }

    TEST_CASE("OmittedUpperFloorPlaneDoesNotBlockLowerRoof") {
        Tile(LotRoofGrid::Seed(Lot({.OmitUpperFloorPlanes = true}), 1, {}), 6, 5, true);
    }

    // From ProceduralRoofBoundsTests.
    TEST_CASE("MultiStoryRoofPlacementAltitudeSeparation") {
        const auto lot = Lot({.UpperFloor = FloorAtSixFive});
        CHECK_FALSE(LotRoofGrid::Seed(lot, 1, {}).Has(2 * 5, 2 * 6));
        CHECK(LotRoofGrid::Seed(lot, 2, {}).Has(2 * 5, 2 * 6));
        CHECK_THROWS_AS(LotRoofGrid::Seed(lot, 0, {}), Base::ArgumentOutOfRangeException);
        CHECK_THROWS_AS(LotRoofGrid::Seed(lot, SimsEngine::Simulation::LotGeometry::MaxSupportedStories + 1, {}),
                        Base::ArgumentOutOfRangeException);
    }

    TEST_CASE("RoomsMostlyUnderAHandDrawnRoofGetNoAutomaticRoof") {
        const auto lot = Lot();
        auto corner = LotRoofPlan::Read(lot);
        corner.Add({1, 4, 4, 2, 2, RoofShape::Gable, 0});
        Tile(LotRoofGrid::Seed(corner.WriteTo(lot), 1, {}), 6, 6, true);

        auto dormer = LotRoofPlan::Read(lot);
        dormer.Add({1, 4, 4, 5, 5, RoofShape::Dormer, 0});
        Tile(LotRoofGrid::Seed(dormer.WriteTo(lot), 1, {}), 6, 6, true);

        auto whole = LotRoofPlan::Read(lot);
        whole.Add({1, 4, 4, 5, 5, RoofShape::Gable, 0});
        const auto covered = whole.WriteTo(lot);
        Tile(LotRoofGrid::Seed(covered, 1, {}), 6, 6, false);
        Tile(LotRoofGrid::Build(covered, 1, {}), 6, 6, false);
        CHECK(RoofFootprint::AutoRoofs(covered, 1, {}, AutoRoofStyle::Gable).empty());
        CHECK_FALSE(RoofFootprint::AutoRoofs(lot, 1, {}, AutoRoofStyle::Gable).empty());
    }

    TEST_CASE("AutomaticGableWrapsEndBayIntoItsGable") {
        std::vector<RoofFootprint::Piece> pieces{{23, 23, 3, 9, 1, false}, {26, 28, 1, 4, 0, true}};
        RoofFootprint::WrapBays(pieces);
        CHECK(pieces == std::vector<RoofFootprint::Piece>{{23, 23, 3, 7, 1, false}, {23, 28, 4, 4, 0, true}});
    }

    TEST_CASE("AutomaticGableWrapsEndBayListedBeforeItsGable") {
        std::vector<RoofFootprint::Piece> pieces{
            {10, 10, 2, 6, 0, false}, {4, 9, 3, 1, 0, true}, {4, 10, 9, 4, 0, false}};
        RoofFootprint::WrapBays(pieces);
        CHECK(pieces == std::vector<RoofFootprint::Piece>{
                            {10, 10, 2, 6, 0, false}, {4, 9, 3, 5, 0, true}, {6, 10, 7, 4, 0, false}});
    }

    TEST_CASE("AutomaticGableLeavesMidSideBayAlone") {
        std::vector<RoofFootprint::Piece> pieces{{10, 10, 4, 12, 1, false}, {14, 14, 1, 3, 0, true}};
        RoofFootprint::WrapBays(pieces);
        CHECK(pieces == std::vector<RoofFootprint::Piece>{{10, 10, 4, 12, 1, false}, {14, 14, 1, 3, 0, true}});
    }
}
