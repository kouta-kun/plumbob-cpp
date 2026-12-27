// C++ only: the client builds its scene from the exporter's structs; it must be the scene the JSON would have given.
#include <doctest.h>

#include "Base/PaletteImage.hpp"
#include "Base/Json.hpp"
#include "LotSceneDump.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/SceneExporter.hpp"

using namespace SimsSDL;
using Exporter = SimsSimulation::SceneExporter;

namespace {

Exporter::ExportedLotScene Payload() {
    Exporter::ExportedLotScene scene;
    scene.House = 5;
    scene.Width = 512;
    scene.Height = 512;
    scene.LotSize = 3;
    scene.FloorDiagonals = {0, 16, 32, 0, 0, 0, 0, 0, 0};
    scene.TerrainHeights = std::vector<std::int16_t>(9, -2);
    scene.CameraOrientation = 2;
    scene.OriginX = -12.5f;
    scene.OriginY = 7.25f;
    scene.WallMode = "cutaway";
    scene.RoofsVisible = true;
    scene.ViewLevel = 1;
    scene.Stories = 2;
    SimsSimulation::SceneLighting::State lighting;
    lighting.Outside = {1, 2, 3};
    lighting.Rooms = {{0, true, 10, 20, 4, 5, 6}, {1, false, 30, 40, 7, 8, 9}};
    lighting.Backdrop = {9, 8, 7};
    lighting.Minutes = 600;
    lighting.Phase = 1;
    lighting.Lights = std::vector<SimsSimulation::SceneLighting::Light>{{1.5f, 2.5f, 3.5f, 4, 1, true}};
    lighting.Windows = std::vector<SimsSimulation::SceneLighting::Window>{{1, 2, 1, 3}};
    scene.Lighting = lighting;
    scene.Textures = {{"a.rgba", 2, 2, "rgba"}, {"a.depth", 2, 2, "depth8"}, {"b.rgba", 4, 4, "rgba"}};

    Exporter::SceneSprite full;
    full.Texture = 0;
    full.X = 1.5f;
    full.Y = 2;
    full.Width = 2;
    full.Height = 2;
    full.Flip = true;
    full.Depth = 0.25f;
    full.Layer = 1;
    full.DepthTexture = 1;
    full.DepthNear = 0.1f;
    full.DepthFar = 0.9f;
    full.Wall = Exporter::WallSide{1, 2, 1, 3, 2, 4, std::nullopt};
    full.ArchitectureDepth = Exporter::WallDepth{1, 2, 1, 5};
    full.Level = 1;
    full.Room = 1;
    full.HideAtFarZoom = true;
    full.DynamicShadow = false;
    Exporter::SceneSprite object = full;
    object.Wall.reset();
    object.ArchitectureDepth.reset();
    object.ObjectID = 7;
    object.Shadow = 3;
    object.ShadowBrightness = -4;
    object.FloorShadow = Exporter::ZoomImage{2, 1, 1, 4, 4, std::nullopt};
    object.FloorShadowNear = object.FloorShadow;
    object.FloorShadowFar = object.FloorShadow;
    object.Near = Exporter::ZoomImage{0, 1, 2, 4, 4, 1};
    object.Far = Exporter::ZoomImage{0, 1, 2, 1, 1, 1};
    Exporter::SceneSprite junction = full;
    junction.Wall.reset();
    junction.ArchitectureDepth.reset();
    junction.Junction = Exporter::WallJunction{1, 1, 1, 5, 2, true, true};
    scene.Sprites = {full, object, junction};
    scene.Scenery = std::vector<std::vector<Exporter::SceneSprite>>{{object}};
    scene.SceneryTypes = std::vector<Exporter::SceneryType>{{0x1234, "tree"}};
    scene.SoundSources = {{3, 1, 1, 2, 3}};

    for (int i = 0; i < 3 * 3 * 6; i++) {
        Exporter::TerrainVertex vertex;
        vertex.X = static_cast<float>(i);
        vertex.Y = static_cast<float>(100 + i);
        vertex.R = i % 256;
        vertex.G = 2;
        vertex.B = 3;
        vertex.Dr = 4;
        vertex.Dg = 5;
        vertex.Db = 6;
        vertex.Grass = 255;
        scene.Terrain.push_back(vertex);
    }
    scene.PlacementLift = 1.5f;
    scene.OverhangLift = std::vector<float>(9, 0.5f);

    // One mesh of each kind: an object, a water floor and a roof.
    Exporter::Mesh object_;
    object_.Texture = 2;
    object_.ObjectID = 7;
    object_.Depth = 0.5f;
    object_.Vertices = {{1, 2, 0.5f, 0, 1, 0, 0, 1}, {2, 3, 0.5f, 1, 0, 0, 1, 0}, {3, 4, 0.5f, 1, 1, 1, 0, 0}};
    object_.Level = 1;
    object_.Room = 0;
    object_.NearTexture = 2;
    object_.FarTexture = 2;
    object_.Shadow = 1;
    object_.ShadowBrightness = 2;
    object_.FloorShadow = object.FloorShadow;
    object_.FloorShadowNear = object.FloorShadow;
    object_.FloorShadowFar = object.FloorShadow;
    object_.Tint = std::vector<float>{1, 0.5f, 0.25f, 1};
    object_.Indicator = true;
    object_.Raised = true;
    object_.FoundationSide = std::vector<int>{1, 2, 3};
    object_.FoundationTop = std::vector<int>{1, 2, 3};
    Exporter::Mesh floor;
    floor.Texture = 0;
    floor.Vertices = object_.Vertices;
    floor.Vertices.insert(floor.Vertices.end(), object_.Vertices.begin(), object_.Vertices.end());
    floor.Level = 1;
    floor.Unlit = true;
    floor.Layer = 0;
    floor.Floor = Exporter::FloorSurface{1, 1, 65535, 0, 1, Exporter::WaterSurface{0, 0x410, {}}};
    Exporter::Mesh roof;
    roof.Texture = 0;
    roof.Vertices = object_.Vertices;
    roof.Level = 1;
    roof.Layer = 2;
    roof.Roof = Exporter::RoofSurface{"edge", 3, 0.5f, "roof.bmp"};
    scene.Meshes = {object_, floor, roof};

    scene.CensorRects = {{1, 2, 3, 4, 0.5f}};
    scene.Limitations = {"native engine scene"};
    scene.MissingResources = {"missing"};
    Exporter::OverheadMapRecord map;
    map.Width = 12;
    map.Height = 12;
    map.SamplesPerTile = 4;
    map.Pixels.assign(12 * 12 * 4, 9);
    scene.OverheadMap = map;
    scene.VoxelMap = map;
    scene.OverheadFeedback = std::vector<Exporter::OverheadFeedbackRecord>{{7, "money", "+5", 1, 2, 5, 1, 2, 1, 0, 30}};
    scene.SkillMeters = std::vector<Exporter::SkillMeterRecord>{{7, 2, 5, 1, 2, 1}};
    scene.NonInteractiveObjectIds = std::vector<int>{4, 5};
    scene.ThumbnailFootprintMinX = 1.0f;
    scene.ThumbnailFootprintMaxX = 2.0f;
    scene.ThumbnailFootprintMaxY = 3.0f;
    scene.RoofStories = std::vector<std::uint8_t>(9, 2);
    scene.FloorRooms = std::vector<int>(18, 1);
    scene.FloorLifts = std::vector<float>(18, 0.125f);
    return scene;
}

}  // namespace

TEST_SUITE("LotSceneHandoffTests") {
    TEST_CASE("DirectSceneEqualsTheOneReadFromJson") {
        const auto payload = std::make_shared<const Exporter::ExportedLotScene>(Payload());
        const std::string path = "/lot-scene-handoff-test/scene-1.json";
        SimsSimulation::InMemorySessionAssets::StoreScene<Exporter::ExportedLotScene>(path, payload, [] {
            // Reading the bytes would mean the client went through JSON.
            return SimsSimulation::InMemorySessionAssets::Bytes{};
        });
        auto [direct, root] = LotScene::LoadMetadataWithRoot(path);
        CHECK_FALSE(direct.TerrainVertices);  // worked out from the placement vertices when wanted
        direct.RestoreTerrain();
        auto parsed = LotScene::FromJson(Exporter::BuildJsonScene(*payload).ToString());
        // The one difference, as in the C#: a sprite of no object has no ID rather than 0.
        const auto drop = [](auto& sprites) {
            for (auto& sprite : sprites)
                if (sprite.ObjectID == 0) sprite.ObjectID.reset();
        };
        drop(parsed.Sprites);
        drop(parsed.Scenery->front());
        CHECK(Tests::Dump(direct) == Tests::Dump(parsed));
        CHECK(root == SimsSimulation::InMemorySessionAssets::Canonicalize("/lot-scene-handoff-test"));
        SimsSimulation::InMemorySessionAssets::DeleteFile(path);
    }
}

TEST_CASE("A picture of few colours comes back from its palette form unchanged") {
    Base::Bytes rgba;
    for (int i = 0; i < 600; i++) rgba.insert(rgba.end(), {static_cast<std::uint8_t>(i % 7), 2, 3, static_cast<std::uint8_t>(i % 3)});
    const auto packed = Base::PaletteImage::Pack(rgba.data(), 600);
    REQUIRE(packed);
    CHECK(packed->size() < rgba.size() / 2);
    CHECK(Base::PaletteImage::Unpack(packed->data(), packed->size(), 600) == rgba);
    CHECK_FALSE(Base::PaletteImage::Unpack(packed->data(), packed->size() - 1, 600));
    for (int i = 0; i < 600; i++) rgba[static_cast<std::size_t>(i) * 4 + 1] = static_cast<std::uint8_t>(i);
    for (int i = 0; i < 600; i++) rgba[static_cast<std::size_t>(i) * 4 + 2] = static_cast<std::uint8_t>(i >> 8);
    CHECK_FALSE(Base::PaletteImage::Pack(rgba.data(), 600));
}
