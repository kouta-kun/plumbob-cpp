#include <doctest.h>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>

#include "SimsEngine/Formats/SoundBank.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;

namespace {
// TestGameLocator.Locate, searching upward from the current directory only.
std::optional<std::string> LocateGameDirectory() {
    namespace fs = std::filesystem;
    const char* envGameDir = std::getenv("SIMS_GAME_DIR");
    if (envGameDir && fs::is_directory(envGameDir)) return std::string(envGameDir);

    for (auto dir = fs::current_path();; dir = dir.parent_path()) {
        if (fs::is_directory(dir / "The Sims 1")) return (dir / "The Sims 1").string();
        if (fs::is_directory(dir / "runtime" / "game")) return (dir / "runtime" / "game").string();
        if (dir == dir.parent_path()) break;
    }
    return std::nullopt;
}
}  // namespace

// The SoundBank tests of AudioDecoderTests.cs and HitVmAndAudioParityTests.cs.
TEST_SUITE("AudioDecoderTests") {
    TEST_CASE("NativeSoundBank_MockModeGeneratesValidFallback") {
        const TempDirectory temp("sims-soundbank-mock-");
        SoundBank bank(std::nullopt, temp.Path.string());
        CHECK(bank.IsMock());

        const auto res = bank.Resolve("test_sound_cue");
        REQUIRE(res);
        CHECK(res->Group == "FX");
        CHECK_FALSE(res->IsLoop);
        CHECK(res->Duration > 0);

        const auto filePath = temp.Path / std::filesystem::path(res->RelativePath).filename();
        CHECK(std::filesystem::is_regular_file(filePath));
    }

    TEST_CASE("NativeSoundBank_ProductionModeResolvesOriginalEvents") {
        const auto gameDir = LocateGameDirectory();
        if (!gameDir) return;

        const TempDirectory temp("sims-soundbank-prod-");
        SoundBank bank(gameDir, temp.Path.string());
        CHECK_FALSE(bank.IsMock());

        const auto click = bank.Resolve("ui_click");
        REQUIRE(click);
        CHECK(click->Group == "FX");
        CHECK_FALSE(click->IsLoop);
        CHECK((click->Duration > 0.01f && click->Duration < 1.0f));
        CHECK(std::filesystem::is_regular_file(temp.Path / std::filesystem::path(click->RelativePath).filename()));

        const auto bdoze = bank.Resolve("ui_nhood_bdoze_loop");
        REQUIRE(bdoze);
        CHECK(bdoze->IsLoop);

        const auto vox = bank.Resolve("vox_laugh_giggle");
        REQUIRE(vox);
        CHECK(vox->Group == "VOX");
        CHECK(vox->Duration > 0.1f);

        const auto phone = bank.Resolve("phone_ring");
        REQUIRE(phone);
        CHECK(phone->Duration > 0.1f);

        const auto music = bank.Resolve("bkground_buy1");
        REQUIRE(music);
        CHECK(music->Group == "MUSIC");
        // Per 0057163b.c & MainMusicLoop (simssound.HIT:0xc6), mode music tracks play non-looped and advance playlist entries on end.
        CHECK_FALSE(music->IsLoop);
        CHECK(music->IsPlaylist);
        CHECK(music->RelativePath.ends_with(".mp3"));

        const auto dtn = bank.Resolve("station_dtnhood");
        REQUIRE(dtn);
        CHECK(dtn->Group == "MUSIC");

        const auto missing = bank.Resolve("native_missing_event");
        CHECK_FALSE(missing);
    }
}

TEST_SUITE("HitVmAndAudioParityTests") {
    TEST_CASE("SoundBank_TvSuperstarPrefixMatching_ResolvesNonLoopingPlaylists") {
        const auto gameDir = LocateGameDirectory();
        if (!gameDir) return;

        const TempDirectory temp("sims-tv-ss-");
        SoundBank bank(gameDir, temp.Path.string());
        for (const char* cue : {"tv_superstar_animal", "tv_superstar_animal_norm", "tv_superstar_entertainment",
                                "tv_superstar_news", "tv_superstar_sports"}) {
            INFO(cue);
            const auto res = bank.Resolve(cue);
            REQUIRE(res);
            CHECK(res->Group == "FX");
            CHECK_FALSE(res->IsLoop);
            CHECK(res->IsPlaylist);
        }
    }
}
