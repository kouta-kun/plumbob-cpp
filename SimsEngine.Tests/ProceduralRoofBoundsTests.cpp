#include <doctest.h>

#include <limits>
#include <utility>

#include "Base/Exceptions.hpp"
#include "SimsEngine/World/LotRoof.hpp"
#include "SimsEngine/World/RoofCellMesh.hpp"
#include "SimsEngine/World/RoofGrid.hpp"
#include "SimsEngine.Tests/ChunkBuilder.hpp"

// MultiStoryRoofPlacementAltitudeSeparation needs LotRoofGrid and the two RoofSunDirection tests the renderer.
using namespace SimsEngine::World;
using SimsEngine::Formats::IffFile;
using SimsEngine::Tests::ChunkBuilder;

TEST_SUITE("ProceduralRoofBoundsTests") {
    TEST_CASE("PitchIsStrictlyClampedToZeroThroughTwo") {
        const std::pair<float, float> cases[] = {{-1.0f, 0.0f}, {-0.01f, 0.0f}, {0.0f, 0.0f}, {0.5f, 0.5f},
                                                 {1.0f, 1.0f},  {2.0f, 2.0f},   {2.5f, 2.0f}, {10.0f, 2.0f}};
        for (const auto& [input, expected] : cases) {
            CAPTURE(input);
            auto roof = LotRoof::Read(IffFile(ChunkBuilder::File({}), "empty.iff"));
            CHECK(roof.Pitch() == LotRoof::DefaultPitch);
            CHECK(LotRoof::MaxPitch == 2.0f);

            roof.SetPitch(input);
            CHECK(roof.Pitch() == expected);

            CHECK_FALSE(RoofCellMesh::Build(256, roof.Pitch()).empty());
        }
    }

    TEST_CASE("RoofCellMeshRejectsInvalidPitchesOutsideBounds") {
        CHECK_THROWS_AS(RoofCellMesh::Build(256, -0.01f), Base::ArgumentOutOfRangeException);
        CHECK_THROWS_AS(RoofCellMesh::Build(256, 2.01f), Base::ArgumentOutOfRangeException);
        CHECK_THROWS_AS(RoofCellMesh::Build(256, std::numeric_limits<float>::quiet_NaN()),
                        Base::ArgumentOutOfRangeException);
    }

    TEST_CASE("RoofVerticesDoNotEscapeLotBoundaries") {
        constexpr int halfTileCellsPerLotSide = 64 * 2;
        RoofGrid grid(halfTileCellsPerLotSide);

        for (int r = 2; r <= 6; r++)
            for (int c = 2; c <= 6; c++) grid.Seed(r, c, true, false);

        for (int r = 120; r <= 125; r++)
            for (int c = 120; c <= 125; c++) grid.Seed(r, c, true, false);

        grid.Plan(false);

        for (int row = 1; row < 127; row++)
            for (int column = 1; column < 127; column++) {
                if (!grid.Has(row, column)) continue;
                for (const auto& v : RoofCellMesh::Build(grid, row, column, 1.0f)) {
                    CHECK((v.X >= 0.0f && v.X <= 64.0f));
                    CHECK((v.Y >= 0.0f && v.Y <= 64.0f));
                    CHECK((v.Height >= 0.0f && v.Height <= 64.0f));
                }
            }
    }

    TEST_CASE("RoofRelaxationSolverConvergesWithinMaxRounds") {
        RoofGrid grid(24);
        for (int r = 4; r <= 14; r++)
            for (int c = 4; c <= 8; c++) grid.Seed(r, c, true, false);

        for (int r = 10; r <= 14; r++)
            for (int c = 9; c <= 16; c++) grid.Seed(r, c, true, false);

        grid.Plan(false);

        for (int r = 1; r < 23; r++)
            for (int c = 1; c < 23; c++) {
                if (!grid.Has(r, c)) continue;
                CHECK((grid.Height(r, c) >= 0 && grid.Height(r, c) <= 10));
                CHECK((grid.Shape(r, c) >= 0 && grid.Shape(r, c) <= 15));
                const auto [meshId, quarterTurns] = grid.MeshResource(r, c);
                CHECK(meshId > 0);
                CHECK((quarterTurns >= 0 && quarterTurns <= 3));
            }
    }

    TEST_CASE("EdgeEavesExpandBeyondEnclosedRooms") {
        RoofGrid grid(32);
        for (int r = 10; r <= 20; r++)
            for (int c = 10; c <= 20; c++) grid.Seed(r, c, true, false);

        grid.Seed(9, 10, false, true);

        CHECK_FALSE(grid.Has(9, 15));
        CHECK_FALSE(grid.Has(21, 15));
        CHECK_FALSE(grid.Has(15, 9));
        CHECK_FALSE(grid.Has(15, 21));

        grid.Plan(false);

        CHECK(grid.Has(9, 15));
        CHECK(grid.Has(21, 15));
        CHECK(grid.Has(15, 9));
        CHECK(grid.Has(15, 21));
        CHECK((grid.Flags(9, 15) & 4) != 0);

        CHECK_FALSE(grid.Has(9, 10));

        CHECK_FALSE(grid.Has(8, 15));
        CHECK_FALSE(grid.Has(22, 15));
        CHECK_FALSE(grid.Has(15, 8));
        CHECK_FALSE(grid.Has(15, 22));
    }
}
