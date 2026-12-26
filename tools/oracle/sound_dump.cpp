// The sound bank and HIT VM over every name in names.txt. Mirrors SoundDump.cs.
#include <bit>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "SimsEngine/Formats/HitVm.hpp"
#include "SimsEngine/Formats/SoundBank.hpp"

using namespace SimsEngine::Formats;

namespace {
std::uint64_t h;
std::string session;
std::map<std::string, std::uint64_t> files;
void Out(const std::string& s) {
    std::fwrite(s.data(), 1, s.size(), stdout);
    std::fputc('\n', stdout);
}
void Init() { h = 14695981039346656037ull; }
void Byte(std::uint8_t v) { h = (h ^ v) * 1099511628211ull; }
void A(std::int64_t v) {
    for (int i = 0; i < 8; i++) Byte(static_cast<std::uint8_t>(v >> (8 * i)));
}
void F(float f) { A(std::isnan(f) ? 0x7fc00000 : std::bit_cast<std::int32_t>(f)); }
void S(const std::string& s) {
    A(static_cast<std::int64_t>(s.size()));
    for (const char c : s) Byte(static_cast<std::uint8_t>(c));
}
std::string Hex(std::uint64_t v) {
    char text[20];
    std::snprintf(text, sizeof text, "%016llX", static_cast<unsigned long long>(v));
    return text;
}
std::string N(long long v) { return std::to_string(v); }
std::string Bits(float f) { return N(std::bit_cast<std::int32_t>(f)); }

std::string Audio(const std::string& relative) {
    const auto path = std::filesystem::path(session) / std::filesystem::path(relative).filename();
    std::error_code error;
    if (std::filesystem::is_regular_file(path, error)) {
        std::uint64_t digest = 14695981039346656037ull;
        {
            std::ifstream in(path, std::ios::binary);
            std::vector<char> buffer(1 << 16);
            while (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || in.gcount() > 0)
                for (std::streamsize i = 0; i < in.gcount(); i++)
                    digest = (digest ^ static_cast<std::uint8_t>(buffer[static_cast<std::size_t>(i)])) *
                             1099511628211ull;
        }
        files[relative] = digest;
        std::filesystem::remove(path, error);
    }
    const auto found = files.find(relative);
    return found == files.end() ? "-" : Hex(found->second);
}

std::string R(const std::optional<SoundResolution>& r) {
    if (!r) return "null";
    const auto relative =
        r->RelativePath.starts_with(session) ? r->RelativePath.substr(session.size()) : r->RelativePath;
    return relative + " " + r->Group + " " + Bits(r->Duration) + " " + (r->IsLoop ? "1" : "0") +
           (r->IsPositionalObjectTrack ? "1" : "0") + (r->IsPlaylist ? "1" : "0") + " " + Bits(r->PitchScale) + " " +
           Bits(r->VolumeScale) + " " + N(r->TrackId.value_or(-1)) + " " + Bits(r->SourceRateScale) + " " +
           Audio(r->RelativePath);
}

void Try(const std::string& name, const std::function<void()>& action) {
    try {
        action();
    } catch (const std::exception&) {
        Out(name + " ERR");
    }
}

void Drive(HitVm& vm, const HotTrackDef& track, const std::string& name, int steps, std::int64_t& voice) {
    const auto thread = vm.StartTrack(track, 5, 2, 3, 4, name);
    A(thread ? thread->InstanceId : -1);
    std::deque<std::int64_t> live;
    for (int i = 0; i < steps; i++) {
        for (const auto& command : vm.DrainCommands()) {
            if (const auto* c = dynamic_cast<const HitStartVoiceCommand*>(command.get())) {
                A(1);
                A(c->ThreadId);
                A(c->TrackId);
                A(c->PatchId);
                S(c->Group);
                A(c->IsLoop ? 1 : 0);
                F(c->Gain);
                F(c->Pan);
                F(c->PitchScale);
                A(c->SourceObjectId);
                A(c->IsPositionalObjectTrack ? 1 : 0);
                S(c->EventName);
                if (c->Bank)
                    S(c->Bank->Name());
                else
                    A(-1);
                vm.BindVoice(c->ThreadId, voice);
                live.push_back(voice);
                voice++;
            } else if (const auto* u = dynamic_cast<const HitUpdateVoiceCommand*>(command.get())) {
                A(2);
                A(u->ThreadId);
                A(u->VoiceId);
                F(u->Gain);
                F(u->Pan);
                F(u->PitchScale);
            } else if (const auto* s = dynamic_cast<const HitStopVoiceCommand*>(command.get())) {
                A(3);
                A(s->ThreadId);
                A(s->VoiceId);
            } else if (const auto* p = dynamic_cast<const HitChainPatchCommand*>(command.get())) {
                A(4);
                A(p->ThreadId);
                A(p->VoiceId);
                A(p->PatchId);
                if (p->Bank)
                    S(p->Bank->Name());
                else
                    A(-1);
            } else {
                A(5);
            }
        }
        vm.StepTicks(1 + i * 3);
        if (i % 4 == 3 && !live.empty()) {
            const auto ended = live.front();
            live.pop_front();
            A(vm.OnVoiceEnded(ended) ? 1 : 0);
        }
        if (i == 11) vm.SetSimulationPaused([](HitVm::TrackThread&) { return true; }, true);
        if (i == 13) vm.SetSimulationPaused([](HitVm::TrackThread&) { return true; }, false);
        if (i == 17) vm.SetGlobalRegister(0x7c, 700);
        A(vm.ActiveThreadCount());
        A(vm.MainDuckPriority());
        A(vm.CurrentTick());
        if (thread) {
            if (const auto t = vm.GetThread(thread->InstanceId)) {
                A(t->Pc);
                A(t->LoopPoint);
                A(t->WaitUntilTick);
                A(t->WaitingForSample ? 1 : 0);
                A(t->Killed ? 1 : 0);
                for (const auto r : t->Registers) A(r);
            }
        }
    }
}
}  // namespace

void DumpSound(const std::string& game, const std::string& sessionDirectory, const std::string& namesPath) {
    session = std::filesystem::absolute(sessionDirectory).string() + "/";
    SoundBank bank(game, session.substr(0, session.size() - 1));
    bank.Reseed(1234);

    std::vector<std::string> names;
    std::ifstream in(namesPath);
    for (std::string line; std::getline(in, line);) names.push_back(line);
    Out("names " + N(static_cast<long long>(names.size())));

    for (const auto& name : names) {
        Try(name, [&] {
            const auto* mapping = bank.GetEventMapping(name);
            const auto* track = bank.GetTrackForEvent(name);
            const bool vox = bank.IsDemographicVoxEvent(name);
            const auto killed = bank.GetKilledTrackSymbol(name);
            const auto mode = bank.GetMusicMode(name);
            std::string line = "N " + name + " vox=" + (vox ? "1" : "0") + " killed=" + killed.value_or("") +
                               " mode=" + N(mode.value_or(-1)) + " map=";
            line += mapping ? N(static_cast<int>(mapping->Action)) + "," + N(mapping->TrackId.value_or(-1)) + "," +
                                  N(mapping->MusicMode.value_or(-1))
                            : "-";
            line += " track=";
            line += track ? N(track->TrackId) + "," + std::string(track->Symbol) + "," + std::string(track->Group) + "," + N(track->InitialVol) +
                                "," + N(track->DuckPriority) + "," + N(track->InitialPatchId) + "," +
                                N(track->EntryOffset.value_or(-1))
                          : "-";
            Out(line);
        });
        Try(name, [&] {
            Out("R " + R(bank.Resolve(name)));
            Out("R " + R(bank.Resolve(name)));
        });
        if (bank.IsDemographicVoxEvent(name))
            for (const char code : {'k', 'f', 'm'})
                Try(name, [&] {
                    const auto first = R(bank.ResolveVoice(name, code));
                    const auto second = R(bank.ResolveVoice(name, code, 1));
                    Out("V " + first + " | " + second);
                });
    }
    for (int skill = 0; skill <= 10; skill++) Try("piano", [&] { Out("P " + R(bank.Resolve("piano", skill))); });

    const auto field = [](int a, int b) { return a * 31 + b; };
    const auto shared = bank.CreateVm(field, std::make_shared<Random>(99));
    std::int64_t voice = 1;
    int count = 0;
    for (const auto& name : names) {
        const auto* track = bank.GetTrackForEvent(name);
        if (!track) continue;
        Try("vm " + name, [&] {
            const auto vm = bank.CreateVm(field, std::make_shared<Random>(7));
            Init();
            Drive(*vm, *track, name, 30, voice);
            Out("T " + name + " " + Hex(h));
        });
        Try("shared " + name, [&] {
            Init();
            Drive(*shared, *track, name, 3, voice);
            if (++count % 40 == 0) shared->Reset();
            Out("S " + Hex(h));
        });
    }
    bank.Dispose();
}
