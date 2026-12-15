#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include "SimsEngine/World/LotRoofCoverage.hpp"
#include "SimsEngine/World/LotRoofPlan.hpp"
#include "SimsEngine/World/RoofFootprint.hpp"
#include "SimsEngine/World/RoofShade.hpp"
#include "SimsEngine/World/RoofShapeMesh.hpp"
#include "SimsEngine.Tests/ChunkBuilder.hpp"

using namespace SimsEngine::World;
using SimsEngine::Formats::IffFile;
using SimsEngine::Tests::ChunkBuilder;

namespace {

using Vertices = std::vector<RoofMeshVertex>;
using Roofs = std::vector<DrawnRoof>;

IffFile EmptyLot() { return IffFile(ChunkBuilder::File({}), "roof_plan.iff"); }

// Assert.Equal(expected, actual, 4) and the like.
bool Close(float expected, float actual, int precision = 4) {
    const double scale = std::pow(10.0, precision);
    return std::nearbyint(expected * scale) == std::nearbyint(actual * scale);
}

template <typename Predicate>
bool All(const Vertices& vertices, Predicate predicate) {
    return std::all_of(vertices.begin(), vertices.end(), predicate);
}

template <typename Predicate>
bool Any(const Vertices& vertices, Predicate predicate) {
    return std::any_of(vertices.begin(), vertices.end(), predicate);
}

template <typename Selector>
float Lowest(const Vertices& vertices, Selector selector) {
    float result = selector(vertices.at(0));
    for (const auto& v : vertices) result = std::min(result, selector(v));
    return result;
}

template <typename Selector>
float Highest(const Vertices& vertices, Selector selector) {
    float result = selector(vertices.at(0));
    for (const auto& v : vertices) result = std::max(result, selector(v));
    return result;
}

float X(const RoofMeshVertex& v) { return v.X; }
float Y(const RoofMeshVertex& v) { return v.Y; }
float H(const RoofMeshVertex& v) { return v.Height; }

void AssertTrim(const Vertices& trim, const DrawnRoof& roof, float depth) {
    REQUIRE_FALSE(trim.empty());
    CHECK(trim.size() % 6 == 0);
    const float cx = roof.X + roof.Width / 2.0f, cy = roof.Y + roof.Depth / 2.0f;
    for (std::size_t i = 0; i < trim.size(); i += 3) {
        const auto a = trim[i], b = trim[i + 1], c = trim[i + 2];
        const float e1X = b.X - a.X, e1H = b.Height - a.Height, e1Y = b.Y - a.Y;
        const float e2X = c.X - a.X, e2H = c.Height - a.Height, e2Y = c.Y - a.Y;
        const float nx = e1H * e2Y - e1Y * e2H;
        const float ny = e1X * e2H - e1H * e2X;
        const float mx = (a.X + b.X + c.X) / 3 - cx;
        const float my = (a.Y + b.Y + c.Y) / 3 - cy;
        CHECK(nx * mx + ny * my > 0);
    }
    for (const auto& top : trim) {
        if (top.V != 0.0f) continue;
        CHECK(Any(trim, [&](const RoofMeshVertex& bottom) {
            return bottom.V == 1.0f && bottom.X == top.X && bottom.Y == top.Y &&
                   std::abs(top.Height - bottom.Height - depth) < 1e-4f;
        }));
        CHECK(Any(trim, [&](const RoofMeshVertex& split) {
            return split.V == RoofShapeMesh::TrimShingleShare && split.X == top.X && split.Y == top.Y &&
                   std::abs(top.Height - split.Height - depth * RoofShapeMesh::TrimShingleShare) < 1e-4f;
        }));
    }
}

}  // namespace

TEST_SUITE("DrawnRoofTests") {
    TEST_CASE("DrawnRoofsCoverTheirFootprintAndEavesForShelter") {
        auto plan = LotRoofPlan::Read(EmptyLot());
        plan.SetAuto(AutoRoofStyle::None);
        plan.Add({1, 10, 12, 3, 2, RoofShape::Shed, 2});
        const auto coverage = LotRoofCoverage::Build(plan.WriteTo(EmptyLot()), 1, {}).At(1);

        CHECK_FALSE(coverage->Classic().has_value());
        CHECK(coverage->HasShaped(24, 20));
        CHECK(coverage->HasShaped(23, 19));
        CHECK(coverage->HasShaped(28, 26));
        CHECK_FALSE(coverage->HasShaped(29, 26));
        CHECK_FALSE(coverage->HasShaped(24, 18));
    }

    TEST_CASE("LShapedFootprintRunsTheWingRidgeIntoTheMainRoof") {
        constexpr int size = 16;
        std::vector<bool> mask(size * size);
        for (int y = 2; y < 6; y++)
            for (int x = 2; x < 12; x++) mask[y * size + x] = true;
        for (int y = 6; y < 12; y++)
            for (int x = 2; x < 6; x++) mask[y * size + x] = true;

        const auto cover = RoofFootprint::Cover(mask, size);

        REQUIRE(cover.size() == 2);
        CHECK(cover[0] == RoofFootprint::Rect{2, 2, 10, 4, 0});
        CHECK(cover[1] == RoofFootprint::Rect{2, 4, 4, 8, 1});
    }

    TEST_CASE("NarrowSideStripGetsAParallelGableThatStaysBelowTheMainRidge") {
        constexpr int size = 16;
        std::vector<bool> mask(size * size);
        for (int y = 2; y < 11; y++)
            for (int x = 3; x < 6; x++) mask[y * size + x] = true;
        for (int y = 2; y < 6; y++) mask[y * size + 2] = true;

        const auto cover = RoofFootprint::Cover(mask, size);

        REQUIRE(cover.size() == 2);
        CHECK(cover[0] == RoofFootprint::Rect{3, 2, 3, 9, 1});
        CHECK(cover[1] == RoofFootprint::Rect{2, 2, 1, 4, 1});
    }

    TEST_CASE("WideFrontBayCrossesIntoMainRoofAndUpperFloorNotchDoesNotSpawnAStub") {
        constexpr int size = 16;
        std::vector<bool> mask(size * size);
        std::vector<bool> blocked(size * size);
        for (int y = 8; y < 13; y++)
            for (int x = 2; x < 9; x++) mask[y * size + x] = true;
        for (int y = 6; y < 8; y++)
            for (int x = 5; x < 9; x++) mask[y * size + x] = true;
        for (int y = 2; y < 5; y++)
            for (int x = 7; x < 12; x++) mask[y * size + x] = true;
        mask[5 * size + 7] = true;
        for (int x = 8; x < 12; x++) blocked[5 * size + x] = true;

        const auto cover = RoofFootprint::Cover(mask, size, blocked);

        REQUIRE(cover.size() == 3);
        const auto contains = [&](const RoofFootprint::Rect& rect) {
            return std::find(cover.begin(), cover.end(), rect) != cover.end();
        };
        CHECK(contains({2, 8, 7, 5, 0}));
        CHECK(contains({7, 2, 5, 4, 0}));
        CHECK(contains({5, 6, 4, 4, 1}));
    }

    TEST_CASE("PlanRoundTripsThroughTheLotAndDisappearsWhenDefault") {
        const auto lot = EmptyLot();
        auto plan = LotRoofPlan::Read(lot);
        CHECK(plan.IsDefault());
        CHECK(plan.SetAuto(AutoRoofStyle::Gable));
        CHECK(plan.Add(DrawnRoof{2, 10, 12, 6, 4, RoofShape::Shed, 3}));
        CHECK(plan.Add(DrawnRoof{2, 11, 12, 1, 2, RoofShape::Dormer, 1, 1.0f}));
        CHECK_FALSE(plan.Add(DrawnRoof{2, 10, 12, 6, 4, RoofShape::Shed, 3}));
        const auto written = plan.WriteTo(lot);

        auto read = LotRoofPlan::Read(written);
        CHECK(read.Auto() == AutoRoofStyle::Gable);
        CHECK(read.Roofs() == Roofs{DrawnRoof{2, 10, 12, 6, 4, RoofShape::Shed, 3},
                                    DrawnRoof{2, 11, 12, 1, 2, RoofShape::Dormer, 1, 1.0f}});

        CHECK(read.Erase(2, 11, 13, 3, 3) == 2);
        read.SetAuto(AutoRoofStyle::Classic);
        CHECK(read.WriteTo(written).Find(LotRoofPlan::ChunkType, LotRoofPlan::ChunkId) == nullptr);
    }

    TEST_CASE("DormerWindowAndHeightSurviveTheLotAndOlderPlansStillRead") {
        const auto lot = EmptyLot();
        auto plan = LotRoofPlan::Read(lot);
        const DrawnRoof dormer{1, 8, 9, 1, 3, RoofShape::Dormer, 1, 0.6f, 0x2a8dc448, 1.8f};
        CHECK(plan.Add(dormer));
        CHECK(LotRoofPlan::Read(plan.WriteTo(lot)).Roofs() == Roofs{dormer});

        const Base::Bytes older = {1, static_cast<std::uint8_t>(AutoRoofStyle::None), 1, 0, 2, 10, 12, 6, 4,
                                   static_cast<std::uint8_t>(RoofShape::Gable), 1, 0};
        const auto legacy = LotRoofPlan::Read(
            lot.WithAddedOrReplacedChunk(LotRoofPlan::ChunkType, LotRoofPlan::ChunkId, older));
        CHECK(legacy.Auto() == AutoRoofStyle::None);
        CHECK(legacy.Roofs() == Roofs{DrawnRoof{2, 10, 12, 6, 4, RoofShape::Gable, 1}});
    }

    TEST_CASE("RoofTrimIsSavedWithThePlanAndOlderPlansGetTheDefault") {
        const auto lot = EmptyLot();
        auto plan = LotRoofPlan::Read(lot);
        CHECK(plan.Trim() == LotRoofPlan::DefaultTrim);
        CHECK(plan.SetTrim(RoofTrim::Thick));
        CHECK(plan.SetTrimColor(RoofTrimColor::White));
        CHECK(plan.Add(DrawnRoof{1, 3, 4, 2, 2, RoofShape::Hip, 0}));
        CHECK_FALSE(plan.IsDefault());
        const auto written = plan.WriteTo(lot);
        const auto read = LotRoofPlan::Read(written);
        CHECK(read.Trim() == RoofTrim::Thick);
        CHECK(read.TrimColor() == RoofTrimColor::White);
        CHECK(read.Roofs() == Roofs{DrawnRoof{1, 3, 4, 2, 2, RoofShape::Hip, 0}});

        const Base::Bytes older = {2, static_cast<std::uint8_t>(AutoRoofStyle::Gable), 0, 0};
        const auto legacy = LotRoofPlan::Read(
            lot.WithAddedOrReplacedChunk(LotRoofPlan::ChunkType, LotRoofPlan::ChunkId, older));
        CHECK(legacy.Auto() == AutoRoofStyle::Gable);
        CHECK(legacy.Trim() == LotRoofPlan::DefaultTrim);
        CHECK(legacy.TrimColor() == RoofTrimColor::Matching);

        auto back = LotRoofPlan::Read(written);
        back.SetTrim(LotRoofPlan::DefaultTrim);
        back.SetTrimColor(RoofTrimColor::Matching);
        back.Erase(1, 0, 0, 64, 64);
        CHECK(back.WriteTo(written).Find(LotRoofPlan::ChunkType, LotRoofPlan::ChunkId) == nullptr);
    }

    TEST_CASE("TrimHangsBelowEveryRoofEdgeAndFacesOut") {
        const std::pair<RoofShape, int> cases[] = {{RoofShape::Gable, 0}, {RoofShape::Gable, 1}, {RoofShape::Hip, 0},
                                                   {RoofShape::Shed, 2},  {RoofShape::Shed, 3}};
        for (const auto& [shape, facing] : cases) {
            CAPTURE(facing);
            const DrawnRoof roof{1, 4, 6, 5, 3, shape, facing};
            CHECK(RoofShapeMesh::Build(roof, 0.6f).Trim.empty());
            const auto geometry = RoofShapeMesh::Build(roof, 0.6f, 0, Depth(RoofTrim::Medium));
            AssertTrim(geometry.Trim, roof, Depth(RoofTrim::Medium));
            CHECK(Close(Lowest(geometry.Surface, X), Lowest(geometry.Trim, X)));
            CHECK(Close(Highest(geometry.Surface, Y), Highest(geometry.Trim, Y)));
        }
    }

    TEST_CASE("ClassicRoofsGetTrimOnlyAlongTheirEaves") {
        const DrawnRoof roof{1, 4, 6, 5, 3, RoofShape::Hip, 0};
        const auto surface = RoofShapeMesh::Build(roof, 0.6f).Surface;
        const auto trim = RoofShapeMesh::EaveTrim(surface, 0.15f);
        CHECK(trim.size() == 4 * 12);
        AssertTrim(trim, roof, 0.15f);
        CHECK(Close(-0.15f, Lowest(trim, H)));
        CHECK(Close(0.0f, Highest(trim, H)));
    }

    TEST_CASE("DormersGrowToFitTheirWindowButRefuseWindowsWiderThanAWall") {
        CHECK_FALSE(RoofShapeMesh::DormerRiseForWindow(120, 100, 0.6f).has_value());
        CHECK(RoofShapeMesh::DormerRiseForWindow(60, 60, 0.6f) == RoofShapeMesh::DormerRise);
        const float rise = RoofShapeMesh::DormerRiseForWindow(60, 180, 0.6f).value();
        CHECK(rise > RoofShapeMesh::DormerRise);
        const float windowTop = RoofShapeMesh::WindowSill + 180 / RoofShapeMesh::WallPixelsPerUnit;
        const float cornerOffset = 60 / (2.0f * RoofShapeMesh::WallPixelsPerTile);
        CHECK(rise + 0.6f * (RoofShapeMesh::Rake + 0.5f - cornerOffset) > windowTop);

        const auto geometry = RoofShapeMesh::Build(
            DrawnRoof{1, 4, 4, 1, 3, RoofShape::Dormer, 1, std::nullopt, 0, rise}, 0.6f);
        CHECK(Close(rise, Lowest(geometry.Surface, H)));
    }

    TEST_CASE("SurfacesFaceUpAndWallsFaceOutOfTheFootprint") {
        const std::pair<RoofShape, int> cases[] = {
            {RoofShape::Gable, 0}, {RoofShape::Gable, 1}, {RoofShape::Hip, 0},    {RoofShape::Shed, 0},
            {RoofShape::Shed, 1},  {RoofShape::Shed, 2},  {RoofShape::Shed, 3},   {RoofShape::Dormer, 0},
            {RoofShape::Dormer, 1}};
        for (const auto& [shape, facing] : cases) {
            CAPTURE(facing);
            const DrawnRoof roof{1, 4, 6, 5, 3, shape, facing};
            const auto geometry = RoofShapeMesh::Build(roof, 0.6f);
            CHECK_FALSE(geometry.Surface.empty());
            CHECK(geometry.Surface.size() % 3 == 0);
            for (std::size_t i = 0; i < geometry.Surface.size(); i += 3) {
                const auto a = geometry.Surface[i], b = geometry.Surface[i + 1], c = geometry.Surface[i + 2];
                const float normalY = (b.Y - a.Y) * (c.X - a.X) - (b.X - a.X) * (c.Y - a.Y);
                CHECK_MESSAGE(normalY > 0, "roof triangle faces down");
            }
            const std::size_t walls = shape == RoofShape::Hip ? 0 : shape == RoofShape::Gable ? 2
                                      : shape == RoofShape::Shed ? 3 : 4;
            CHECK(geometry.Walls.size() == walls);
            for (const auto& wall : geometry.Walls) {
                CHECK(All(wall.Vertices, [&](const RoofMeshVertex& v) {
                    return Close(static_cast<float>(wall.Line), wall.OutwardX != 0 ? v.X : v.Y, 3);
                }));
                CHECK((wall.Line >= roof.X && wall.Line <= std::max(roof.Right(), roof.Bottom())));
            }
        }
    }

    TEST_CASE("ARoofDrawnAtItsOwnPitchIgnoresTheLotPitch") {
        const auto own = RoofShapeMesh::Build(DrawnRoof{1, 0, 0, 6, 2, RoofShape::Hip, 0, 0.0f}, 1.0f);
        CHECK(All(own.Surface, [](const RoofMeshVertex& v) { return v.Height == 0.0f; }));
    }

    TEST_CASE("DormerStandsOnRaisedWallsAboveTheHostRoof") {
        const auto geometry = RoofShapeMesh::Build(DrawnRoof{1, 4, 4, 2, 3, RoofShape::Dormer, 1}, 1.0f);
        CHECK(Close(RoofShapeMesh::DormerRise, Lowest(geometry.Surface, H)));
        CHECK(std::count_if(geometry.Walls.begin(), geometry.Walls.end(), [](const RoofWallFace& wall) {
                  return All(wall.Vertices, [](const RoofMeshVertex& v) {
                      return v.Height <= RoofShapeMesh::DormerRise + RoofShapeMesh::Rake + 1e-4f;
                  });
              }) == 2);
    }

    TEST_CASE("HipRidgeRisesByPitchOverHalfTheEaveSpan") {
        const auto geometry = RoofShapeMesh::Build(DrawnRoof{1, 0, 0, 6, 2, RoofShape::Hip, 0}, 1.0f);
        CHECK(Close((2 + RoofShapeMesh::Eave * 2) / 2, Highest(geometry.Surface, H)));
    }

    TEST_CASE("LowerRoofIsHiddenUnderTheFloorAbove") {
        const DrawnRoof roof{1, 0, 0, 4, 4, RoofShape::Gable, 0};
        const auto geometry = RoofShapeMesh::Build(roof, 1.0f, 0, 0.15f);

        const auto clipped = RoofShapeMesh::Without(geometry, [](int x, int) { return x >= 2; });

        std::vector<Vertices> all = {clipped.Surface, clipped.Trim};
        for (const auto& face : clipped.Walls) all.push_back(face.Vertices);
        for (const auto& vertices : all)
            for (std::size_t i = 0; i + 2 < vertices.size(); i += 3)
                CHECK((vertices[i].X + vertices[i + 1].X + vertices[i + 2].X) / 3 <= 2 + 1e-3f);
        CHECK(Any(clipped.Surface, [](const RoofMeshVertex& v) { return v.X <= 0; }));
        for (const auto& face : clipped.Walls)
            CHECK_FALSE(Any(face.Vertices, [](const RoofMeshVertex& v) { return v.X > 2 + 1e-3f; }));
    }

    TEST_CASE("EachRoofKeepsItsOwnPitchAndTrim") {
        const auto lot = EmptyLot();
        auto plan = LotRoofPlan::Read(lot);
        const DrawnRoof roof{1, 3, 4, 4, 2, RoofShape::Gable, 0, 0.4f, 0, std::nullopt, RoofEdge::White};
        CHECK(plan.Add(roof));
        auto read = LotRoofPlan::Read(plan.WriteTo(lot));
        CHECK(read.Roofs() == Roofs{roof});
        DrawnRoof place = roof;
        place.Pitch.reset();
        place.Edge.reset();
        CHECK(read.Find(place) == roof);
        CHECK(read.Remove(roof));
        CHECK(read.Roofs().empty());
    }

    TEST_CASE("BakingReplacesOverlappingRoofsButKeepsDormersAndOthers") {
        auto plan = LotRoofPlan::Read(EmptyLot());
        const DrawnRoof covered{1, 3, 3, 2, 2, RoofShape::Hip, 0};
        const DrawnRoof apart{1, 20, 20, 2, 2, RoofShape::Hip, 0};
        const DrawnRoof dormer{1, 4, 4, 1, 1, RoofShape::Dormer, 0};
        plan.Add(covered);
        plan.Add(apart);
        plan.Add(dormer);
        plan.SetAuto(AutoRoofStyle::Gable);

        const Roofs pieces = {DrawnRoof{1, 2, 2, 6, 4, RoofShape::Gable, 0},
                              DrawnRoof{1, 2, 6, 3, 3, RoofShape::Gable, 1}};
        CHECK(plan.Bake(pieces) == 3);

        Roofs expected = {apart, dormer};
        for (auto piece : pieces) {
            piece.Baked = true;
            expected.push_back(piece);
        }
        CHECK(plan.Roofs() == expected);
    }

    TEST_CASE("ChoosingNoAutomaticRoofClearsTheBakedPiecesButKeepsDrawnOnes") {
        const auto lot = EmptyLot();
        auto plan = LotRoofPlan::Read(lot);
        const DrawnRoof drawn{1, 20, 20, 2, 2, RoofShape::Hip, 0};
        plan.Add(drawn);
        plan.SetAuto(AutoRoofStyle::None);
        plan.Bake({DrawnRoof{1, 2, 2, 6, 4, RoofShape::Gable, 0, 1.0f}});
        auto read = LotRoofPlan::Read(plan.WriteTo(lot));
        CHECK(read.Auto() == AutoRoofStyle::None);
        CHECK(read.Shown() == AutoRoofStyle::Gable);
        CHECK(read.Roofs().at(1).Baked);

        CHECK(read.SetAuto(AutoRoofStyle::None));
        CHECK(read.Roofs() == Roofs{drawn});
        CHECK(read.Shown() == AutoRoofStyle::None);
        CHECK_FALSE(read.SetAuto(AutoRoofStyle::None));
    }

    TEST_CASE("DiagonalCornerTurnsTheGableIntoAHipThatStopsAtTheDiagonalEave") {
        const float root = std::sqrt(0.5f);
        const RoofCut cut{root, root, -root};
        const DrawnRoof roof{1, 0, 0, 4, 4, RoofShape::Gable, 0, 1.0f};
        const auto plain = RoofShapeMesh::Build(roof, 1.0f, 0, 0.15f);
        const auto hipped = RoofShapeMesh::Build(roof, 1.0f, 0, 0.15f, {}, {cut});
        const auto inward = [&](const RoofMeshVertex& v) { return cut.Inward(v.X, v.Y); };
        constexpr float Eave = RoofShapeMesh::Eave, Rake = RoofShapeMesh::Rake;

        CHECK_FALSE(hipped.Surface.empty());
        CHECK(All(hipped.Surface, [&](const RoofMeshVertex& v) { return inward(v) >= -Eave - 1e-3f; }));
        CHECK(All(hipped.Surface, [&](const RoofMeshVertex& v) { return v.Height <= Eave + inward(v) + 1e-3f; }));
        CHECK(Any(plain.Surface, [&](const RoofMeshVertex& v) { return inward(v) < -Eave - 0.1f; }));
        for (const auto& face : hipped.Walls)
            CHECK(All(face.Vertices, [&](const RoofMeshVertex& v) { return inward(v) >= -1e-2f; }));
        CHECK(Any(hipped.Trim, [&](const RoofMeshVertex& v) { return std::abs(inward(v) + Eave) < 2e-3f; }));
        CHECK(All(hipped.Surface, [&](const RoofMeshVertex& v) {
            return v.X >= roof.X - Eave * root - 1e-3f && v.X <= roof.Right() + Rake + 1e-3f;
        }));
        CHECK(All(hipped.Surface,
                  [&](const RoofMeshVertex& v) { return !(v.X < roof.X - Rake - 1e-3f) || inward(v) <= 1e-3f; }));
        CHECK(Any(hipped.Trim, [&](const RoofMeshVertex& v) {
            return std::abs(v.X - (roof.X - Rake)) < 2e-3f && v.Height > 0.1f;
        }));
        CHECK(Close(RoofShapeMesh::HeightAt(plain.Surface, 3.0f, 3.0f).value(),
                    RoofShapeMesh::HeightAt(hipped.Surface, 3.0f, 3.0f).value()));
    }

    TEST_CASE("GableWallStaysIntactWhenOnlyOutsideTileIsUnderUpperFloor") {
        const DrawnRoof roof{1, 2, 2, 4, 4, RoofShape::Gable, 0};
        const auto geometry = RoofShapeMesh::Build(roof, 1.0f, 0, 0.15f);

        const auto clipped = RoofShapeMesh::Without(geometry, [](int x, int) { return x < 2; });

        const auto isLeft = [](const RoofWallFace& face) { return face.Line == 2 && face.OutwardX == -1; };
        REQUIRE(std::count_if(clipped.Walls.begin(), clipped.Walls.end(), isLeft) == 1);
        const auto leftWall = std::find_if(clipped.Walls.begin(), clipped.Walls.end(), isLeft);
        CHECK_FALSE(leftWall->Vertices.empty());
        CHECK(Any(leftWall->Vertices, [](const RoofMeshVertex& v) { return v.Height > 1.5f; }));
    }

    TEST_CASE("GableEndPadDoesNotSurviveWhenAdjacentGableTileIsHiddenUnderUpperFloor") {
        const DrawnRoof roof{1, 21, 20, 5, 4, RoofShape::Gable, 1};
        const auto geometry = RoofShapeMesh::Build(roof, 1.0f, 0, 0.15f);
        const auto SolidUpper = [](int x, int y) { return x >= 22 && x <= 25 && y >= 23; };
        const auto Hidden = [&](int x, int y) {
            return SolidUpper(x, y) || (!roof.Covers(x, y) && SolidUpper(std::clamp(x, roof.X, roof.Right() - 1),
                                                                         std::clamp(y, roof.Y, roof.Bottom() - 1)));
        };

        const auto clipped = RoofShapeMesh::Without(geometry, Hidden, SolidUpper);

        const auto isSouth = [](const RoofWallFace& face) { return face.Line == 24 && face.OutwardY == 1; };
        REQUIRE(std::count_if(clipped.Walls.begin(), clipped.Walls.end(), isSouth) == 1);
        const auto southWall = std::find_if(clipped.Walls.begin(), clipped.Walls.end(), isSouth);
        CHECK_FALSE(Any(southWall->Vertices, [](const RoofMeshVertex& v) { return v.X > 22.0f + 1e-3f; }));
    }

    TEST_CASE("EaveOverADiagonalWallReachesTheCornerOfTheGableEnd") {
        const float root = std::sqrt(0.5f);
        const RoofCut cut{-root, -root, 7.0f * root};
        const DrawnRoof roof{1, 0, 0, 4, 4, RoofShape::Gable, 0, 1.0f};
        const auto surface = RoofShapeMesh::Build(roof, 1.0f, 0, 0, {}, {cut}).Surface;

        CHECK(RoofShapeMesh::HeightAt(surface, 4.3f, 3.35f).has_value());
        CHECK_FALSE(RoofShapeMesh::HeightAt(surface, 4.3f, 3.2f).has_value());
        CHECK_FALSE(RoofShapeMesh::HeightAt(surface, -0.3f, 2.0f).has_value());
        CHECK_FALSE(Any(surface, [&](const RoofMeshVertex& v) {
            return cut.Inward(v.X, v.Y) < -RoofShapeMesh::Eave - 1e-3f;
        }));
    }

    TEST_CASE("DiagonalTrimClipsPerTileInsteadOfDisappearing") {
        const float root = std::sqrt(0.5f);
        const RoofCut cut{root, root, -3.0f * root};
        const DrawnRoof roof{1, 0, 0, 4, 4, RoofShape::Hip, 0, 1.0f};
        const auto geometry = RoofShapeMesh::Build(roof, 1.0f, 0, 0.15f, {}, {cut});

        const auto clipped = RoofShapeMesh::Without(geometry, [](int x, int y) { return x >= 2 && y >= 2; });

        CHECK(Any(clipped.Trim, [&](const RoofMeshVertex& v) {
            return std::abs(cut.Inward(v.X, v.Y) + RoofShapeMesh::Eave) < 2e-3f;
        }));
    }

    TEST_CASE("ExposedOverhangCutEndGetsTrimWhileWallFlushCutDoesNot") {
        const DrawnRoof roof{1, 0, 1, 4, 4, RoofShape::Gable, 0};
        const auto geometry = RoofShapeMesh::Build(roof, 1.0f, 0, 0.15f);
        const auto SolidUpper = [](int x, int y) { return x >= 2 && y >= 1; };
        const auto Hidden = [&](int x, int y) {
            return SolidUpper(x, y) || (!roof.Covers(x, y) && SolidUpper(std::clamp(x, roof.X, roof.Right() - 1),
                                                                         std::clamp(y, roof.Y, roof.Bottom() - 1)));
        };
        const auto clipped = RoofShapeMesh::Without(geometry, Hidden, SolidUpper);

        const auto cutTrim = RoofShapeMesh::ExposedCutTrim(clipped.Surface, Hidden, SolidUpper, 0.15f);

        CHECK_FALSE(cutTrim.empty());
        CHECK(All(cutTrim, [](const RoofMeshVertex& v) { return Close(2.0f, v.X, 3); }));
        CHECK(All(cutTrim, [](const RoofMeshVertex& v) { return v.Y <= 1.0f + 1e-3f; }));
    }

    TEST_CASE("RoofShadeDarkensWhereARoofRunsIntoSomethingTallerAndNowhereElse") {
        const auto At = [](float x, float y) { return RoofMeshVertex{x, 3.0f, y, 0, 0}; };
        const Vertices flat = {At(0, 0), At(6, 0), At(6, 6), At(0, 0), At(6, 6), At(0, 6)};
        RoofShade shade(8);
        shade.AddSurface(flat);
        shade.AddBlock(3, 3, 6.0f);

        const auto film = shade.Film(flat);
        CHECK_FALSE(film.empty());
        CHECK(Any(film, [](const RoofMeshVertex& v) {
            return std::abs(v.X - 3.0f) < 0.01f && std::abs(v.Y - 3.5f) < 0.3f && v.V > 0.3f;
        }));
        CHECK_FALSE(Any(film, [](const RoofMeshVertex& v) { return v.X < 1.5f && v.Y < 1.5f && v.V > 0.01f; }));
    }

    TEST_CASE("SelectionMarkerTravelsWithTheLotButNotTheSavedPlan") {
        const auto lot = EmptyLot();
        const DrawnRoof roof{2, 5, 6, 3, 4, RoofShape::Shed, 3, 0.6f};
        CHECK_FALSE(LotRoofPlan::Selection(lot).has_value());
        const auto marked = LotRoofPlan::WithSelection(lot, roof);
        const auto selected = LotRoofPlan::Selection(marked);
        REQUIRE(selected.has_value());
        CHECK(selected->SamePlace(roof));
        CHECK_FALSE(LotRoofPlan::Selection(LotRoofPlan::Read(lot).WriteTo(lot)).has_value());
    }
}
