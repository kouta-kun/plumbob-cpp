// The C++ half of AnimDump.cs.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsSimulation/AvatarAnimations.hpp"

using namespace SimsEngine;
using namespace SimsEngine::Simulation;
using SimsSimulation::AvatarAnimations;

namespace {

std::string Bits(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    char text[16];
    std::snprintf(text, sizeof text, "%08x", bits);
    return text;
}

std::string Vec(Base::Vector3 v) { return Bits(v.X) + "," + Bits(v.Y) + "," + Bits(v.Z); }

std::string ClipName(const AvatarAnimations::ClipPointer& clip) { return clip ? clip->Name : "-"; }

std::string Marker(const std::optional<AvatarAnimationMarker>& marker) {
    return marker ? Bits(marker->NormalizedTime) + "/" + marker->Bone : "null";
}

std::string Pad(long long value, int width) {
    char text[32];
    std::snprintf(text, sizeof text, "%0*lld", width, value);
    return text;
}

// Everything a clip holds, to compare two made separately from the same animation.
std::string Signature(const AvatarAnimationClip& clip) {
    std::string out = clip.Name + " " + std::to_string(clip.FrameCount) + " " + std::to_string(clip.StandardDistance) + " " +
                      std::to_string(clip.DurationMilliseconds) + " " + Vec(clip.StandardOffset()) + " " + Marker(clip.LocomotionMarkerOne) +
                      " " + Marker(clip.LocomotionMarkerTwo);
    if (const auto samples = clip.StandardRootMotionSamples())
        for (const auto& v : *samples) out += " " + Vec(v);
    for (const auto& e : clip.Events) out += " " + std::to_string(e.TimeMilliseconds) + ":" + std::to_string(e.Value);
    if (clip.SoundEvents)
        for (const auto& e : *clip.SoundEvents)
            out += " " + std::to_string(e.TimeMilliseconds) + e.PackId + "|" + e.Resource + "|" + e.Cue + "|" + e.BoneName +
                   std::to_string(e.Loop) + std::to_string(e.Stop);
    return out;
}

// Prints the table sorted by the same keys as the C# dump.
template <typename Table, typename KeyText, typename Line>
void PrintTable(const Table& table, KeyText sortKey, Line line) {
    std::vector<std::pair<std::string, std::string>> rows;
    for (const auto& pair : table) rows.emplace_back(sortKey(pair.first), line(pair.first, *pair.second));
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& row : rows) std::printf("%s\n", row.second.c_str());
}

}  // namespace

void DumpAnim(const std::string& game) {
    auto library = Content::GlobalLibrary::Open(game);
    const auto userData = std::filesystem::path(game) / "UserData";
    auto registry = Content::ObjectRegistry::Scan(game, (userData / "Characters").string());
    const auto catalog = AvatarAnimations::ReadCatalog(game, registry.get());
    std::printf("catalog %d\n", static_cast<int>(catalog->Count()));
    std::vector<std::pair<std::string, AvatarAnimations::ClipPointer>> clips;
    for (const auto& pair : *catalog) clips.emplace_back(pair.first, pair.second);
    std::sort(clips.begin(), clips.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [name, clip] : clips) {
        const auto samples = clip->StandardRootMotionSamples();
        std::uint64_t hash = 14695981039346656037ULL;
        if (samples)
            for (const auto& v : *samples)
                for (const float f : {v.X, v.Y, v.Z}) {
                    std::uint32_t bits;
                    std::memcpy(&bits, &f, sizeof bits);
                    hash = (hash ^ bits) * 1099511628211ULL;
                }
        std::printf("clip %s %s frames %d dist %s dur %s offset %s samples %s %016llx m1 %s m2 %s\n", name.c_str(),
                    clip->Name.c_str(), clip->FrameCount, Bits(clip->StandardDistance).c_str(),
                    Bits(clip->DurationMilliseconds).c_str(), Vec(clip->StandardOffset()).c_str(),
                    samples ? std::to_string(samples->size()).c_str() : "null", static_cast<unsigned long long>(hash),
                    Marker(clip->LocomotionMarkerOne).c_str(), Marker(clip->LocomotionMarkerTwo).c_str());
        std::string events;
        for (const auto& e : clip->Events) events += (events.empty() ? "" : " ") + std::to_string(e.TimeMilliseconds) + ":" + std::to_string(e.Value);
        std::printf("  events %s\n", events.c_str());
        if (!clip->SoundEvents) {
            std::printf("  sounds null\n");
        } else {
            std::string sounds;
            for (const auto& s : *clip->SoundEvents)
                sounds += (sounds.empty() ? "" : " ") + std::to_string(s.TimeMilliseconds) + "|" + s.PackId + "|" + s.Resource + "|" +
                          s.Cue + "|" + (s.Loop ? "True" : "False") + "|" + (s.Stop ? "True" : "False") + "|" + s.BoneName;
            std::printf("  sounds %s\n", sounds.c_str());
        }
    }
    const auto [male, female] = AvatarAnimations::FindAdultWalkClips(game, registry.get());
    std::printf("walks %s %s\n", ClipName(male).c_str(), ClipName(female).c_str());
    SimulationWorld world;
    AvatarAnimations::Populate(world, library->Global().get(), game, (userData).string(), registry.get());
    // SIMS_ANIM_LAZY=1: the live client's tables (filled one object at a time) must answer every Find like the eager ones, and for
    // keys that are not there, before anything has loaded everything.
    if (std::getenv("SIMS_ANIM_LAZY")) {
        SimulationWorld lazy;
        AvatarAnimations::Populate(lazy, library->Global().get(), game, (userData).string(), registry);
        std::size_t checked = 0, wrong = 0;
        const auto compare = [&](const auto& eagerTable, const auto& lazyTable) {
            for (const auto& pair : eagerTable) {
                const auto* found = lazyTable.Find(pair.first);
                checked++;
                if (!found || Signature(**found) != Signature(*pair.second)) wrong++;
            }
        };
        compare(world.CustomWalkAvatarAnimationTable, lazy.CustomWalkAvatarAnimationTable);
        compare(world.ObjectAvatarAnimationTable, lazy.ObjectAvatarAnimationTable);
        const auto compareGlobal = [&](const auto& eagerTable, const auto& lazyTable) {
            if (eagerTable.Count() != lazyTable.Count()) wrong++;
            for (const auto& pair : eagerTable) {
                const auto* found = lazyTable.Find(pair.first);
                checked++;
                if (!found || Signature(**found) != Signature(*pair.second)) wrong++;
            }
        };
        compareGlobal(world.AvatarAnimationTable, lazy.AvatarAnimationTable);
        compareGlobal(world.StandardWalkFallbackAnimationTable, lazy.StandardWalkFallbackAnimationTable);
        compareGlobal(world.ReachAvatarAnimationTable, lazy.ReachAvatarAnimationTable);
        // keys that do not exist must stay absent, and Any must agree
        std::size_t phantom = 0;
        for (const auto& entry : registry->Entries()) {
            if (lazy.CustomWalkAvatarAnimationTable.Find({entry->Guid(), 987654})) phantom++;
            if (lazy.ObjectAvatarAnimationTable.Find({static_cast<int>(entry->Guid()), 129, 987654})) phantom++;
        }
        std::fprintf(stderr, "lazy check: %zu keys looked up, %zu wrong, %zu phantom, any %d vs %d\n", checked, wrong, phantom,
                     static_cast<int>(world.CustomWalkAvatarAnimationTable.Any()), static_cast<int>(lazy.CustomWalkAvatarAnimationTable.Any()));
    }
    std::printf("tables %d %d %d %d %d\n", static_cast<int>(world.AvatarAnimationTable.Count()),
                static_cast<int>(world.CustomWalkAvatarAnimationTable.Count()),
                static_cast<int>(world.StandardWalkFallbackAnimationTable.Count()),
                static_cast<int>(world.ObjectAvatarAnimationTable.Count()), static_cast<int>(world.ReachAvatarAnimationTable.Count()));
    PrintTable(world.AvatarAnimationTable,
               [](const AvatarAnimationKey& k) { return Pad(k.Source, 3) + (k.Child ? " True " : " False ") + Pad(k.Index, 6); },
               [](const AvatarAnimationKey& k, const AvatarAnimationClip& c) {
                   return "avatar " + std::to_string(k.Source) + " " + (k.Child ? "1" : "0") + " " + std::to_string(k.Index) + " " + c.Name;
               });
    PrintTable(world.CustomWalkAvatarAnimationTable,
               [](const CustomWalkAnimationKey& k) { return Pad(k.ObjectGuid, 10) + " " + Pad(k.Index, 6); },
               [](const CustomWalkAnimationKey& k, const AvatarAnimationClip& c) {
                   return "custom " + std::to_string(k.ObjectGuid) + " " + std::to_string(k.Index) + " " + c.Name;
               });
    PrintTable(world.StandardWalkFallbackAnimationTable,
               [](const StandardWalkAnimationKey& k) { return Pad(k.TableId, 5) + " " + Pad(k.Index, 6); },
               [](const StandardWalkAnimationKey& k, const AvatarAnimationClip& c) {
                   return "standard " + std::to_string(k.TableId) + " " + std::to_string(k.Index) + " " + c.Name;
               });
    PrintTable(world.ObjectAvatarAnimationTable,
               [](const ObjectAnimationKey& k) { return Pad(static_cast<std::uint32_t>(k.ObjectKey), 10) + " " + Pad(k.TableId, 5) + " " + Pad(k.Index, 6); },
               [](const ObjectAnimationKey& k, const AvatarAnimationClip& c) {
                   return "object " + std::to_string(k.ObjectKey) + " " + std::to_string(k.TableId) + " " + std::to_string(k.Index) + " " + c.Name;
               });
    PrintTable(world.ReachAvatarAnimationTable,
               [](const ReachAnimationKey& k) { return std::string(k.Child ? "True " : "False ") + Pad(k.Index, 6); },
               [](const ReachAnimationKey& k, const AvatarAnimationClip& c) {
                   return "reach " + std::string(k.Child ? "1" : "0") + " " + std::to_string(k.Index) + " " + c.Name;
               });
}
