// Foundation aiming (Client/FoundationAimingTests.cs): the vertex picker, wall previews and the slab ghost block.
#ifdef SIMS_SDL_TESTS

#include <algorithm>

#include <doctest.h>

#include "SimsSDL/Core/BuildBrushes.hpp"

using namespace SimsSDL;
using Base::Vector2;

namespace {

constexpr int Size = 6;
constexpr float Lift = 30.0f;

Vector2 Ground(int vx, int vy) {
    return {320.0f + static_cast<float>(vx - vy) * 32.0f, 100.0f + static_cast<float>(vx + vy) * 16.0f};
}

bool Raised(int x, int y) { return (x == 2 || x == 3) && y == 2; }

LotScene FoundationScene() {
    auto vertices = LotScene::TerrainList::Separate(Size * Size * 6);
    for (int y = 0; y < Size; y++) {
        for (int x = 0; x < Size; x++) {
            const Vector2 up{0.0f, Raised(x, y) ? Lift : 0.0f};
            const Vector2 corners[6] = {Ground(x, y),         Ground(x + 1, y), Ground(x + 1, y + 1),
                                        Ground(x + 1, y + 1), Ground(x, y + 1), Ground(x, y)};
            for (int corner = 0; corner < 6; corner++) {
                const Vector2 shown = corners[corner] - up;
                auto& vertex = vertices.Points()[static_cast<std::size_t>((y * Size + x) * 6 + corner)];
                vertex.X = shown.X;
                vertex.Y = shown.Y;
            }
        }
    }

    LotScene scene;
    scene.SchemaVersion = 1;
    scene.House = 5;
    scene.Width = 800;
    scene.Height = 600;
    scene.LotWidth = Size;
    scene.LotHeight = Size;
    scene.ViewLevel = 1;
    scene.Stories = 1;
    scene.TerrainVertices = vertices;
    return scene;
}

}  // namespace

TEST_SUITE("FoundationAimingTests") {
    TEST_CASE("PointingAtASlabPicksTheCornersOfTheSlabItself") {
        const LotScene scene = FoundationScene();
        const auto picker = LotVertexPicker::Create(scene);
        REQUIRE(picker);
        const Vector2 up{0.0f, Lift};

        CHECK(picker->Vertex(Ground(2, 2) - up + Vector2{0.0f, 3.0f}) == LotVertex{2, 2});
        CHECK(picker->Vertex(Ground(4, 3) - up + Vector2{0.0f, -3.0f}) == LotVertex{4, 3});
        CHECK(picker->Vertex(Ground(2, 3) - up + Vector2{4.0f, 0.0f}) == LotVertex{2, 3});
        CHECK(picker->Vertex(Ground(3, 3) - up + Vector2{0.0f, -4.0f}) == LotVertex{3, 3});
        CHECK(picker->Vertex(Ground(5, 5) + Vector2{0.0f, 3.0f}) == LotVertex{5, 5});
    }

    TEST_CASE("ASlabCornerWinsOverTheGroundCornerHiddenJustBehindIt") {
        const LotScene scene = FoundationScene();
        const auto picker = LotVertexPicker::Create(scene);
        REQUIRE(picker);
        const Vector2 up{0.0f, Lift};

        CHECK(picker->Vertex(Ground(2, 2) - up + Vector2{0.0f, -2.0f}) == LotVertex{2, 2});
        CHECK(picker->Vertex(Ground(2, 3) - up + Vector2{-2.0f, -1.0f}) == LotVertex{2, 3});
        CHECK(picker->Vertex(Ground(1, 1) + Vector2{0.0f, -9.0f}) == LotVertex{1, 1});
    }

    TEST_CASE("WallPreviewsFollowTheHigherSideOfEachSegment") {
        const LotScene scene = FoundationScene();
        const Vector2 up{0.0f, Lift};
        using Pair = std::pair<Vector2, Vector2>;

        CHECK(WallBrushLine::Edge({2, 3}, {3, 3}, scene) == Pair{Ground(2, 3) - up, Ground(3, 3) - up});
        CHECK(WallBrushLine::Edge({2, 2}, {2, 3}, scene) == Pair{Ground(2, 2) - up, Ground(2, 3) - up});
        CHECK(WallBrushLine::Edge({1, 3}, {2, 3}, scene) == Pair{Ground(1, 3), Ground(2, 3)});
        CHECK(WallBrushLine::Edge({2, 3}, {2, 4}, scene) == Pair{Ground(2, 3), Ground(2, 4)});
    }

    TEST_CASE("SlabHeightsAreReadBackFromTheSceneAndShapeTheGhostBlock") {
        const LotScene scene = FoundationScene();
        const auto lifts = FoundationBrush::Lifts(scene);
        REQUIRE(lifts);

        CHECK((*lifts)[2 * Size + 2] == Lift);
        CHECK((*lifts)[2 * Size + 3] == Lift);
        CHECK((*lifts)[0] == 0.0f);
        CHECK((*lifts)[3 * Size + 2] == 0.0f);

        const auto block = FoundationBrush::Block(scene, *FloorBrushRectangle::Create(2, 2, 2, 3), 45.0f);
        std::vector<Vector2> tops;
        int others = 0;
        for (const auto& item : block) {
            if (item.Face == FoundationBrush::Face::Top) tops.push_back(item.Point);
            else others++;
        }
        CHECK(tops.size() == 12);
        const auto contains = [&](Vector2 point) { return std::find(tops.begin(), tops.end(), point) != tops.end(); };
        CHECK(contains(Ground(2, 2) - Vector2{0.0f, 45.0f}));
        CHECK(contains(Ground(3, 4) - Vector2{0.0f, 45.0f}));
        CHECK(others == 18);
    }
}

#endif
