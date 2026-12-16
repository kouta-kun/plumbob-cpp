// The catalog pages, buy selection and placement preview (CatalogAndPlacementModels.cs).
#ifdef SIMS_SDL_TESTS

#include <chrono>
#include <cstdlib>
#include <thread>

#include <doctest.h>

#include "SimsSDL/Client/SimulationBridge.hpp"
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
    // The placement preview part of the C# test.
    TEST_CASE("BuildBrushes_HouseholdCreation_And_SceneOrdering_BehaveDeterministically") {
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
