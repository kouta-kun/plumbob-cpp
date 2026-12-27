#include <doctest.h>

#include <filesystem>

#include "Base/File.hpp"
#include "Base/GsImage.hpp"
#include "Base/Path.hpp"
#include "SimsSimulation/ArtPictures.hpp"
#include "SimsSimulation/AtomicSaveCommitter.hpp"
#include "SimsSimulation/BitmapCodec.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/LotCamera.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/TerrainColors.hpp"

using namespace SimsSimulation;

namespace {
std::string Scratch(const char* name) {
    const auto dir = std::filesystem::temp_directory_path() / (std::string("sims-sim-test-") + name + "-" + Base::NewGuidN());
    std::filesystem::create_directories(dir);
    return dir.string();
}
Base::Bytes Text(const std::string& text) { return Base::Bytes(text.begin(), text.end()); }
std::string ReadText(const std::string& path) {
    const auto bytes = Base::ReadAllBytes(path);
    return std::string(bytes.begin(), bytes.end());
}
}  // namespace

TEST_CASE("AtomicSaveCommitter writes, replaces and deletes together") {
    const std::string root = Scratch("commit");
    const std::string a = Base::Path::Combine(root, "a.txt");
    const std::string b = Base::Path::Combine(Base::Path::Combine(root, "sub"), "b.txt");
    const auto one = Text("one");
    AtomicSaveCommitter::Commit(root, {{a, one}, {b, one}});
    CHECK(ReadText(a) == "one");
    CHECK(ReadText(b) == "one");
    const auto two = Text("two");
    AtomicSaveCommitter::Commit(root, {{a, two}}, {b});
    CHECK(ReadText(a) == "two");
    CHECK(!Base::FileExists(b));
    CHECK(!Base::Directory::Exists(Base::Path::Combine(root, ".save-journal")));
    CHECK(!AtomicSaveCommitter::RecoverIfNeeded(root));
    std::filesystem::remove_all(root);
}

TEST_CASE("AtomicSaveCommitter rolls back when a write cannot complete") {
    const std::string root = Scratch("rollback");
    const std::string a = Base::Path::Combine(root, "a.txt");
    const auto one = Text("one");
    AtomicSaveCommitter::Commit(root, {{a, one}});
    // A directory where the second target should be makes its rename fail after a.txt was replaced.
    const std::string blocked = Base::Path::Combine(root, "blocked");
    std::filesystem::create_directories(Base::Path::Combine(blocked, "child"));
    const auto two = Text("two");
    CHECK_THROWS(AtomicSaveCommitter::Commit(root, {{a, two}, {blocked, two}}));
    CHECK(ReadText(a) == "one");
    std::filesystem::remove_all(root);
}

TEST_CASE("BitmapCodec round trips 24-bit bitmaps") {
    Base::Bytes rgba;
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 5; x++) for (const int v : {x * 40, y * 80, x + y, 255}) rgba.push_back(static_cast<std::uint8_t>(v));
    const auto bmp = BitmapCodec::Write(5, 3, rgba);
    CHECK(bmp.size() == 54 + 16 * 3);
    const auto read = BitmapCodec::Read(bmp);
    CHECK(read.Width == 5);
    CHECK(read.Height == 3);
    CHECK(read.Rgba == rgba);
    CHECK_THROWS_AS(BitmapCodec::Read(Base::Bytes(60, 0)), Base::InvalidDataException);
    CHECK(BitmapCodec::Check(Base::Bytes(bmp.begin(), bmp.begin() + 54), bmp.size()) == 5);
    const auto strip = BitmapCodec::ReadColumns(bmp, 3, 4);  // two columns are left
    CHECK(strip.Width == 2);
    CHECK(strip.Height == 3);
    Base::Bytes expected;
    for (int y = 0; y < 3; y++) expected.insert(expected.end(), rgba.begin() + (y * 5 + 3) * 4, rgba.begin() + (y + 1) * 5 * 4);
    CHECK(strip.Rgba == expected);
}

TEST_CASE("Neighborhoods names and slots") {
    CHECK(Neighborhoods::DirectoryName(1) == "UserData");
    CHECK(Neighborhoods::DirectoryName(12) == "UserData12");
    CHECK_THROWS_AS(Neighborhoods::DirectoryName(0), Base::ArgumentOutOfRangeException);
    CHECK(Neighborhoods::Number("userdata7") == 7);
    CHECK(Neighborhoods::Number("UserData") == 1);
    CHECK(!Neighborhoods::Number("UserData100").has_value());
    CHECK(!Neighborhoods::Number("Other").has_value());
    CHECK(Neighborhoods::StorageSlot("save", 1) == "save");
    CHECK(Neighborhoods::StorageSlot("save", 3) == "neighborhood3-save");
    CHECK(Neighborhoods::IsReservedSlot("Neighborhood12-x"));
    CHECK(!Neighborhoods::IsReservedSlot("neighborhood-x"));
    CHECK_THROWS_AS(Neighborhoods::StorageSlot("neighborhood2-a", 1), Base::ArgumentException);
}

TEST_CASE("LotCamera rotates tiles and junction flags") {
    const LotCamera camera(1, 64, 32);
    CHECK(camera.SourceTile(3, 4) == std::pair<int, int>(4, 28));
    CHECK(camera.CameraPoint(10, 5).X == 27.0f);
    CHECK(camera.UnrotateJunction(camera.RotateJunction(0x35)) == 0x35);
    CHECK(LotCamera(-1, 1, 1).Orientation() == 3);
}

TEST_CASE("TerrainColor lerp truncates like the C#") {
    const auto mid = TerrainColor::Lerp({0, 100, 255}, {255, 0, 0}, 0.5f);
    CHECK(mid.R == 127);
    CHECK(mid.G == 50);
    CHECK(mid.B == 127);
}

TEST_CASE("InMemorySessionAssets keeps files and scenes under enabled roots") {
    const std::string root = Scratch("memory");
    const std::string other = Scratch("memory-other");
    InMemorySessionAssets::EnableRoot(root);
    CHECK(InMemorySessionAssets::IsInMemoryPath(Base::Path::Combine(root, "a/b.bin")));
    CHECK_FALSE(InMemorySessionAssets::IsInMemoryPath(other));
    const std::string a = Base::Path::Combine(root, "a.bin");
    InMemorySessionAssets::StoreFile(a, {1, 2, 3});
    CHECK(InMemorySessionAssets::ContainsFile(a));
    CHECK(InMemorySessionAssets::FileExists(a));
    REQUIRE(InMemorySessionAssets::TryReadBytes(a));
    CHECK(InMemorySessionAssets::TryReadBytes(a)->size() == 3);
    CHECK_FALSE(InMemorySessionAssets::TryReadBytes(Base::Path::Combine(root, "missing")));
    int built = 0;
    for (int revision : {1, 5, 9}) {
        const std::string path = Base::Path::Combine(root, "scene-" + std::to_string(revision) + ".json");
        InMemorySessionAssets::StoreScene<int>(path, std::make_shared<const int>(revision), [&built, revision] {
            built++;
            return InMemorySessionAssets::Bytes(static_cast<std::size_t>(revision), 7);
        });
    }
    CHECK(built == 0);  // serialized on first read
    const std::string five = Base::Path::Combine(root, "scene-5.json");
    CHECK(InMemorySessionAssets::TryReadBytes(five)->size() == 5);
    CHECK(InMemorySessionAssets::TryReadBytes(five)->size() == 5);
    CHECK(built == 1);
    REQUIRE(InMemorySessionAssets::TryGetPayload<int>(five));
    CHECK(*InMemorySessionAssets::TryGetPayload<int>(five) == 5);
    CHECK_FALSE(InMemorySessionAssets::TryGetPayload<double>(five));
    CHECK(InMemorySessionAssets::TotalDirectBytesIn(root) == 3 + 5);
    InMemorySessionAssets::PruneOldScenes(root, 5);
    CHECK_FALSE(InMemorySessionAssets::ContainsFile(Base::Path::Combine(root, "scene-1.json")));
    CHECK(InMemorySessionAssets::ContainsFile(five));
    InMemorySessionAssets::RetainOnly(root, {});
    CHECK_FALSE(InMemorySessionAssets::ContainsFile(a));
    CHECK(InMemorySessionAssets::ContainsFile(five));
    InMemorySessionAssets::DisableAndClearRoot(root);
    CHECK_FALSE(InMemorySessionAssets::IsInMemoryPath(root));
    CHECK_FALSE(InMemorySessionAssets::ContainsFile(five));
}

TEST_CASE("Art pictures are found by their sprite and variant") {
    namespace Art = SimsSimulation::ArtPictures;
    const Base::Bytes indices(64, 1), rgb{1, 2, 3, 4, 5, 6};
    const auto picture = Base::GsImage::FromIndexed(indices.data(), 8, 8, rgb.data(), 2);
    const auto name = Art::Name('w', "/a/b/WallThing.wll", 1793);
    CHECK(name == "w/wallthing.wll/1793");
    Art::Writer writer;
    writer.Add(name, Art::WallVariant(515, 1, false), 15, 16, picture);
    writer.Add(name, Art::WallVariant(515, 2, true), 15, 16, picture);
    writer.Add(Art::Name('f', "floors.iff", 513), 0, 16, 16, picture);
    CHECK(writer.Pictures() == 1);
    const auto dir = std::filesystem::temp_directory_path() / ("sims-art-test-" + Base::NewGuidN());
    std::filesystem::create_directories(dir);
    Base::WriteAllBytes((dir / std::string(Art::FileName)).string(), writer.Finish());
    const auto found = Art::Find(dir.string(), name, Art::WallVariant(515, 2, true));
    REQUIRE(found);
    CHECK(found->Width == 15);
    CHECK(found->Height == 16);
    CHECK(*found->Gs == picture);
    CHECK_FALSE(Art::Find(dir.string(), name, Art::WallVariant(515, 3, true)));
    CHECK_FALSE(Art::Find(dir.string(), Art::Name('f', "other.flr", 513), 0));
    Art::Release();
    std::filesystem::remove_all(dir);
}

TEST_CASE("A wall drawn from its art and mask shows the art where the mask does") {
    namespace Image = Base::GsImage;
    // 2x3 art of one colour under a mask that leaves out its top left pixel and its whole bottom row.
    const Base::Bytes art(6, 0), mask{0, 1, 1, 1, 0, 0};
    constexpr std::uint32_t ArtColours[1] = {0x80302010}, MaskColours[2] = {0, 0xFFFFFFFF};
    const auto wall = Image::MakeComposite(Image::Make(art.data(), 2, 3, ArtColours, 1),
                                           Image::Make(mask.data(), 2, 3, MaskColours, 2), 1, true);
    const auto read = Image::ReadComposite(wall);
    REQUIRE(read);
    CHECK(read->Height == 4);
    // A row down for the seal, and drawn again a row higher.
    const auto rgba = Image::CompositeToRgba(*read);
    const std::vector<int> expected{0, 1, 1, 1, 1, 1, 0, 0};
    for (int i = 0; i < 8; i++) {
        CHECK((rgba[static_cast<std::size_t>(i) * 4 + 3] != 0) == (expected[static_cast<std::size_t>(i)] != 0));
        CHECK(read->OpaqueAt(i % 2, i / 2) == (expected[static_cast<std::size_t>(i)] != 0));
    }
    CHECK(rgba[4] == 0x10);
    CHECK(rgba[7] == 255);
    CHECK_FALSE(Image::ReadComposite(Base::Bytes(wall.begin(), wall.end() - 16)));
}

TEST_CASE("A GS picture is the bitmap it was made from") {
    // 20x3: padded for the GS, in 4 bits an index.
    Base::Bytes indices(60);
    for (std::size_t i = 0; i < indices.size(); i++) indices[i] = static_cast<std::uint8_t>(i % 3);
    const Base::Bytes rgb{10, 20, 30, 40, 50, 60, 70, 80, 90};
    const auto picture = Base::GsImage::FromIndexed(indices.data(), 20, 3, rgb.data(), 3);
    CHECK(picture.size() % 16 == 0);
    const auto view = Base::GsImage::Read(picture);
    REQUIRE(view);
    CHECK(view->Narrow);
    CHECK(view->Stored == 32);
    const auto read = SimsSimulation::BitmapCodec::Read(picture);
    CHECK(read.Width == 20);
    CHECK(read.Height == 3);
    for (std::size_t i = 0; i < indices.size(); i++) {
        CHECK(read.Rgba[i * 4] == rgb[indices[i] * 3]);
        CHECK(read.Rgba[i * 4 + 3] == 255);
    }
    CHECK_FALSE(Base::GsImage::Read(Base::Bytes(picture.begin(), picture.end() - 16)));

    // More than 16 colours: 8 bits, and the palette in the GS's order reads back.
    Base::Bytes rgba(40 * 4);
    for (std::size_t i = 0; i < 40; i++) {
        rgba[i * 4] = static_cast<std::uint8_t>(i * 6);
        rgba[i * 4 + 3] = 255;
    }
    const auto wide = SimsSimulation::BitmapCodec::Read(Base::GsImage::FromPremultiplied(rgba.data(), 40, 1));
    CHECK(wide.Rgba == rgba);
}
