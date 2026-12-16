// The C++ half of AudioDump.cs.
#include <cstdio>
#include <string>
#include <vector>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Text.hpp"
#include "SimsSimulation/RuntimeAdapters.hpp"

using namespace SimsSimulation;

void DumpAudio(const std::string& game, const std::string& work, const std::string& namesPath) {
    std::vector<std::string> names;
    {
        const auto bytes = Base::ReadAllBytes(namesPath);
        std::string line;
        for (const auto b : bytes) {
            if (b == '\n') {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                names.push_back(line);
                line.clear();
            } else {
                line += static_cast<char>(b);
            }
        }
    }
    const auto profile = work + "/profile";
    Base::CreateDirectory(profile);
    bool muted = false;
    const auto write = [&](const Base::Json& message) {
        if (!muted) std::printf("%s\n", message.ToString().c_str());
    };
    const auto Bool = [](bool value) { return value ? "True" : "False"; };

    const auto open = [&](const std::optional<std::string>& install, const std::string& session, const std::string& settings) {
        auto audio = std::make_unique<HitAudioRuntime>(work + "/" + session, settings, write, install);
        audio->Reseed(1234);
        return audio;
    };

    for (const auto& [install, label] :
         std::vector<std::pair<std::optional<std::string>, std::string>>{{game, "game"}, {std::nullopt, "mock"}}) {
        std::printf("--- %s\n", label.c_str());
        auto audio = open(install, label, profile);
        for (std::size_t i = 0; i < names.size(); i += label == "game" ? 1 : 5) {
            const auto& name = names[i];
            if (name.size() >= 12 && Base::EqualsOrdinalIgnoreCase(name.substr(0, 12), "setambience_")) continue;
            const auto owner = static_cast<std::int16_t>(i % 9);
            audio->SuppressActiveDuplicates = label == "mock" && i % 2 == 0;
            bool result = false;
            switch (i % 4) {
                case 0: result = audio->Play(name); break;
                case 1: result = audio->Play(name, i % 8 == 1 ? -5 : static_cast<int>(owner)); break;
                case 2: result = audio->PlayForSimulationObject(name, owner, i % 3 != 0, i % 5 != 0); break;
                default: result = audio->PlayForSimulationObject(name, owner, true, true, "mfkp"[i % 3], static_cast<int>(i % 7)); break;
            }
            std::printf("%zu %s %d\n", i, Bool(result), audio->ActiveVoiceCount());
            if (i % 13 == 0) audio->SetSimulationPaused(true);
            if (i % 13 == 5) audio->SetSimulationPaused(false);
            if (i % 41 == 0) audio->SetSimulationSpeed(static_cast<int>((i / 41) % 4));
            if (i % 17 == 0) audio->End(static_cast<std::int64_t>(i / 2));
            if (i % 29 == 0) audio->StopResource(owner, name);
            if (i % 53 == 0) audio->RemoveOwner(static_cast<int>(i % 9));
            if (i % 97 == 0) {
                const char* groups[] = {"fx", "VOX", "Music", "ambience"};
                audio->SetVolume(groups[(i / 97) % 4], static_cast<float>(i % 11) / 10.0f);
            }
            if (i % 101 == 0) audio->SetPaused(true);
            if (i % 101 == 3) audio->SetPaused(false);
            if (i % 211 == 0) audio->SetMusicModeActive(true);
            if (i % 211 == 100) audio->SetMusicModeActive(false);
            if (i % 307 == 0) audio->StopGroup("MUSIC");
            if (i % 401 == 0) audio->StopModeMusic();
            // Kept under the voice limit: which voice is stolen depends on how long each was paused.
            if (i % 59 == 0) audio->Reset();
        }
        // Voice stealing, with nothing paused.
        audio->Reset();
        audio->SuppressActiveDuplicates = false;
        for (std::size_t i = 0; i < names.size() && i < 2000; i += 3) {
            if (names[i].size() >= 12 && Base::EqualsOrdinalIgnoreCase(names[i].substr(0, 12), "setambience_")) continue;
            const bool played = audio->Play(names[i], static_cast<int>(i % 9));
            std::printf("full %zu %s %d\n", i, Bool(played), audio->ActiveVoiceCount());
        }
        // A blocking dialog lets short sounds that just started play on.
        audio->Reset();
        audio->SetSimulationPaused(false);
        for (const std::size_t i : {100, 101, 102, 2000, 2001}) audio->PlayForSimulationObject(names[i], 4, true, true);
        audio->SetSimulationPaused(true, true);
        audio->PlayResource("", 3, "object_break", false);
        std::printf("%s\n", audio->State().ToString().c_str());
        try {
            audio->SetVolume("none", 1);
        } catch (const Base::ArgumentException&) {
            std::printf("argument-error\n");
        }
        audio->Enable(false);
        std::printf("disabled %s\n", Bool(audio->Play("ui_click")));
        audio->Enable(true);
        audio->Dispose();

        // The ambience draws unseeded random numbers, so only which clips it starts is compared.
        muted = true;
        auto lots = open(install, label + "-lots", "");
        for (const std::int16_t house : {1, 25, 28, 46, 90, 5}) {
            const bool played = lots->PlayLotAmbience(house);
            std::string voices;
            for (const auto& voice : lots->Voices())
                voices += (voices.empty() ? "" : ";") + voice.Name + " " + voice.File + " " + voice.Group + " " + Bool(voice.IsLoop) + " " +
                          std::to_string(voice.OwnerId);
            std::printf("%d %s %s %s\n", house, HitAudioRuntime::LotAmbienceEvent(house).c_str(), Bool(played), voices.c_str());
        }
        lots->Dispose();
        muted = false;
    }
    const auto settings = Base::ReadAllBytes(profile + "/Settings/audio.json");
    std::printf("%.*s\n", static_cast<int>(settings.size()), reinterpret_cast<const char*>(settings.data()));
    for (const float d : {0.0f, 4.0f, 5.0f, 6.0f, 20.0f, 39.9f, 40.0f, 90.0f})
        std::printf("%s\n", Base::Json::FormatSingle(HitAudioRuntime::AttenuationGain(d)).c_str());
}
