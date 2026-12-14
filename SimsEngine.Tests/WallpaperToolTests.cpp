#include <doctest.h>

#include <cstdint>
#include <utility>

#include "SimsEngine/World/WallpaperTool.hpp"

using SimsEngine::World::WallpaperTool;

// The other cases need RoomMap, SceneExporter, WallpaperBrush or the simulation server.
TEST_SUITE("WallpaperToolTests") {
    TEST_CASE("CanChangeStyleAllowsOpeningStylesAndRejectsFences") {
        const std::pair<std::uint8_t, bool> rows[] = {{1, true},  {3, true},   {5, true},   {6, true},  {15, true},
                                                      {22, true}, {23, true},  {24, true},  {0, false}, {2, false},
                                                      {12, false}, {13, false}, {14, false}};
        for (const auto& [style, expected] : rows) CHECK(WallpaperTool::CanChangeStyle(style) == expected);
    }
}
