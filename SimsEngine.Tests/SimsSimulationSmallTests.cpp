#include <doctest.h>

#include <filesystem>

#include "Base/File.hpp"
#include "Base/Path.hpp"
#include "SimsSimulation/AtomicSaveCommitter.hpp"
#include "SimsSimulation/BitmapCodec.hpp"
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
