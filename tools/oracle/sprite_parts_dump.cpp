// The C++ half of SpritePartsDump.cs.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <string>
#include <vector>

#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/WallpaperCatalog.hpp"
#include "SimsSimulation/SceneExporter.hpp"

using namespace SimsEngine::Formats;
using SimsSimulation::SceneExporter;

namespace {
std::uint64_t State = 0xA24BAED4963EE407ULL;
std::uint32_t Next() {
    State ^= State << 13;
    State ^= State >> 7;
    State ^= State << 17;
    return static_cast<std::uint32_t>(State >> 16);
}
int I(int range) { return static_cast<int>(Next() % static_cast<std::uint32_t>(range)); }
void Out(const std::string& text) { std::puts(text.c_str()); }
std::string Digest(const std::vector<std::uint8_t>* bytes) {
    if (bytes == nullptr) return "null";
    std::uint64_t hash = 14695981039346656037ULL;
    for (auto b : *bytes) hash = (hash ^ b) * 1099511628211ULL;
    char buffer[24];
    std::snprintf(buffer, sizeof buffer, "%016llx", static_cast<unsigned long long>(hash));
    return std::to_string(bytes->size()) + ":" + buffer;
}
bool EndsWithIff(const std::string& name) {
    return name.size() >= 4 && Base::EqualsOrdinalIgnoreCase(name.substr(name.size() - 4), ".iff");
}
}  // namespace

void DumpSpriteParts(const std::string& game) {
    std::vector<std::string> fars;
    for (const auto& item : std::filesystem::recursive_directory_iterator(game)) {
        if (!item.is_regular_file()) continue;
        const auto relative = std::filesystem::relative(item.path(), game).generic_string();
        if (relative.size() > 4 && relative.substr(relative.size() - 4) == ".far") fars.push_back(relative);
    }
    std::ranges::sort(fars);
    // The caches key on the file address and the C# keeps its keys alive, so every file stays alive here too.
    std::deque<IffFile> alive;
    int seen = 0;
    bool finished = false;
    for (const auto& relative : fars) {
        if (finished) break;
        std::shared_ptr<FarArchive> archive;
        try {
            archive = FarArchive::Open(game + "/" + relative);
        } catch (const std::exception&) {
            continue;
        }
        for (const auto& entry : archive->Entries()) {
            if (!EndsWithIff(std::string(entry.Name))) continue;
            try {
                alive.push_back(archive->ReadIff(entry, relative));
            } catch (const std::exception&) {
                continue;
            }
            const IffFile* iff = &alive.back();
            auto groups = iff->OfType(ResourceType::Dgrp);
            if (groups.size() > 3) groups.resize(3);
            if (groups.empty()) continue;
            if (seen++ >= 160) {
                finished = true;
                break;
            }
            Out("IFF " + relative + ":" + std::string(entry.Name));
            for (const IffChunk* chunk : groups) {
                std::optional<DrawGroup> group;
                try {
                    group.emplace(DrawGroup::Read(*iff, *chunk));
                } catch (const std::exception&) {
                    Out("group-error");
                    continue;
                }
                const auto& images = group->Images();
                for (std::size_t ii = 0; ii < images.size() && ii < 2; ii++)
                    for (std::size_t pi = 0; pi < images[ii].Sprites.size() && pi < 3; pi++) {
                        const auto& part = images[ii].Sprites[pi];
                        Base::HashSet<std::string> missing;
                        const auto id = static_cast<std::int16_t>(I(100));
                        const auto result = SceneExporter::ReadDgrpPart(*iff, part, id, &missing);
                        std::vector<std::string> names;
                        for (const auto& m : missing) names.push_back(m);
                        std::ranges::sort(names);
                        std::string joined;
                        for (std::size_t k = 0; k < names.size(); k++) joined += (k ? "," : "") + names[k];
                        Out("part " + std::to_string(part.SpriteId) + " " + std::to_string(part.Frame) + " " + std::to_string(part.Flags) +
                            " " + std::to_string(result.Width) + " " + std::to_string(result.Height) + " " +
                            std::to_string(result.PaletteId) + " " + (result.Frame ? "d" : "-") + (result.Legacy ? "l" : "-") + " [" +
                            joined + "]");
                        if (result.Width <= 0 || result.Height <= 0) continue;
                        const auto rgba = SceneExporter::GetPartRgbaBytes(*iff, part, result.Frame, result.Legacy, result.Width,
                                                                          result.Height, result.PaletteId);
                        Out(" rgba " + Digest(rgba.get()));
                        if (result.Frame) Out(" depth " + Digest(SceneExporter::GetPartDepthBytes(*iff, part, *result.Frame).get()));
                    }
            }
        }
    }
    for (int round = 0; round < 60; round++) {
        const int w = 3 + I(40), h = 3 + I(40);
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w) * h * 4);
        for (int i = 0; i < w * h; i++) {
            const bool solid = I(10) < 7;
            pixels[i * 4] = static_cast<std::uint8_t>(I(256));
            pixels[i * 4 + 1] = static_cast<std::uint8_t>(I(256));
            pixels[i * 4 + 2] = static_cast<std::uint8_t>(I(256));
            pixels[i * 4 + 3] = static_cast<std::uint8_t>(solid ? 1 + I(255) : 0);
        }
        SceneExporter::SoftenBakedRim(pixels, w, h);
        Out("soften " + std::to_string(w) + " " + std::to_string(h) + " " + Digest(&pixels));
    }
    for (int round = 0; round < 40; round++) {
        const int w = 2 + I(70), h = 2 + I(90);
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w) * h * 4);
        for (int i = 0; i < w * h; i++) {
            const bool solid = I(10) < 8;
            pixels[i * 4] = static_cast<std::uint8_t>(I(256));
            pixels[i * 4 + 1] = static_cast<std::uint8_t>(I(256));
            pixels[i * 4 + 2] = static_cast<std::uint8_t>(I(256));
            pixels[i * 4 + 3] = static_cast<std::uint8_t>(solid ? I(256) : 0);
        }
        const bool left = I(2) == 0;
        const bool right = I(2) == 0;
        const auto wall = SceneExporter::ApplyWallSpriteAo(pixels, w, h, left, right);
        const auto prop = SceneExporter::ApplyPropRootAo(pixels, w, h);
        Out("ao " + std::to_string(w) + " " + std::to_string(h) + " " + Digest(&wall) + " " + Digest(&prop));
    }
    const auto walls = SimsEngine::World::FloorCatalog::TryOpenCoreIff(game, "walls.iff");
    Base::Dictionary<int, SimsEngine::World::DynamicMaterialEntry> dynamicWalls;
    for (const auto& entry : SimsEngine::World::WallpaperCatalog::DynamicEntries(game)) dynamicWalls.TryAdd(entry.PatternId, entry);
    std::vector<int> dynamicPatterns;
    for (const auto& pair : dynamicWalls) dynamicPatterns.push_back(pair.first);
    std::ranges::sort(dynamicPatterns);
    if (dynamicPatterns.size() > 30) dynamicPatterns.resize(30);
    Out(std::string("walls ") + (walls ? "open" : "none") + " dynamic " + std::to_string(dynamicWalls.Count()));
    {
        std::vector<SceneExporter::Texture> wallTextures;
        SceneExporter::FileMap wallFiles;
        SceneExporter::WallTextures wallCache;
        Base::HashSet<std::string> wallMissing;
        const Base::Dictionary<std::uint16_t, std::string> noMap;
        for (int round = 0; round < 400; round++) {
            int patternValue;
            if (I(4) == 0 && !dynamicPatterns.empty())
                patternValue = dynamicPatterns[static_cast<std::size_t>(I(static_cast<int>(dynamicPatterns.size())))];
            else
                patternValue = I(40);
            const auto pattern = static_cast<std::uint16_t>(patternValue);
            const auto style = SceneExporter::WallStyleArt::Base(static_cast<std::uint16_t>(1 + I(21)));
            const int frame = I(5);
            const int zoom = I(3);
            const bool down = I(2) == 0;
            const bool seal = I(2) == 0;
            const int id = SceneExporter::ResolveWallTexture(walls.get(), game, noMap, dynamicWalls, pattern, style, frame, down, zoom,
                                                             wallTextures, wallFiles, wallCache, &wallMissing, seal);
            Out("wall " + std::to_string(pattern) + " " + std::to_string(style.BaseStyle) + " " + std::to_string(frame) + " " +
                (down ? "True" : "False") + " " + std::to_string(zoom) + " " + (seal ? "True" : "False") + " -> " + std::to_string(id) +
                " " + std::to_string(wallTextures.size()));
        }
        std::vector<std::string> missingSorted;
        for (const auto& m : wallMissing) missingSorted.push_back(m);
        std::ranges::sort(missingSorted);
        for (const auto& m : missingSorted) Out("missing " + m);
        std::vector<std::pair<std::string, SceneExporter::ByteArray>> sortedWall;
        for (const auto& [name, bytes] : wallFiles) sortedWall.emplace_back(name, bytes);
        std::ranges::sort(sortedWall, {}, &std::pair<std::string, SceneExporter::ByteArray>::first);
        for (const auto& [name, bytes] : sortedWall) Out("wallfile " + name + " " + Digest(bytes.get()));
    }
    std::vector<SceneExporter::Texture> textures;
    SceneExporter::FileMap files;
    SceneExporter::WallDepthTextures cache;
    for (int round = 0; round < 80; round++) {
        const int cfg = I(21);
        const int w = 2 + I(70);
        const int h = 2 + I(70);
        const int id = SceneExporter::ResolveArchitectureDepthTexture(cfg, w, h, textures, files, cache);
        Out("arch " + std::to_string(cfg) + " " + std::to_string(w) + " " + std::to_string(h) + " " + std::to_string(id) + " " +
            std::to_string(textures.size()));
    }
    std::vector<std::pair<std::string, SceneExporter::ByteArray>> sorted;
    for (const auto& [name, bytes] : files) sorted.emplace_back(name, bytes);
    std::ranges::sort(sorted, {}, &std::pair<std::string, SceneExporter::ByteArray>::first);
    for (const auto& [name, bytes] : sorted) Out("file " + name + " " + Digest(bytes.get()));
}
