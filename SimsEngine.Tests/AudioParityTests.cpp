#include <doctest.h>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <set>
#include <utility>
#include <vector>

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

// Assert.Contains / DoesNotContain with OrdinalIgnoreCase, on the ASCII text of these tests.
bool Contains(const std::string& text, const std::string& part) {
    const auto lower = [](std::string s) {
        for (auto& c : s)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        return s;
    };
    return lower(text).find(lower(part)) != std::string::npos;
}
}  // namespace

// The tests that need HitAudioRuntime, the simulation or the client are not here.
TEST_SUITE("AudioParityTests") {
    TEST_CASE("NativeSoundBank_ResolvesVoicePatchesByDemographic") {
        const auto gameDir = LocateGameDirectory();
        if (!gameDir) return;

        const TempDirectory temp("sims-voice-demo-");
        SoundBank bank(gameDir, temp.Path.string());
        const auto male = bank.ResolveVoice("vox_laugh_giggle", u'm', 1);
        REQUIRE(male);
        const auto female = bank.ResolveVoice("vox_laugh_giggle", u'f', 1);
        REQUIRE(female);
        const auto child = bank.ResolveVoice("vox_laugh_giggle", u'k', 1);
        REQUIRE(child);
        CHECK(male->Group == "VOX");
        CHECK(female->Group == "VOX");
        CHECK(child->Group == "VOX");
        CHECK(Contains(male->RelativePath, "gigglem"));
        CHECK(Contains(female->RelativePath, "gigglef"));
        CHECK(Contains(child->RelativePath, "gigglek"));

        CHECK(male->RelativePath != female->RelativePath);
        CHECK(male->RelativePath != child->RelativePath);
        CHECK(female->RelativePath != child->RelativePath);
    }

    TEST_CASE("NativeSoundBank_NeighborhoodMusicModes_ResolveAllExpansions") {
        const auto gameDir = LocateGameDirectory();
        if (!gameDir) return;

        const TempDirectory temp("sims-modes-demo-");
        SoundBank bank(gameDir, temp.Path.string());
        const auto superstar = bank.Resolve("station_superstar");
        REQUIRE(superstar);
        CHECK(superstar->Group == "MUSIC");
        CHECK(Contains(superstar->RelativePath, "sep6_"));
        const auto magicTown = bank.Resolve("music_magictown");
        REQUIRE(magicTown);
        CHECK(magicTown->Group == "MUSIC");
        CHECK(Contains(magicTown->RelativePath, "sep7_"));
        const auto vacation = bank.Resolve("station_vacation");
        REQUIRE(vacation);
        CHECK(vacation->Group == "MUSIC");
        const auto dt = bank.Resolve("station_dtnhood");
        REQUIRE(dt);
        CHECK(dt->Group == "MUSIC");
        const auto unleashed = bank.Resolve("station_unleashed");
        REQUIRE(unleashed);
        CHECK(unleashed->Group == "MUSIC");
        CHECK(Contains(unleashed->RelativePath, "sul_zyd"));
        CHECK_FALSE(Contains(unleashed->RelativePath, "nhood"));
        const auto nhood = bank.Resolve("bkground_nhood1");
        REQUIRE(nhood);
        CHECK(nhood->Group == "MUSIC");
    }

    TEST_CASE("NativeSoundBank_PlaylistRotation_AdvancesTrackIndex") {
        const auto gameDir = LocateGameDirectory();
        if (!gameDir) return;

        const TempDirectory temp("sims-playlist-demo-");
        SoundBank bank(gameDir, temp.Path.string());
        const auto track1 = bank.Resolve("bkground_buy1");
        const auto track2 = bank.Resolve("bkground_buy1");
        const auto track3 = bank.Resolve("bkground_buy1");
        REQUIRE(track1);
        REQUIRE(track2);
        REQUIRE(track3);

        CHECK(track1->RelativePath != track2->RelativePath);
        CHECK(track2->RelativePath != track3->RelativePath);
        CHECK(track1->RelativePath != track3->RelativePath);
    }

    TEST_CASE("NativeSoundBank_ResolveVoice_AllDemographics_And_UnknownFallback") {
        const auto gameDir = LocateGameDirectory();
        if (!gameDir) return;

        const TempDirectory temp("sims-voice-all-demo-");
        SoundBank bank(gameDir, temp.Path.string());
        const auto male = bank.ResolveVoice("vox_laugh_giggle", u'm', 1);
        REQUIRE(male);
        const auto female = bank.ResolveVoice("vox_laugh_giggle", u'f', 1);
        REQUIRE(female);
        const auto child = bank.ResolveVoice("vox_laugh_giggle", u'k', 1);
        REQUIRE(child);
        CHECK(Contains(male->RelativePath, "gigglem"));
        CHECK(Contains(female->RelativePath, "gigglef"));
        CHECK(Contains(child->RelativePath, "gigglek"));
        const auto maleUpper = bank.ResolveVoice("vox_laugh_giggle", u'M', 1);
        REQUIRE(maleUpper);
        const auto femaleUpper = bank.ResolveVoice("vox_laugh_giggle", u'F', 1);
        REQUIRE(femaleUpper);
        const auto childUpper = bank.ResolveVoice("vox_laugh_giggle", u'K', 1);
        REQUIRE(childUpper);
        CHECK(male->RelativePath == maleUpper->RelativePath);
        CHECK(female->RelativePath == femaleUpper->RelativePath);
        CHECK(child->RelativePath == childUpper->RelativePath);
        const auto unknownZ = bank.ResolveVoice("vox_laugh_giggle", u'z', 1);
        REQUIRE(unknownZ);
        CHECK(male->RelativePath == unknownZ->RelativePath);
        const auto unknownQ = bank.ResolveVoice("vox_laugh_giggle", u'?', 1);
        REQUIRE(unknownQ);
        CHECK(male->RelativePath == unknownQ->RelativePath);
        const auto unknown0 = bank.ResolveVoice("vox_laugh_giggle", u'0', 1);
        REQUIRE(unknown0);
        CHECK(male->RelativePath == unknown0->RelativePath);
        const auto unknownEx = bank.ResolveVoice("vox_laugh_giggle", u'!', 1);
        REQUIRE(unknownEx);
        CHECK(male->RelativePath == unknownEx->RelativePath);
        const auto childFallback = bank.ResolveVoice("vox_flirtee_giggle", u'k', 1);
        REQUIRE(childFallback);
        CHECK((Contains(childFallback->RelativePath, "gigglef") ||
               Contains(childFallback->RelativePath, "gigglem")));
    }

    TEST_CASE("NativeSoundBank_CacheKeyIsolation_PreventsCrossDemographicAndVariationCollisions") {
        const auto gameDir = LocateGameDirectory();
        if (!gameDir) return;

        const TempDirectory temp("sims-cache-isolation-");
        SoundBank bank(gameDir, temp.Path.string());
        const auto m1 = bank.ResolveVoice("vox_laugh_giggle", u'm', 1);
        REQUIRE(m1);
        CHECK(Contains(m1->RelativePath, "gigglem"));
        const auto f1 = bank.ResolveVoice("vox_laugh_giggle", u'f', 1);
        REQUIRE(f1);
        CHECK(Contains(f1->RelativePath, "gigglef"));
        const auto k1 = bank.ResolveVoice("vox_laugh_giggle", u'k', 1);
        REQUIRE(k1);
        CHECK(Contains(k1->RelativePath, "gigglek"));
        const auto k2 = bank.ResolveVoice("vox_laugh_giggle", u'k', 2);
        REQUIRE(k2);
        CHECK(Contains(k2->RelativePath, "gigglek"));

        const auto generic = bank.Resolve("vox_laugh_giggle");

        const auto m1Recheck = bank.ResolveVoice("vox_laugh_giggle", u'm', 1);
        REQUIRE(m1Recheck);
        CHECK(m1->RelativePath == m1Recheck->RelativePath);
        const auto f1Recheck = bank.ResolveVoice("vox_laugh_giggle", u'f', 1);
        REQUIRE(f1Recheck);
        CHECK(f1->RelativePath == f1Recheck->RelativePath);
        const auto k1Recheck = bank.ResolveVoice("vox_laugh_giggle", u'k', 1);
        REQUIRE(k1Recheck);
        CHECK(k1->RelativePath == k1Recheck->RelativePath);
        const auto k2Recheck = bank.ResolveVoice("vox_laugh_giggle", u'k', 2);
        REQUIRE(k2Recheck);
        CHECK(k2->RelativePath == k2Recheck->RelativePath);

        CHECK(m1->RelativePath != f1->RelativePath);
        CHECK(f1->RelativePath != k1->RelativePath);
        CHECK(m1->RelativePath != k1->RelativePath);
        CHECK(k1->RelativePath != k2->RelativePath);
        if (generic) {
            CHECK(m1->RelativePath != generic->RelativePath);
        }
    }

    TEST_CASE("NativeSoundBank_ExpansionMusicModes_AndPlaylistRotation_RoundRobinWrapAround") {
        const auto gameDir = LocateGameDirectory();
        if (!gameDir) return;

        const TempDirectory temp("sims-music-modes-rot-");
        SoundBank bank(gameDir, temp.Path.string());
        const auto superstar = bank.Resolve("station_superstar");
        REQUIRE(superstar);
        CHECK(superstar->Group == "MUSIC");
        CHECK(Contains(superstar->RelativePath, "sep6_"));
        const auto superstarTrans = bank.Resolve("music_superstar_transition");
        REQUIRE(superstarTrans);
        CHECK(superstarTrans->Group == "MUSIC");
        CHECK(Contains(superstarTrans->RelativePath, "sep6_"));
        const auto magicTown = bank.Resolve("music_magictown");
        REQUIRE(magicTown);
        CHECK(magicTown->Group == "MUSIC");
        CHECK(Contains(magicTown->RelativePath, "sep7_"));
        const auto magicTownCredits = bank.Resolve("music_magictown_credits");
        REQUIRE(magicTownCredits);
        CHECK(magicTownCredits->Group == "MUSIC");
        CHECK(Contains(magicTownCredits->RelativePath, "sep7_credits"));
        const auto unleashed = bank.Resolve("station_unleashed");
        REQUIRE(unleashed);
        CHECK(unleashed->Group == "MUSIC");
        CHECK(Contains(unleashed->RelativePath, "sul_zyd"));
        CHECK_FALSE(Contains(unleashed->RelativePath, "nhood"));
        const auto nhoodUS = bank.Resolve("nhoodus");
        REQUIRE(nhoodUS);
        CHECK(nhoodUS->Group == "MUSIC");
        INFO("Expected NhoodUS track, got " << nhoodUS->RelativePath);
        CHECK((Contains(nhoodUS->RelativePath, "nhood") || Contains(nhoodUS->RelativePath, "latin")));
        CHECK_FALSE(Contains(nhoodUS->RelativePath, "sul_zyd"));
        const auto magicBuild = bank.Resolve("music_magictown_build");
        REQUIRE(magicBuild);
        CHECK(magicBuild->Group == "MUSIC");
        const auto magicBuy = bank.Resolve("music_magictown_buy");
        REQUIRE(magicBuy);
        CHECK(magicBuy->Group == "MUSIC");

        const TempDirectory rotDir("sims-music-rot-fresh-");
        SoundBank rotBank(gameDir, rotDir.Path.string());

        std::vector<std::string> superstarTracks;
        for (int i = 0; i < 6; i++) {
            const auto track = rotBank.Resolve("station_superstar");
            REQUIRE(track);
            superstarTracks.push_back(track->RelativePath);
        }

        CHECK(std::set<std::string>(superstarTracks.begin(), superstarTracks.end()).size() == 6);

        const auto wrappedTrack1 = rotBank.Resolve("station_superstar");
        REQUIRE(wrappedTrack1);
        CHECK(wrappedTrack1->RelativePath.find("_0_") != std::string::npos);
        CHECK(superstarTracks[0] == wrappedTrack1->RelativePath);

        const auto wrappedTrack2 = rotBank.Resolve("station_superstar");
        REQUIRE(wrappedTrack2);
        CHECK(wrappedTrack2->RelativePath.find("_1_") != std::string::npos);
        CHECK(superstarTracks[1] == wrappedTrack2->RelativePath);

        const auto c1 = rotBank.Resolve("music_magictown_credits");
        const auto c2 = rotBank.Resolve("music_magictown_credits");
        const auto c3 = rotBank.Resolve("music_magictown_credits");

        REQUIRE(c1);
        REQUIRE(c2);
        REQUIRE(c3);
        CHECK(c1->RelativePath == c2->RelativePath);
        CHECK(c2->RelativePath == c3->RelativePath);
    }

    TEST_CASE("NativeSoundBank_ExpansionPacksDownloadsStationsAndPetVox_ResolveParity") {
        const auto gameDir = LocateGameDirectory();
        if (!gameDir) return;

        const TempDirectory temp("sims-exp-dl-parity-");
        SoundBank bank(gameDir, temp.Path.string());
        const auto bedCoin = bank.Resolve("Bed_CoinDrop");
        REQUIRE(bedCoin);
        const auto cuckoo = bank.Resolve("Cuckoo_Clock");
        REQUIRE(cuckoo);
        const auto hamster = bank.Resolve("Hamster_Attack");
        REQUIRE(hamster);
        const auto dogBark = bank.ResolveVoice("voxdog_barkb", u'm');
        REQUIRE(dogBark);
        CHECK(dogBark->Group == "VOX");
        const auto catMew = bank.ResolveVoice("voxcat_mew", u'f');
        REQUIRE(catMew);
        CHECK(catMew->Group == "VOX");
        CHECK(bank.IsDemographicVoxEvent("clown_picture_vox"));
        CHECK(bank.IsDemographicVoxEvent("sick_cough_mild_sitting"));
        const auto coughF = bank.ResolveVoice("sick_cough_mild_sitting", u'f');
        REQUIRE(coughF);
        const auto coughM = bank.ResolveVoice("sick_cough_mild_sitting", u'm');
        REQUIRE(coughM);
        CHECK(coughF->RelativePath != coughM->RelativePath);

        CHECK_FALSE(bank.Resolve("bkground_live"));
        CHECK_FALSE(bank.Resolve("bkground_option"));
        CHECK_FALSE(bank.Resolve("bkground_options"));
        CHECK_FALSE(bank.Resolve("bkground_family"));
        CHECK_FALSE(bank.Resolve("bkground_fade"));
        CHECK(bank.GetMusicMode("bkground_live") == 0);
        CHECK(bank.GetMusicMode("bkground_option") == 7);
        CHECK(bank.GetMusicMode("bkground_options") == 7);
        CHECK(bank.GetMusicMode("bkground_family") == 8);
        CHECK(bank.GetMusicMode("bkground_fade") == 9);
        const auto radioClass = bank.Resolve("radio_class");
        REQUIRE(radioClass);
        CHECK(radioClass->Group == "MUSIC");
        const auto ezCheap = bank.Resolve("station_ezcheap");
        REQUIRE(ezCheap);
        CHECK(ezCheap->Group == "MUSIC");
        const auto tvAction = bank.Resolve("tv_action_norm");
        REQUIRE(tvAction);
        const auto piano = bank.Resolve("play_piano");
        REQUIRE(piano);
        CHECK(piano->Group == "MUSIC");
    }

    TEST_CASE("NativeSoundBank_FootstepsAndCrossHotIds_NeverCollideWithExpansionHitLists") {
        const auto gameDir = LocateGameDirectory();
        if (!gameDir) return;

        const TempDirectory temp("sims-footstep-parity-");
        SoundBank bank(gameDir, temp.Path.string());
        const std::pair<const char*, const char*> footsteps[] = {
            {"footstep_hard", "feet_hard"},
            {"footstep_terrain", "feet_terrain"},
            {"footstep_soft", "feet_soft"},
            {"footstep_medium", "feet_medium"},
            {"footstep_hard_noshoe", "footstep_hard_noshoe"},
            {"footstep_medium_noshoe", "footstep_medium_noshoe"},
            {"footstep_soft_noshoe", "footstep_soft_noshoe"},
            {"footstep_puddle", "puddle"},
            {"footstep_plant", "plant"},
            {"footstep_trash", "trash"},
            {"footstep_roach", "roach"},
        };

        for (const auto& [cue, expectedSubstring] : footsteps) {
            INFO(cue);
            const auto res = bank.Resolve(cue);
            REQUIRE(res);
            CHECK(res->Group == "FX");
            CHECK_FALSE(res->IsLoop);
            CHECK_FALSE(Contains(res->RelativePath, "stripper"));
            CHECK(Contains(res->RelativePath, expectedSubstring));
        }
    }
}
