// TerrainBrushRequest.cs and the wall and fill requests of BuildBrushes.cs. The C# has no tests for these types, so
// the cases are new; the last one sends the requests to the server for a real house (set SIMS_GAME).
#ifdef SIMS_SDL_TESTS

#include <chrono>
#include <cstdlib>
#include <thread>

#include <doctest.h>

#include "Base/Exceptions.hpp"
#include "SimsSDL/Client/SimulationBridge.hpp"
#include "SimsSDL/Core/BuildBrushes.hpp"
#include "SimsSDL/Core/TerrainBrushRequest.hpp"
#include "TestSupport.hpp"

using namespace SimsSDL;
using Base::Json;
using Base::Vector2;
using SimsEngine::Tests::TempDirectory;

namespace {

LotScene HeightScene(int width, int height, std::int16_t base = 5) {
    LotScene scene;
    scene.SchemaVersion = 1;
    scene.House = 1;
    scene.Width = 640;
    scene.Height = 480;
    scene.LotWidth = width;
    scene.LotHeight = height;
    scene.ViewLevel = 1;
    scene.Stories = 2;
    scene.TerrainHeights = std::vector<std::int16_t>(static_cast<std::size_t>(width * height), base);
    return scene;
}

// A flat lot drawn as a diamond grid, so that picking has something to hit.
LotScene FlatScene(int size) {
    LotScene scene = HeightScene(size, size);
    std::vector<LotScene::TerrainVertex> vertices;
    const auto ground = [](int vx, int vy) { return Vector2{320.0f + (vx - vy) * 32.0f, 100.0f + (vx + vy) * 16.0f}; };
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            for (const auto& p : {ground(x, y), ground(x + 1, y), ground(x + 1, y + 1), ground(x + 1, y + 1),
                                  ground(x, y + 1), ground(x, y)})
                {
                auto& vertex = vertices.emplace_back();
                vertex.X = p.X;
                vertex.Y = p.Y;
            }
        }
    }
    scene.TerrainVertices = std::move(vertices);
    return scene;
}

// The scene paths and the response to one request.
struct Reply {
    Json Response;
    std::string Scene;
};

Reply AskScene(SimulationBridge& bridge, const std::string& operation, Json parameters = Json::Object()) {
    const auto id = bridge.Send(operation, std::move(parameters));
    Reply reply;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    while (std::chrono::steady_clock::now() < deadline) {
        for (const auto& message : bridge.Poll()) {
            if (const auto* scene = message.Find("scene"); scene && scene->kind() == Json::Kind::String)
                reply.Scene = scene->TryString().value_or("");
            const auto* answered = message.Find("id");
            if (answered == nullptr || answered->TryString() != id) continue;
            reply.Response = message;
            return reply;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    FAIL("no response to " << operation);
    return reply;
}

}  // namespace

TEST_SUITE("TerrainBrushRequestTests") {
    TEST_CASE("ModesAndHistoryActionsHaveTheirLabelsAndRawValues") {
        CHECK(Label(TerrainBrushMode::Lower) == "Lower terrain");
        CHECK(Label(TerrainBrushMode::Grass) == "Grass");
        CHECK(RawValue(TerrainBrushMode::Level) == "level");
        CHECK(RawValue(TerrainBrushMode::Raise) == "raise");
        CHECK(RawValue(ConstructionHistoryAction::Undo) == "undo");
        CHECK(RawValue(ConstructionHistoryAction::Redo) == "redo");
        CHECK_THROWS_AS(Label(static_cast<TerrainBrushMode>(9)), Base::ArgumentOutOfRangeException);
    }

    TEST_CASE("PayloadHasTheServersMembers") {
        const ArchitectureCommandRequest request{"TERRAIN_RAISE", 3, 4, 1, 0, 0, 1, 7};
        const auto payload = request.Payload();
        CHECK(payload["command"].TryString() == "TERRAIN_RAISE");
        CHECK(payload["x"].TryInt32() == 3);
        CHECK(payload["y"].TryInt32() == 4);
        CHECK(payload["pattern"].TryInt32() == 1);
        CHECK(payload["style"].TryInt32() == 7);
    }

    TEST_CASE("HeightDragRoundsAwayFromZeroAndFollowsTheMode") {
        CHECK(TerrainHeightDrag::Delta(100, 100 - 0.75 * 3, 1.0, TerrainBrushMode::Raise) == 3);
        CHECK(TerrainHeightDrag::Delta(100, 100 - 0.75 * 3, 1.0, TerrainBrushMode::Lower) == -3);
        // 0.5 levels rounds to 1, as MidpointRounding.AwayFromZero does.
        CHECK(TerrainHeightDrag::Delta(0.375, 0, 1.0, TerrainBrushMode::Raise) == 1);
        CHECK(TerrainHeightDrag::Delta(0, 1e12, 1.0, TerrainBrushMode::Raise) == -32768);
        CHECK(TerrainHeightDrag::Delta(1e12, 0, 1.0, TerrainBrushMode::Raise) == 32767);
        CHECK_THROWS_AS(TerrainHeightDrag::Delta(0, 1, 1.0, TerrainBrushMode::Level), ContentError);
        CHECK_THROWS_AS(TerrainHeightDrag::Delta(0, 1, 0.0, TerrainBrushMode::Raise), ContentError);
        CHECK_THROWS_AS(TerrainHeightDrag::Delta(std::nan(""), 1, 1.0, TerrainBrushMode::Raise), ContentError);
    }

    TEST_CASE("RaiseAndLowerClampTheTargetToTheTerrainRange") {
        const auto scene = HeightScene(4, 4, 5);
        const auto up = TerrainBrushRequest::Make(TerrainBrushMode::Raise, {1, 2}, std::nullopt, 1, scene, 3, -32, true);
        CHECK(up == ArchitectureCommandRequest{"TERRAIN_RAISE", 1, 2, 1, 0, 0, 1, 8});
        const auto down = TerrainBrushRequest::Make(TerrainBrushMode::Lower, {1, 2}, std::nullopt, 1, scene, -9);
        CHECK(down == ArchitectureCommandRequest{"TERRAIN_RAISE", 1, 2, 1, 0, 0, 0, 0});
        const auto high = TerrainBrushRequest::Make(TerrainBrushMode::Raise, {1, 2}, std::nullopt, 2, scene, 100);
        CHECK(high.Style == 64);
        CHECK_THROWS_AS(TerrainBrushRequest::Make(TerrainBrushMode::Raise, {1, 2}, std::nullopt, 1, scene), ContentError);
        CHECK_THROWS_AS(TerrainBrushRequest::Make(TerrainBrushMode::Raise, {4, 2}, std::nullopt, 1, scene, 1), ContentError);
        CHECK_THROWS_AS(TerrainBrushRequest::Make(TerrainBrushMode::Raise, {1, 2}, std::nullopt, 3, scene, 1), ContentError);
    }

    TEST_CASE("LevelMakesAFlattenRectangleAndGrassADot") {
        const auto scene = HeightScene(6, 6, 9);
        const auto level = TerrainBrushRequest::Make(TerrainBrushMode::Level, {4, 1}, GroundTile(2, 3), 1, scene);
        CHECK(level == ArchitectureCommandRequest{"TERRAIN_FLATTEN", 2, 1, 1, 2, 2, 0, 9});
        CHECK_THROWS_AS(TerrainBrushRequest::Make(TerrainBrushMode::Level, {4, 1}, std::nullopt, 1, scene), ContentError);
        CHECK_THROWS_AS(TerrainBrushRequest::Make(TerrainBrushMode::Level, {4, 1}, GroundTile(6, 0), 1, scene), ContentError);
        const auto grass = TerrainBrushRequest::Make(TerrainBrushMode::Grass, {4, 1}, std::nullopt, 1, scene);
        CHECK(grass == ArchitectureCommandRequest{"GRASS_DOT", 4, 1, 1, 0, 0, static_cast<std::uint16_t>(-32), 0});
    }

    TEST_CASE("LiveRaiseChecksTheLotAndTheLevel") {
        const auto request =
            TerrainBrushRequest::MakeLiveRaise(TerrainBrushMode::Raise, {2, 2}, 10, 1, 8, 8, std::int16_t{-4});
        CHECK(request == ArchitectureCommandRequest{"TERRAIN_RAISE", 2, 2, 1, 0, 0, 0, 6});
        CHECK_THROWS_AS(TerrainBrushRequest::MakeLiveRaise(TerrainBrushMode::Level, {2, 2}, 10, 1, 8, 8, std::int16_t{1}),
                        ContentError);
        CHECK_THROWS_AS(TerrainBrushRequest::MakeLiveRaise(TerrainBrushMode::Raise, {2, 2}, 10, 3, 8, 8, 2, 1, false),
                        ContentError);
        CHECK_THROWS_AS(TerrainBrushRequest::MakeLiveRaise(TerrainBrushMode::Raise, {8, 2}, 10, 1, 8, 8, std::int16_t{1}),
                        ContentError);
    }

    TEST_CASE("AGestureRasterizesBetweenSamplesAndSkipsRepeats") {
        const auto scene = HeightScene(8, 8);
        TerrainBrushGesture gesture;
        gesture.Move({1, 1});  // no start yet
        CHECK_FALSE(gesture.Start());
        gesture.Begin({1, 1});
        gesture.Move({4, 1});
        gesture.Move({4, 3});
        gesture.Move({1, 1});  // back over visited tiles adds only new ones
        CHECK(gesture.Samples().size() == 8);
        CHECK(gesture.Samples().front() == GroundTile(1, 1));
        CHECK(gesture.Samples().back() == GroundTile(2, 2));
        CHECK(gesture.End() == GroundTile(1, 1));

        const auto pending = gesture.DrainPendingGrassSamples();
        CHECK(pending.size() == 8);
        CHECK(gesture.DrainPendingGrassSamples().empty());
        gesture.Move({4, 4});
        CHECK(gesture.DrainPendingGrassSamples().size() == 2);

        const auto requests = gesture.FinishStroke(TerrainBrushMode::Grass, 1, scene);
        CHECK(requests.empty());  // everything was drained already
        CHECK_FALSE(gesture.Start());
        CHECK_THROWS_AS(gesture.FinishStroke(TerrainBrushMode::Grass, 1, scene), ContentError);
    }

    TEST_CASE("FinishingAStrokeMakesOneRequestPerGrassSampleOrOneForTheRest") {
        const auto scene = HeightScene(8, 8);
        TerrainBrushGesture gesture;
        gesture.Begin({0, 0});
        gesture.Move({3, 0});
        const auto grass = gesture.FinishStroke(TerrainBrushMode::Grass, 1, scene, std::nullopt, -16);
        REQUIRE(grass.size() == 4);
        CHECK(grass[3] == ArchitectureCommandRequest{"GRASS_DOT", 3, 0, 1, 0, 0, static_cast<std::uint16_t>(-16), 0});

        gesture.Begin({0, 0});
        gesture.Move({3, 2});
        const auto level = gesture.Finish(TerrainBrushMode::Level, 1, scene);
        CHECK(level == ArchitectureCommandRequest{"TERRAIN_FLATTEN", 0, 0, 1, 3, 2, 0, 5});

        gesture.Begin({2, 2});
        gesture.Move({3, 2});
        const auto raise = gesture.FinishStroke(TerrainBrushMode::Raise, 1, scene, 2);
        REQUIRE(raise.size() == 1);
        CHECK(raise[0] == ArchitectureCommandRequest{"TERRAIN_RAISE", 2, 2, 1, 0, 0, 0, 7});

        gesture.Begin({2, 2});
        gesture.Cancel();
        CHECK_FALSE(gesture.Start());
        CHECK(gesture.Samples().empty());
    }

    TEST_CASE("WallLinesSnapToEightDirections") {
        const auto line = WallBrushLine::Create({2, 2}, {7, 3});
        REQUIRE(line);
        CHECK(line->Direction() == 0);
        CHECK(line->Length() == 5);
        CHECK(line->End() == LotVertex{7, 2});
        const auto diagonal = WallBrushLine::Create({2, 2}, {5, 6});
        REQUIRE(diagonal);
        CHECK(diagonal->Direction() == 1);
        CHECK(diagonal->End() == LotVertex{6, 6});
        const auto back = WallBrushLine::Create({5, 5}, {5, 1});
        REQUIRE(back);
        CHECK(back->Direction() == 6);
        CHECK_FALSE(WallBrushLine::Create({2, 2}, {2, 2}));
        CHECK_FALSE(WallBrushLine::Create({2, 2}, {129, 2}));
        CHECK_FALSE(WallBrushLine::Create({-1, 2}, {3, 2}));
        // Snapped past the edge of the lot.
        CHECK_FALSE(WallBrushLine::Create({100, 0}, {128, 30}));
    }

    TEST_CASE("WallSelectionsNameTheirCommandsAndArguments") {
        const auto line = WallBrushSelection::Create({1, 1}, {1, 4}, false, false);
        REQUIRE(line);
        CHECK(line->Command() == "WALL_LINE");
        CHECK(line->Arguments() == std::tuple{1, 1, 1, 4});
        const auto erase = WallBrushSelection::Create({1, 1}, {4, 4}, true, true);
        REQUIRE(erase);
        CHECK(erase->Command() == "WALL_ERASE");
        CHECK_FALSE(erase->IsRectangle());
        const auto rectangle = WallBrushSelection::Create({4, 5}, {1, 1}, true, false);
        REQUIRE(rectangle);
        CHECK(rectangle->Command() == "WALL_RECT");
        CHECK(rectangle->Arguments() == std::tuple{1, 1, 3, 4});
        CHECK(rectangle->Rectangle()->SegmentCount() == 14);
        CHECK(rectangle->Rectangle()->Lines().size() == 4);
        CHECK_FALSE(WallBrushSelection::Create({1, 1}, {1, 4}, true, false));
    }

    TEST_CASE("WallGeometryHasSixVerticesPerSegmentAndNeedsTheGrid") {
        const auto scene = FlatScene(8);
        const auto line = *WallBrushLine::Create({1, 1}, {4, 1});
        const auto geometry = line.Geometry(scene);
        REQUIRE(geometry.size() == 18);
        CHECK(geometry[1].Y - geometry[2].Y == 112.0f);
        const auto rectangle = *WallBrushRectangle::Create({1, 1}, {3, 4});
        CHECK(rectangle.Geometry(scene).size() == static_cast<std::size_t>(rectangle.SegmentCount() * 6));
        // A scene without terrain has no edges to follow.
        CHECK_THROWS_AS(line.Geometry(HeightScene(8, 8)), ContentError);
    }

    TEST_CASE("TheTilePickerFindsTheTileUnderAPointAndRejectsBadScenes") {
        const auto scene = FlatScene(8);
        const auto picker = GroundTilePicker::Create(scene);
        REQUIRE(picker);
        // The middle of tile (3, 2): the average of its four corners.
        const Vector2 centre{320.0f + (3 - 2) * 32.0f, 100.0f + (3.5f + 2.5f) * 16.0f};
        CHECK(picker->Tile(centre) == GroundTile(3, 2));
        CHECK(picker->Hit(centre)->Half == 0);
        CHECK_FALSE(picker->Tile({-500.0f, -500.0f}));
        CHECK_FALSE(picker->Tile({std::nanf(""), 0.0f}));
        CHECK_FALSE(GroundTilePicker::Create(HeightScene(8, 8)));

        auto diagonal = FlatScene(4);
        diagonal.FloorDiagonals = std::vector<std::uint8_t>(16, 7);
        CHECK_FALSE(GroundTilePicker::Create(diagonal));
    }

    TEST_CASE("RoomFillRequestsNameTheirCommandAndCheckTheirTarget") {
        using Kind = BuildCatalogPage::CatalogKind;
        const auto floor = BuildRoomFill::Create(Kind::Floor, 5, GroundTile(3, 4), std::nullopt, 2, false, 2);
        REQUIRE(floor);
        CHECK(floor->Command == "FLOOR_FILL");
        CHECK(floor->Level == 2);
        CHECK(floor->Half == 2);
        const auto erase = BuildRoomFill::Create(Kind::Floor, 5, GroundTile(3, 4), std::nullopt, 0, true);
        CHECK(erase->Command == "FLOOR_FILL_ERASE");
        CHECK(erase->Pattern == 0);

        LotScene::WallSide wall;
        wall.X = 9;
        wall.Y = 8;
        wall.Level = 3;
        wall.Side = 2;
        const auto paint = BuildRoomFill::Create(Kind::Wall, 6, GroundTile(1, 1), wall);
        REQUIRE(paint);
        CHECK(paint->Command == "PATTERN_FILL");
        CHECK(paint->X == 9);
        CHECK(paint->Level == 3);
        CHECK(paint->Half == 2);
        CHECK(BuildRoomFill::Create(Kind::Wall, 6, std::nullopt, wall, 0, true)->Command == "PATTERN_FILL_ERASE");

        CHECK_FALSE(BuildRoomFill::Create(Kind::Roof, 5, GroundTile(1, 1), std::nullopt));
        CHECK_FALSE(BuildRoomFill::Create(Kind::Floor, 0, GroundTile(1, 1), std::nullopt));
        CHECK_FALSE(BuildRoomFill::Create(Kind::Floor, 65535, GroundTile(1, 1), std::nullopt));
        CHECK_FALSE(BuildRoomFill::Create(Kind::Floor, 5, std::nullopt, std::nullopt));
        CHECK_FALSE(BuildRoomFill::Create(Kind::Floor, 5, GroundTile(128, 1), std::nullopt));
        CHECK_FALSE(BuildRoomFill::Create(Kind::Floor, 5, GroundTile(1, 1), std::nullopt, 0, false, 6));
    }

    // Builds the requests from the scene the server sent for a real house and sends them back. SIMS_GAME is the
    // game folder; nothing is written there.
    TEST_CASE("TheServerAppliesTheRequestsMadeFromItsOwnScene") {
        const char* game = std::getenv("SIMS_GAME");
        if (game == nullptr) return;
        const TempDirectory temp("sims-terrain-brush-");
        SimulationBridge bridge(temp.File("workspace"), temp.File("data"));
        bridge.Start(game, 5);
        AskScene(bridge, "speed", Json::Object({{"value", 0}}));
        auto reply = AskScene(bridge, "view", Json::Object({{"editing", true}}));
        if (reply.Scene.empty()) reply = AskScene(bridge, "scene");
        REQUIRE_FALSE(reply.Scene.empty());
        auto [scene, pixels] = LotScene::Load(reply.Scene);
        REQUIRE(scene.TerrainHeights);
        const int width = scene.LotWidth.value();
        const int height = scene.LotHeight.value();

        const auto initialHeights = *scene.TerrainHeights;  // the server drops older scene files
        const auto send = [&](const ArchitectureCommandRequest& request) {
            auto payload = request.Payload();
            const auto answer = AskScene(bridge, "architecture", payload);
            return answer;
        };
        const auto height_at = [&](const LotScene& s, int x, int y) {
            return (*s.TerrainHeights)[static_cast<std::size_t>(y * width + x)];
        };

        // Raise one vertex somewhere inside the lot; positions that hold a wall or an object are refused (applied, but nothing changed), so try a
        // few until one is applied.
        bool raised = false;
        GroundTile target;
        std::int16_t before = 0;
        for (int y = 8; y < height - 8 && !raised; y += 6) {
            for (int x = 8; x < width - 8 && !raised; x += 6) {
                const auto request = TerrainBrushRequest::Make(TerrainBrushMode::Raise, GroundTile(x, y), std::nullopt, 1,
                                                               scene, 2);
                const auto answer = send(request);
                const auto* ok = answer.Response.Find("ok");
                if (ok == nullptr || ok->kind() != Json::Kind::True) continue;
                const auto* result = answer.Response.Find("result");
                const auto* applied = result ? result->Find("applied") : nullptr;
                if (applied == nullptr || applied->kind() != Json::Kind::True) continue;
                const auto* changed = result->Find("changed");
                if (changed == nullptr || changed->TryInt32().value_or(0) < 1) continue;  // refused
                if (!answer.Scene.empty()) std::tie(scene, pixels) = LotScene::Load(answer.Scene);
                target = GroundTile(x, y);
                before = initialHeights[static_cast<std::size_t>(y * width + x)];
                raised = true;
            }
        }
        REQUIRE(raised);
        CHECK(height_at(scene, target.X, target.Y) == std::min<int>(64, before + 2));

        // Undo puts the height back; the request type for it is the history action's raw value.
        const auto undo = AskScene(bridge, RawValue(ConstructionHistoryAction::Undo));
        CHECK(undo.Response["ok"].GetBoolean());
        if (!undo.Scene.empty()) {
            const auto restored = LotScene::Load(undo.Scene).first;
            CHECK(height_at(restored, target.X, target.Y) == before);
        }
    }
}

#endif
