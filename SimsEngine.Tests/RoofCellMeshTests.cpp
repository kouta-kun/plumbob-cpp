#include <doctest.h>

#include <algorithm>
#include <limits>
#include <set>
#include <utility>
#include <vector>

#include "Base/Exceptions.hpp"
#include "SimsEngine/World/RoofCellMesh.hpp"

using namespace SimsEngine::World;

TEST_SUITE("RoofCellMeshTests") {
    TEST_CASE("ResourceBranchesHaveSourceTriangleCountsAndPitchOnlyChangesHeight") {
        const std::pair<int, int> cases[] = {{256, 4}, {264, 5}, {265, 4}, {266, 6}, {270, 6},
                                             {271, 8}, {3, 2},   {4, 2},   {9, 2},   {13, 2}};
        for (const auto& [resource, triangles] : cases) {
            CAPTURE(resource);
            const auto flat = RoofCellMesh::Build(resource, 0);
            auto sloped = RoofCellMesh::Build(resource, 2);
            CHECK(static_cast<int>(sloped.size()) == triangles * 3);
            float highest = 0;
            for (const auto& vertex : flat) CHECK(vertex.Height == 0);
            for (const auto& vertex : sloped) highest = std::max(highest, vertex.Height);
            CHECK(highest == (resource < 256 ? 1.0f : 0.5f));
            for (const auto& vertex : sloped) {
                CHECK((vertex.X >= 0 && vertex.X <= 0.5f));
                CHECK((vertex.Y >= 0 && vertex.Y <= 0.5f));
                CHECK((vertex.U >= 0 && vertex.U <= 1));
                CHECK((vertex.V >= 0 && vertex.V <= 1));
            }
            for (auto& vertex : sloped) vertex.Height = 0;
            CHECK(flat == sloped);
        }
    }

    TEST_CASE("ApexResourceHasFourFacesMeetingAtTheSourceCentreAndSeparateTextureSeams") {
        const auto vertices = RoofCellMesh::Build(256, 1);
        const auto has = [&](const RoofMeshVertex& v) { return std::count(vertices.begin(), vertices.end(), v); };
        CHECK(has({0.25f, 0.25f, 0.25f, 0.5f, 0.5f}) == 4);
        CHECK(has({0, 0, 0, 1, 1}) > 0);
        CHECK(has({0, 0, 0, 0, 1}) > 0);
    }

    TEST_CASE("SecondKindThreeIsTheSourcePlaneWithTwoHighCorners") {
        const std::vector<RoofMeshVertex> expected = {
            {0, 0, 0, 1, 1}, {0.5f, 0.5f, 0.5f, 0, 0}, {0.5f, 0.5f, 0, 1, 0},
            {0, 0, 0, 1, 1}, {0, 0, 0.5f, 0, 1}, {0.5f, 0.5f, 0.5f, 0, 0},
        };
        CHECK(expected == RoofCellMesh::Build(3, 1));
    }

    TEST_CASE("AdjacentPlannedCellsMeetAtTheSameHeightOnTheirSharedEdges") {
        for (const int footprint : {0, 1, 2, 3}) {
            CAPTURE(footprint);
            RoofGrid grid(16);
            for (int row = 4; row <= 10; row++)
                for (int column = 4; column <= 10; column++) {
                    const bool roofed = footprint == 1   ? column < 10
                                        : footprint == 2 ? row <= 7 || column <= 7
                                        : footprint == 3 ? row != 7 || column != 7
                                                         : true;
                    grid.Seed(row, column, roofed, !roofed);
                }
            grid.Plan(false);
            for (int row = 2; row < 13; row++)
                for (int column = 2; column < 13; column++) {
                    const auto cell = RoofCellMesh::Build(grid, row, column, 1);
                    for (std::size_t i = 0; i < cell.size(); i += 3) {
                        const auto a = cell[i], b = cell[i + 1], c = cell[i + 2];
                        const float upwardArea = (b.Y - a.Y) * (c.X - a.X) - (b.X - a.X) * (c.Y - a.Y);
                        CHECK_MESSAGE(upwardArea >= 0, "Axis conversion must preserve upward-facing winding");
                    }
                    for (const auto& [dy, dx] : {std::pair<int, int>{0, 1}, std::pair<int, int>{1, 0}}) {
                        const auto neighbour = RoofCellMesh::Build(grid, row + dy, column + dx, 1);
                        if (cell.empty() || neighbour.empty()) continue;
                        const float edge = (dx == 1 ? column + 1 : row + 1) * 0.5f;
                        const auto along = [&, dx = dx](const std::vector<RoofMeshVertex>& vertices) {
                            std::set<std::pair<float, float>> result;
                            for (const auto& vertex : vertices)
                                if ((dx == 1 ? vertex.X : vertex.Y) == edge)
                                    result.insert({dx == 1 ? vertex.Y : vertex.X, vertex.Height});
                            return result;
                        };
                        CHECK(along(cell) == along(neighbour));
                    }
                }
        }
    }

    TEST_CASE("MissingResourceAndInvalidInputsDoNotInventGeometry") {
        CHECK(RoofCellMesh::Build(255, 1).empty());
        CHECK_THROWS_AS(RoofCellMesh::Build(257, 1), Base::ArgumentOutOfRangeException);
        CHECK_THROWS_AS(RoofCellMesh::Build(256, std::numeric_limits<float>::quiet_NaN()),
                        Base::ArgumentOutOfRangeException);
        CHECK_THROWS_AS(RoofCellMesh::Build(256, -1), Base::ArgumentOutOfRangeException);
    }
}
