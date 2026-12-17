// The catalog pages, buy selection and placement preview (CatalogAndPlacementModels.cs).
#ifdef SIMS_SDL_TESTS

#include <chrono>
#include <cstdlib>
#include <thread>

#include <doctest.h>

#include "SimsSDL/Client/SimulationBridge.hpp"
#include "SimsSDL/Core/BuildBrushes.hpp"
#include "SimsSDL/Core/CatalogAndPlacementModels.hpp"
#include "TestSupport.hpp"

using namespace SimsSDL;
using Base::Json;
using SimsEngine::Tests::TempDirectory;

namespace {

LotScene PlacementScene() {
    LotScene scene;
    scene.SchemaVersion = 1;
    scene.House = 5;
    scene.Width = 640;
    scene.Height = 480;
    scene.LotWidth = 1;
    scene.LotHeight = 1;
    scene.ViewLevel = 1;
    auto& terrain = scene.TerrainVertices.emplace();
    for (const auto& [x, y] : {std::pair{100.0f, 100.0f}, {132.0f, 116.0f}, {100.0f, 132.0f}, {100.0f, 100.0f},
                               {68.0f, 116.0f}, {100.0f, 132.0f}}) {
        auto& vertex = terrain.emplace_back();
        vertex.X = x;
        vertex.Y = y;
    }
    return scene;
}

// Sends a request and waits for its response; other messages are dropped.
Json Ask(SimulationBridge& bridge, const std::string& operation, Json parameters = Json::Object()) {
    const auto id = bridge.Send(operation, std::move(parameters));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    while (std::chrono::steady_clock::now() < deadline) {
        for (const auto& message : bridge.Poll()) {
            const auto* answered = message.Find("id");
            if (answered == nullptr || answered->TryString() != id) continue;
            INFO(operation);
            REQUIRE(message["ok"].GetBoolean());
            return message["result"];
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    FAIL("no response to " << operation);
    return {};
}

}  // namespace

TEST_SUITE("BuyCatalogPluginTests") {
    TEST_CASE("BuyCatalogPage_Validate_AllowsPluginCollectionPages") {
        BuyCatalogPage page;
        page.SchemaVersion = 1;
        page.Category = -1;

        CHECK_THROWS_AS(page.Validate(false, false), ContentError);
        page.Validate(false, true);
    }
}

TEST_SUITE("ClientCoreLayoutAndSceneTests") {
    // The brush, buildable area and placement preview parts of the C# test.
    TEST_CASE("BuildBrushes_HouseholdCreation_And_SceneOrdering_BehaveDeterministically") {
        const auto rect = FloorBrushRectangle::Create(2, 5, 4, 3);
        REQUIRE(rect);
        CHECK(rect->X() == 2);
        CHECK(rect->Y() == 3);
        CHECK(rect->Width() == 2);
        CHECK(rect->Height() == 2);
        CHECK(rect->TileCount() == 9);
        CHECK(FloorBrushRectangle::CornerUV(0, 0) == Base::Vector2{0.5f, 0.0f});

        const auto buildable = Json::Parse(
            R"({"width":2,"height":2,"buildable":[true,false,false,true],"buildableLevel2":[false,true,true,false]})");
        const auto area = BuildableArea::Create(buildable);
        REQUIRE(area);
        CHECK(area->Contains(GroundTile(0, 0)));
        CHECK_FALSE(area->Contains(GroundTile(1, 0)));
        const auto area2 = BuildableArea::Create(buildable, "buildableLevel2");
        REQUIRE(area2);
        CHECK_FALSE(area2->Contains(GroundTile(0, 0)));
        CHECK(area2->Contains(GroundTile(1, 0)));

        PlacementPreview preview;
        preview.SchemaVersion = 1;
        preview.Valid = true;
        preview.Status = "Success";
        preview.Tiles = {{0, 0, 1}, {0, 0, 2}};

        const auto diamonds = preview.TileDiamonds(PlacementScene());
        REQUIRE(diamonds.size() == 2);
        CHECK(diamonds[0].Level == 1);
        CHECK(diamonds[0].Top.Y == 100.0f);
        CHECK(diamonds[1].Level == 2);
        CHECK(diamonds[1].Top.Y == 100.0f - PlacementPreview::StoryLiftPerLevel);

        // Geometry keeps only the tiles of the viewed story.
        CHECK(preview.Geometry(PlacementScene()).size() == 6);
    }

    TEST_CASE("FloorBrushSelection_RoomFill_RejectsExteriorAndWaterWhilePreservingIndoorRooms") {
        const auto createScene = [](int level = 1, std::vector<LotScene::Mesh> meshes = {},
                                    std::optional<std::vector<int>> rooms = std::nullopt,
                                    std::optional<std::vector<std::uint8_t>> diagonals = std::nullopt,
                                    std::optional<std::vector<float>> lifts = std::nullopt) {
            constexpr int width = 8, height = 8;
            std::vector<LotScene::TerrainVertex> verts(width * height * 6);
            for (int y = 0; y < height; y++)
                for (int x = 0; x < width; x++)
                    for (int c = 0; c < 6; c++) {
                        auto& vertex = verts[static_cast<std::size_t>((y * width + x) * 6 + c)];
                        vertex.X = static_cast<float>(x * 100 + c);
                        vertex.Y = static_cast<float>(y * 100 + c);
                    }

            LotScene scene;
            scene.SchemaVersion = 1;
            scene.House = 1;
            scene.Width = 640;
            scene.Height = 480;
            scene.LotWidth = width;
            scene.LotHeight = height;
            scene.ViewLevel = level;
            scene.FloorRooms = std::move(rooms);
            scene.FloorDiagonals = std::move(diagonals);
            scene.FloorLifts = std::move(lifts);
            scene.Meshes = std::move(meshes);
            scene.PlacementVertices = std::move(verts);
            return scene;
        };

        const auto makeFloorMesh = [](int x, int y, int level, std::optional<int> room, std::uint16_t pattern = 1,
                                      bool water = false) {
            LotScene::Mesh mesh;
            mesh.Level = level;
            mesh.Room = room;
            LotScene::FloorSurface floor;
            floor.X = x;
            floor.Y = y;
            floor.Pattern = pattern;
            floor.Half = 0;
            if (water) floor.Water = LotScene::WaterSurface{0, 0x410, {}};
            floor.Level = level;
            mesh.Floor = floor;
            return mesh;
        };

        struct RoomTile {
            int X, Y, First, Second;
        };
        const auto rooms = [](int outside, std::vector<RoomTile> tiles = {}) {
            std::vector<int> result(8 * 8 * 2, outside);
            for (const auto& [x, y, first, second] : tiles) {
                result[static_cast<std::size_t>((y * 8 + x) * 2)] = first;
                result[static_cast<std::size_t>((y * 8 + x) * 2 + 1)] = second;
            }
            return result;
        };

        const auto bareGroundScene = createScene();
        const auto bareTile = *FloorBrushRectangle::Create(2, 2, 2, 2);
        const auto bareShift = *FloorBrushSelection::Create(bareTile, 0, false, true);
        CHECK(bareShift.TexturedGeometry(bareGroundScene).empty());
        CHECK(bareShift.Geometry(bareGroundScene).empty());
        CHECK(FloorBrushSelection::Create(bareTile, 0, false, false)->TexturedGeometry(bareGroundScene).size() == 6);

        const auto perimeterTile = *FloorBrushRectangle::Create(0, 0, 0, 0);
        CHECK(FloorBrushSelection::Create(perimeterTile, 0, false, true)->TexturedGeometry(bareGroundScene).empty());

        CHECK(bareShift.TexturedGeometry(createScene(1, {}, rooms(0))).empty());
        CHECK(bareShift.TexturedGeometry(createScene(2, {}, rooms(0x400))).empty());
        CHECK(bareShift.TexturedGeometry(createScene(1, {}, rooms(0xFF))).empty());

        const auto poolScene = createScene(1, {makeFloorMesh(2, 2, 1, 1, 65535, true)}, rooms(0, {{2, 2, 1, 1}}));
        CHECK(bareShift.TexturedGeometry(poolScene).empty());

        constexpr int kitchen = 1, hall = 2;
        std::vector<std::uint8_t> diagonals(64);
        diagonals[4 * 8 + 3] = 32;
        std::vector<float> lifts(128);
        lifts[(4 * 8 + 3) * 2] = 30.0f;
        const auto house = createScene(
            1, {}, rooms(0, {{2, 2, hall, hall}, {3, 3, kitchen, kitchen}, {4, 3, kitchen, kitchen}, {3, 4, kitchen, hall}}),
            diagonals, lifts);
        const auto indoorShift = *FloorBrushSelection::Create(*FloorBrushRectangle::Create(3, 3, 3, 3), 0, false, true);
        const auto kitchenFill = indoorShift.TexturedGeometry(house);
        CHECK(kitchenFill.size() == 15);
        CHECK(std::any_of(kitchenFill.begin(), kitchenFill.end(),
                          [](const auto& item) { return item.Vertex.X == 300 && item.Vertex.Y == 370; }));
        CHECK(bareShift.TexturedGeometry(house).size() == 9);
        const auto hallHalf = *FloorBrushSelection::Create(*FloorBrushRectangle::Create(3, 4, 3, 4), 2, false, true);
        CHECK(hallHalf.TexturedGeometry(house).size() == 9);

        const auto stairwell = createScene(1, {}, rooms(0, {{2, 2, hall | 0x10000, hall | 0x10000}, {3, 2, hall, hall}}));
        CHECK(bareShift.TexturedGeometry(stairwell).size() == 6);
    }
}

TEST_SUITE("CatalogAndPlacementModels") {
    TEST_CASE("BuyCatalogPageReadsAndValidates") {
        const std::string item = R"({"guid":7,"name":"B","description":"","price":10,"category":0,"icon":null})";
        const std::string cheap = R"({"guid":8,"name":"A","description":"","price":5,"category":0,"ratings":["x"]})";
        const auto page = [](const std::string& items) {
            return BuyCatalogPage::Parse(R"({"schemaVersion":1,"category":0,"room":null,"offset":0,"total":3,"items":[)" +
                                         items + "]}");
        };
        const auto good = page(cheap + "," + item);
        good.Validate();
        CHECK(good.NextOffset(8) == 2);
        CHECK(good.NextOffset(0) == std::nullopt);
        CHECK_THROWS_AS(page(item + "," + cheap).Validate(), ContentError);
        CHECK_THROWS_AS(page(item + "," + item).Validate(), ContentError);
        CHECK_THROWS_AS(BuyCatalogPage::Parse(R"({"schemaVersion":1})"), Base::JsonException);
        CHECK_THROWS_AS(BuyCatalogPage::Parse("null"), ContentError);
    }

    TEST_CASE("BuildCatalogPageReadsAndValidates") {
        const auto page = [](const std::string& kind, const std::string& identity) {
            return BuildCatalogPage::Parse(R"({"schemaVersion":1,"kind":")" + kind +
                                           R"(","offset":0,"total":1,"items":[{"name":"n","description":"",)"
                                           R"("price":1,"file":"f",)" +
                                           identity + "}]}");
        };
        page("floor", R"("id":1)").Validate();
        page("water", R"("id":0,"guid":9)").Validate();
        CHECK(page("water", R"("id":0,"guid":9)").Items[0].Target() == BuildCatalogPage::Target::Object(9));
        CHECK_THROWS_AS(page("floor", R"("id":65535)").Validate(), ContentError);
        CHECK_THROWS_AS(page("wallStyle", R"("id":1)").Validate(), ContentError);
        CHECK_THROWS_AS(page("WallStyle", R"("id":1)"), Base::JsonException);
    }

    TEST_CASE("BuySelectionTurnsAndReconciles") {
        BuySelection selection;
        CHECK_FALSE(selection.Face(1, 0));
        selection.ChooseCatalog(5);
        CHECK(selection.Direction() == 1);
        selection.Rotate(-1);
        CHECK(selection.Direction() == 64);
        CHECK(selection.Face(3, -3));  // a tie goes to the vertical axis
        CHECK(selection.Direction() == 1);

        EditableLotObject chair{3, 9, 1, 16, true, true, std::nullopt, std::nullopt};
        selection.ChooseObject(chair);
        CHECK(selection.Direction() == 16);
        chair.Movable = false;
        selection.Reconcile({chair});
        REQUIRE(selection.Target());
        selection.Rotate();
        CHECK(selection.Direction() == 16);
        selection.Reconcile({});
        CHECK_FALSE(selection.Target());
    }
}

TEST_SUITE("PlacementGhostTests") {
    // Reads what the server sends for a real house: the buy and build pages and a placement ghost.
    // Set SIMS_GAME to the game folder; nothing is written there.
    TEST_CASE("SimulationServer_PreviewObject_UsesFastGhostPathAndWritesZeroTempScenes") {
        const char* game = std::getenv("SIMS_GAME");
        if (game == nullptr) return;
        const TempDirectory temp("sims-ghost-");
        SimulationBridge bridge(temp.File("workspace"), temp.File("data"));
        bridge.Start(game, 5);
        Ask(bridge, "view", Json::Object({{"editing", true}}));

        std::uint32_t chair = 0;
        for (int category = 0; category <= 12; category++) {
            const auto page = BuyCatalogPage::FromJson(Ask(
                bridge, "catalogPage", Json::Object({{"category", category}, {"offset", 0}, {"count", 8}})));
            page.Validate(category >= 8);
            INFO("category " << category);
            CHECK_FALSE(page.Items.empty());
            if (category == 0) chair = page.Items.at(0).Guid;
        }
        for (int room = 0; room <= 7; room++)
            BuyCatalogPage::FromJson(
                Ask(bridge, "catalogPage",
                    Json::Object({{"category", -1}, {"room", room}, {"offset", 0}, {"count", 8}})))
                .Validate();

        const std::pair<const char*, BuildCatalogPage::CatalogKind> kinds[] = {
            {"floor", BuildCatalogPage::CatalogKind::Floor},
            {"wall", BuildCatalogPage::CatalogKind::Wall},
            {"wallStyle", BuildCatalogPage::CatalogKind::WallStyle},
            {"water", BuildCatalogPage::CatalogKind::Water},
            {"roof", BuildCatalogPage::CatalogKind::Roof},
            {"foundation", BuildCatalogPage::CatalogKind::Foundation}};
        for (const auto& [name, kind] : kinds) {
            INFO(name);
            const auto page = BuildCatalogPage::FromJson(
                Ask(bridge, "buildCatalogPage", Json::Object({{"kind", name}, {"offset", 0}, {"count", 8}})));
            page.Validate();
            CHECK(page.Kind == kind);
        }

        CHECK(BuyCatalogPluginViewsResponse::FromJson(Ask(bridge, "buyCatalogViews")).Views.empty());

        int ghosts = 0;
        for (int step = 0; step < 5; step++) {
            const auto preview = PlacementPreview::FromJson(Ask(
                bridge, "previewObject",
                Json::Object({{"guid", chair}, {"x", (24 + step) * 16 + 8}, {"y", 24 * 16 + 8}, {"level", 1},
                              {"direction", 1}})));
            CHECK_FALSE(preview.Tiles.empty());
            if (!preview.Ghost) continue;
            preview.Ghost->Validate();
            CHECK_FALSE(preview.Ghost->Scene.Sprites.empty());
            ghosts++;
        }
        CHECK(ghosts == 5);
    }
}

#endif
