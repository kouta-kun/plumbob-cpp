#include <doctest.h>

#include <filesystem>
#include <string>

#include "Base/File.hpp"
#include "ChunkBuilder.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;
using SimsEngine::World::FloorCatalog;
using SimsEngine::World::MaterialPrices;

namespace {
Base::Bytes FloorFile(const std::string& name, const std::string& price) {
    const auto strings = ChunkBuilder()
                             .S16(-3)
                             .S16(3)
                             .U8(1)
                             .CString(name)
                             .CString("")
                             .U8(1)
                             .CString(price)
                             .CString("")
                             .U8(1)
                             .CString("test floor")
                             .CString("")
                             .ToArray();
    return ChunkBuilder::File({{"STR#", 0, strings}});
}
}  // namespace

// The other cases need SceneExporter, PersistWriter readers or WorldBootstrap.
TEST_SUITE("FloorCatalogTests") {
    TEST_CASE("OpensSortedFlrResourcesAtTheFirstDynamicPatternId") {
        const TempDirectory root("floor-catalog-");
        const auto floors = root.Path / "GameData" / "Floors";
        std::filesystem::create_directories(floors);
        const auto buildStrings = ChunkBuilder()
                                      .S16(-3)
                                      .S16(3)
                                      .U8(1)
                                      .CString("10")
                                      .CString("")
                                      .U8(1)
                                      .CString("Base")
                                      .CString("")
                                      .U8(1)
                                      .CString("base")
                                      .CString("")
                                      .ToArray();
        Base::WriteAllBytes((root.Path / "GameData" / "Build.iff").string(),
                            ChunkBuilder::File({{"STR#", 0x82, buildStrings}}));
        Base::WriteAllBytes((floors / "zeta.flr").string(), FloorFile("Zeta", "42"));
        Base::WriteAllBytes((floors / "alpha.flr").string(), FloorFile("Alpha", "37"));

        const auto catalog = FloorCatalog::Open(root.Path.string());

        CHECK(catalog.Price(256) == 37);
        CHECK(catalog.Price(257) == 42);
    }

    TEST_CASE("IncludesProviderAssignedFlrIdsBeyondBuildStringCatalog") {
        const auto strings = ChunkBuilder()
                                 .S16(-3)
                                 .S16(3)
                                 .U8(1)
                                 .CString("10")
                                 .CString("")
                                 .U8(1)
                                 .CString("Carpet")
                                 .CString("")
                                 .U8(1)
                                 .CString("base floor")
                                 .CString("")
                                 .ToArray();
        const IffFile build(ChunkBuilder::File({{"STR#", 0x82, strings}}), "Build.iff");

        const auto catalog = FloorCatalog::Read(build, 1, MaterialPrices{{256, 37}, {65534, 100}});

        CHECK(catalog.Contains(1));
        CHECK(catalog.Contains(256));
        CHECK(catalog.Price(256) == 37);
        CHECK_FALSE(catalog.Contains(65534));
    }
}
