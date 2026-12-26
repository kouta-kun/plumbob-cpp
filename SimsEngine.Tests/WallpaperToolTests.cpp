#include <doctest.h>

#include <cstdint>
#include <utility>

#include "SimsEngine/World/WallpaperTool.hpp"
#ifdef SIMS_SDL_TESTS
#include <cmath>

#include <cstdlib>
#include <filesystem>

#include <string_view>

#include "Base/Text.hpp"
#include "SimsEngine/Formats/DrawGroup.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsSDL/Core/WallpaperBrush.hpp"
#include "SimsSimulation/SceneExporter.hpp"
#endif

using SimsEngine::World::WallpaperTool;

// The other cases need RoomMap, SceneExporter or the simulation server. The WallpaperBrush cases are built with the
// client. The second reads Cursors.iff from the game in SIMS_GAME_DIR and passes without it.
TEST_SUITE("WallpaperToolTests") {
    TEST_CASE("CanChangeStyleAllowsOpeningStylesAndRejectsFences") {
        const std::pair<std::uint8_t, bool> rows[] = {{1, true},  {3, true},   {5, true},   {6, true},  {15, true},
                                                      {22, true}, {23, true},  {24, true},  {0, false}, {2, false},
                                                      {12, false}, {13, false}, {14, false}};
        for (const auto& [style, expected] : rows) CHECK(WallpaperTool::CanChangeStyle(style) == expected);
    }

#ifdef SIMS_SDL_TESTS
    TEST_CASE("WallpaperBrushStandsInsideTheTileBesideTheWallItPaints") {
        const std::tuple<int, float, float> rows[] = {{1, 0.0f, 0.5f}, {2, 0.5f, 0.0f}, {4, 1.0f, 0.5f}, {8, 0.5f, 1.0f}};
        for (const auto& [edge, wallX, wallY] : rows) {
            const auto anchor = SimsSDL::WallpaperBrush::OnWall(edge, 0);
            REQUIRE(anchor);
            CHECK(anchor->WallX == wallX);
            CHECK(anchor->WallY == wallY);
            CHECK((anchor->X >= 0.0f && anchor->X <= 1.0f));
            CHECK((anchor->Y >= 0.0f && anchor->Y <= 1.0f));
            CHECK(std::fabs(std::fabs(anchor->X - wallX) + std::fabs(anchor->Y - wallY) - 0.2f) < 0.0005f);
        }
    }

    TEST_CASE("WallpaperBrushDirectionFlipsTheBrushInEveryCameraOrientation") {
        for (int orientation = 0; orientation < 4; orientation++) {
            CHECK(SimsSDL::WallpaperBrush::Direction(true, orientation) !=
                  SimsSDL::WallpaperBrush::Direction(false, orientation));
            CHECK(SimsSDL::WallpaperBrush::Direction(true, orientation) ==
                  SimsSDL::WallpaperBrush::Direction(false, orientation + 1));
        }

        const char* game = std::getenv("SIMS_GAME_DIR");
        if (game == nullptr) return;
        const auto objectsFar = std::filesystem::path(game) / "GameData" / "Objects" / "Objects.far";
        if (!std::filesystem::is_regular_file(objectsFar)) return;

        using namespace SimsEngine::Formats;
        const auto far = FarArchive::Open(objectsFar.string());
        const FarArchive::Entry* entry = far->Find("Cursors.iff");
        if (entry == nullptr) {
            for (const auto& candidate : far->Entries()) {
                const std::string_view suffix = "Cursors.iff";
                if (candidate.Name.size() >= suffix.size() &&
                    Base::EqualsOrdinalIgnoreCase(std::string_view(candidate.Name).substr(candidate.Name.size() - suffix.size()), suffix)) {
                    entry = &candidate;
                    break;
                }
            }
        }
        REQUIRE(entry != nullptr);

        const IffFile cursors(far->Read(*entry), std::string(entry->Name));
        const auto* chunk = cursors.Find(ResourceType::Dgrp, 258);
        REQUIRE(chunk != nullptr);
        const auto dgrp = DrawGroup::Read(cursors, *chunk);

        for (int orientation = 0; orientation < 4; orientation++) {
            for (const bool leansLeft : {false, true}) {
                const int flag = SimsSDL::WallpaperBrush::Direction(leansLeft, orientation);
                const int dir = flag == 1 ? 0 : flag == 4 ? 2 : flag == 16 ? 4 : 6;
                const auto* image = SimsSimulation::SceneExporter::SelectedImage(dgrp, dir, orientation, 2);
                REQUIRE(image != nullptr);
                REQUIRE_FALSE(image->Sprites.empty());
                CHECK(leansLeft == ((image->Sprites[0].Flags & 1) != 0));
            }
        }
    }
#endif
}
