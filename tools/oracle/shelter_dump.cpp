// The C++ half of ShelterDump.cs.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/SavedLotObjectLoader.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsSimulation/SceneExporter.hpp"

using namespace SimsEngine;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsSimulation::SceneExporter;

namespace {
std::uint64_t Fnv(std::uint64_t h, std::uint64_t v) { return (h ^ v) * 1099511628211ULL; }
std::string Hex(std::uint64_t v) {
    char buffer[24];
    std::snprintf(buffer, sizeof buffer, "%016llx", static_cast<unsigned long long>(v));
    return buffer;
}
std::string MapText(const Base::Dictionary<std::uint16_t, std::string>& map, bool sorted) {
    std::vector<std::pair<std::uint16_t, std::string>> items;
    for (const auto& [k, v] : map) items.emplace_back(k, v);
    if (sorted) std::ranges::sort(items, {}, &std::pair<std::uint16_t, std::string>::first);
    std::string text;
    for (const auto& [k, v] : items) text += (text.empty() ? "" : ",") + std::to_string(k) + "=" + v;
    return text;
}
}  // namespace

void DumpShelter(const std::string& game) {
    auto library = Content::GlobalLibrary::Open(game);
    const auto userData = std::filesystem::path(game) / "UserData";
    auto registry = Content::ObjectRegistry::Scan(game, (userData / "Characters").string());
    const auto neighborhood = IffFile::Open((userData / "Neighborhood.iff").string());
    std::vector<std::string> houses;
    for (const auto& entry : std::filesystem::directory_iterator(userData / "Houses")) {
        const auto name = entry.path().filename().string();
        if (name.size() > 9 && name.rfind("House", 0) == 0 && name.substr(name.size() - 4) == ".iff") houses.push_back(entry.path().string());
    }
    std::ranges::sort(houses);
    std::vector<std::shared_ptr<IffFile>> alive;  // the exporter caches key on file addresses, so files must outlive the run
    for (const auto& path : houses) {
        const auto name = std::filesystem::path(path).filename().string();
        const auto lot = std::make_shared<IffFile>(IffFile::Open(path));
        alive.push_back(lot);
        std::unique_ptr<SimulationWorld> world;
        try {
            world = SavedLotObjectLoader::Load(*lot, registry, *library, 1, &neighborhood);
        } catch (const std::exception&) {
            std::printf("%s load-error\n", name.c_str());
            continue;
        }
        std::printf("%s hash %s fp %s\n", name.c_str(), Hex(SceneExporter::HashLotArchitecture(*lot)).c_str(),
                    Hex(SceneExporter::ArchitectureFingerprint(*lot, *world)).c_str());
        const int stories = SceneExporter::Stories(*lot, world.get());
        std::uint64_t digest = 14695981039346656037ULL;
        int count = 0;
        for (int level = 0; level <= stories + 1; level++)
            for (int y = 0; y < 64 * 16; y += 5)
                for (int x = 0; x < 64 * 16; x += 7) {
                    const bool sheltered = SceneExporter::IsShelteredAt(lot.get(), *world, 64, ObjectPosition{x, y, level});
                    digest = Fnv(digest, sheltered ? 1 : 0);
                    if (sheltered) count++;
                }
        std::printf("%s stories %d sheltered %d %s\n", name.c_str(), stories, count, Hex(digest).c_str());
        const auto cache = SceneExporter::GetShelterCache(*lot, *world);
        std::uint64_t foot = 14695981039346656037ULL;
        int footCount = 0;
        for (int level = 0; level <= stories + 1; level++)
            for (int y = 0; y < 64 * 4; y++)
                for (int x = 0; x < 64 * 4; x++) {
                    const bool hit = SceneExporter::IsRoofFootprintAt(*cache, level, static_cast<float>(x) / 4.f + 0.125f,
                                                                      static_cast<float>(y) / 4.f + 0.125f);
                    foot = Fnv(foot, hit ? 1 : 0);
                    if (hit) footCount++;
                }
        std::printf("%s footprint %d %s\n", name.c_str(), footCount, Hex(foot).c_str());
        for (const char* type : {"FLRm", "WALm"}) {
            const auto chunkType = ResourceType::Parse(type);
            const auto map = SceneExporter::ReadLotMaterialMap(*lot, chunkType);
            std::printf("%s %s %zu %s\n", name.c_str(), type, map.Count(), MapText(map, false).c_str());
            const auto rewritten =
                SceneExporter::WriteLotMaterialMap(*lot, chunkType, std::string(type) == "FLRm" ? "mRLF" : "mLAW", map);
            const auto* chunk = rewritten.Find(chunkType, 1);
            std::uint64_t d = 14695981039346656037ULL;
            int length = -1;
            if (chunk != nullptr) {
                const auto bytes = chunk->Data().Span();
                length = static_cast<int>(bytes.size());
                for (const auto b : bytes) d = Fnv(d, b);
            }
            std::printf("%s %s rewritten %d %s\n", name.c_str(), type, length, Hex(d).c_str());
            const auto back = SceneExporter::ReadLotMaterialMap(rewritten, chunkType);
            std::printf("%s %s roundtrip %zu %s\n", name.c_str(), type, back.Count(), MapText(back, true).c_str());
        }
    }
    std::vector<SceneExporter::Vertex> vertices(5);
    for (int i = 0; i < 5; i++) {
        const float fi = static_cast<float>(i);
        vertices[static_cast<std::size_t>(i)] = {fi * 1.5f, fi * -2.25f, fi / 3.f, fi * 0.1f, 1 - fi * 0.1f, 0, 1, 0};
    }
    const auto packed = SceneExporter::PackVertices(vertices, 0.375f, -4.5f);
    std::uint64_t ph = 14695981039346656037ULL;
    for (const auto b : packed) ph = Fnv(ph, b);
    std::printf("pack %zu %s\n", packed.size(), Hex(ph).c_str());
}
