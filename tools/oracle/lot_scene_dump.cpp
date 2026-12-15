// The C++ half of LotSceneDump.cs.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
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
namespace fs = std::filesystem;

void DumpLotScene(const std::string& game, const std::string& work) {
    auto library = Content::GlobalLibrary::Open(game);
    const auto userData = fs::path(game) / "UserData";
    auto registry = Content::ObjectRegistry::Scan(game, (userData / "Characters").string());
    const auto neighborhood = IffFile::Open((userData / "Neighborhood.iff").string());
    std::vector<std::string> houses;
    for (const auto& entry : fs::directory_iterator(userData / "Houses")) {
        const auto name = entry.path().filename().string();
        if (name.size() > 9 && name.rfind("House", 0) == 0 && name.substr(name.size() - 4) == ".iff") houses.push_back(entry.path().string());
    }
    std::ranges::sort(houses);
    std::vector<std::shared_ptr<IffFile>> alive;
    struct Case {
        const char* Label;
        int View;
        const char* Mode;
        int Camera;
        std::optional<std::pair<int, int>> Tile;
        bool Roofs, Thumb;
    };
    const std::vector<Case> cases = {
        {"down", 1, "down", 0, std::nullopt, false, false},      {"down-again", 1, "down", 0, std::nullopt, false, false},
        {"cutaway", 1, "cutaway", 1, std::make_pair(20, 20), true, false}, {"up", 2, "up", 2, std::nullopt, true, false},
        {"walls", 1, "walls", 3, std::nullopt, true, false},     {"thumb", 1, "down", 0, std::nullopt, true, true},
    };
    for (const auto& path : houses) {
        const auto name = fs::path(path).filename().string();
        std::string digits;
        for (const char c : name)
            if (c >= '0' && c <= '9') digits += c;
        const auto house = static_cast<std::int16_t>(std::stoi(digits));
        const auto lot = std::make_shared<IffFile>(IffFile::Open(path));
        alive.push_back(lot);
        std::unique_ptr<SimulationWorld> world;
        try {
            world = SavedLotObjectLoader::Load(*lot, registry, *library, 1, &neighborhood);
        } catch (const std::exception&) {
            std::printf("%s load-error\n", name.c_str());
            continue;
        }
        const std::string directory = (fs::path(work) / ("scene-" + std::to_string(house))).string();
        std::error_code ec;
        fs::remove_all(directory, ec);
        fs::create_directories(directory);
        SceneExporter::AnimationState state;
        std::int64_t revision = 1;
        for (const auto& c : cases) {
            std::string result;
            try {
                SceneExporter::BuildOptions options;
                options.LotThumbnail = c.Thumb;
                result = SceneExporter::Export(lot, *world, *registry, game, directory, house, revision, c.View, c.Mode, c.Camera, c.Tile, c.Roofs,
                                               c.Thumb ? nullptr : &state, nullptr, std::nullopt, 2, 0, options);
            } catch (const std::exception&) {
                std::printf("%s %s error Exception\n", name.c_str(), c.Label);
                revision++;
                continue;
            }
            std::printf("%s %s %s\n", name.c_str(), c.Label, fs::path(result).filename().string().c_str());
            {
                std::ifstream in(result, std::ios::binary);
                std::stringstream text;
                text << in.rdbuf();
                const std::string body = text.str();
                const char* full = std::getenv("SIMS_LOTSCENE_FULL");
                if (full != nullptr && std::to_string(house) == full) {
                    std::printf("%s\n", body.c_str());
                } else {
                    std::uint64_t h = 14695981039346656037ULL;
                    for (const char b : body) h = (h ^ static_cast<std::uint8_t>(b)) * 1099511628211ULL;
                    std::printf("%s %s json %zu:%016llx\n", name.c_str(), c.Label, body.size(), static_cast<unsigned long long>(h));
                }
            }
            std::vector<fs::path> files;
            for (const auto& f : fs::directory_iterator(directory)) files.push_back(f.path());
            std::ranges::sort(files, [](const fs::path& a, const fs::path& b) { return a.string() < b.string(); });
            for (const auto& f : files) {
                if (f.filename().string().rfind("scene-", 0) == 0) continue;
                std::ifstream in(f, std::ios::binary);
                std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                std::uint64_t h = 14695981039346656037ULL;
                for (const char b : bytes) h = (h ^ static_cast<std::uint8_t>(b)) * 1099511628211ULL;
                std::printf("%s %s file %s %zu:%016llx\n", name.c_str(), c.Label, f.filename().string().c_str(), bytes.size(),
                            static_cast<unsigned long long>(h));
            }
            revision++;
        }
        fs::remove_all(directory, ec);
    }
}
