#include <doctest.h>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>

#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/UtkAudio.hpp"
#include "SimsEngine/Formats/XaAudio.hpp"

using namespace SimsEngine::Formats;

namespace {
// TestGameLocator.Locate, searching upward from the current directory only.
std::optional<std::filesystem::path> LocateGameDirectory() {
    namespace fs = std::filesystem;
    const char* envGameDir = std::getenv("SIMS_GAME_DIR");
    if (envGameDir && fs::is_directory(envGameDir)) return fs::path(envGameDir);

    for (auto dir = fs::current_path();; dir = dir.parent_path()) {
        if (fs::is_directory(dir / "The Sims 1")) return dir / "The Sims 1";
        if (fs::is_directory(dir / "runtime" / "game")) return dir / "runtime" / "game";
        if (dir == dir.parent_path()) break;
    }
    return std::nullopt;
}
}  // namespace

// The SoundBank and HitAudioRuntime tests of the C# class belong with those types.
TEST_SUITE("AudioDecoderTests") {
    TEST_CASE("XaAudio_RecognizesMagicAndRejectsInvalid") {
        Base::Bytes validHeader(24);
        validHeader[0] = 'X';
        validHeader[1] = 'A';
        CHECK(XaAudio::IsXa(validHeader));

        Base::Bytes invalidHeader(24);
        invalidHeader[0] = 'R';
        invalidHeader[1] = 'I';
        CHECK_FALSE(XaAudio::IsXa(invalidHeader));

        CHECK_THROWS_AS(XaAudio::Decode(invalidHeader), Base::ArgumentException);
    }

    TEST_CASE("XaAudio_DecodesRealGameSoundFromArchive") {
        const auto gameDir = LocateGameDirectory();
        if (!gameDir) return;

        const auto soundDataFar = *gameDir / "SoundData" / "SoundData.far";
        if (!std::filesystem::is_regular_file(soundDataFar)) return;

        const auto far = FarArchive::Open(soundDataFar.string());
        const auto* entry = far->Find("UI/UI_CLICK.XA");
        REQUIRE(entry != nullptr);

        const auto memory = far->Read(*entry);
        const auto data = memory.Span();
        CHECK(XaAudio::IsXa(data));

        const auto [wav, sampleRate, channels, totalSamples, duration] = XaAudio::Decode(data);
        CHECK(sampleRate == 22050);
        CHECK(channels == 1);
        CHECK(totalSamples == 468);
        CHECK((duration > 0.02f && duration < 0.03f));

        REQUIRE(wav.size() >= 44 + 468 * 2);
        CHECK(wav[0] == 'R');
        CHECK(wav[1] == 'I');
        CHECK(wav[2] == 'F');
        CHECK(wav[3] == 'F');

        CHECK(wav[8] == 'W');
        CHECK(wav[9] == 'A');
        CHECK(wav[10] == 'V');
        CHECK(wav[11] == 'E');

        CHECK(static_cast<std::size_t>(totalSamples) * 2 == wav.size() - 44);
    }

    TEST_CASE("UtkAudio_RecognizesMagicAndRejectsInvalid") {
        Base::Bytes validHeader(32);
        validHeader[0] = 'U';
        validHeader[1] = 'T';
        validHeader[2] = 'M';
        validHeader[3] = '0';
        CHECK(UtkAudio::IsUtk(validHeader));

        const Base::Bytes invalidHeader(32);
        CHECK_FALSE(UtkAudio::IsUtk(invalidHeader));
        CHECK_THROWS_AS(UtkAudio::Decode(invalidHeader), Base::ArgumentException);
    }
}
