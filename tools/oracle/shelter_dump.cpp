// The C++ half of ShelterDump.cs.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/SavedLotObjectLoader.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "Base/Text.hpp"
#include "SimsSimulation/LotCamera.hpp"
#include "SimsSimulation/SceneExporter.hpp"

using namespace SimsEngine;
using namespace SimsEngine::Formats;
using namespace SimsEngine::Simulation;
using SimsSimulation::SceneExporter;

namespace {
std::string BitsOf(float v) {
    std::uint32_t b;
    std::memcpy(&b, &v, 4);
    char t[16];
    std::snprintf(t, sizeof t, "%08x", b);
    return t;
}
template <class V>
std::string DigestOf(const V* bytes) {
    if (bytes == nullptr) return "null";
    std::uint64_t h = 14695981039346656037ULL;
    for (const auto b : *bytes) h = (h ^ b) * 1099511628211ULL;
    char t[40];
    std::snprintf(t, sizeof t, "%zu:%016llx", bytes->size(), static_cast<unsigned long long>(h));
    return t;
}
struct RecordingModifier : SimsNative::Plugins::IPluginObjectSpriteModifier {
    std::string name;
    int SpriteVariant() override { return 3; }
    bool SelectsObject(const SimsNative::Plugins::PluginObjectSpriteMember& c) override { return c.Guid % 2 == 0; }
    std::optional<std::vector<std::optional<SimsNative::Plugins::PluginObjectSpriteOverride>>> TransformObjectGroup(
        int cameraOrientation, const std::vector<SimsNative::Plugins::PluginObjectSpriteMember>& members,
        const std::vector<SimsNative::Plugins::PluginObjectSpritePart>& parts) override {
        std::printf("%s group cam %d members %zu parts %zu\n", name.c_str(), cameraOrientation, members.size(), parts.size());
        for (const auto& m : members)
            std::printf("%s  member %d %d %u %s %s %s %s %s %s %s %d %d\n", name.c_str(), m.ObjectId, m.LeadObjectId, m.Guid,
                        m.Name.c_str(), m.IsBuildFoliage ? "True" : "False", m.Outside ? "True" : "False",
                        m.Sheltered ? "True" : "False", BitsOf(m.Origin.X).c_str(), BitsOf(m.Origin.Y).c_str(),
                        BitsOf(m.Origin.Z).c_str(), m.Direction, m.Graphic);
        std::vector<std::optional<SimsNative::Plugins::PluginObjectSpriteOverride>> result;
        for (std::size_t i = 0; i < parts.size(); i++) {
            const auto& p = parts[i];
            std::printf("%s  part %d %d %d %d %d %d %s %s %s %s %s %d %d %d %d %s %s\n", name.c_str(), p.MemberIndex, p.SpriteIndex,
                        p.NearX, p.NearY, p.NearW, p.NearH, p.Flip ? "True" : "False", BitsOf(p.DepthNear).c_str(),
                        BitsOf(p.DepthFar).c_str(), DigestOf(&p.NearRgba).c_str(),
                        DigestOf(p.NearDepth ? &*p.NearDepth : nullptr).c_str(), p.MedW, p.MedH, p.FarW, p.FarH,
                        p.HasNear ? "True" : "False", p.HasFar ? "True" : "False");
            if (i % 2 == 0) {
                SimsNative::Plugins::PluginObjectSpriteOverride o;
                o.MediumRgba = {static_cast<std::uint8_t>(i), 1, 2, 3};
                result.push_back(std::move(o));
            } else {
                result.push_back(std::nullopt);
            }
        }
        return result;
    }
};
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
        for (int orientation = 0; orientation < 4; orientation++) {
            RecordingModifier modifier;
            modifier.name = name + " mod" + std::to_string(orientation);
            const SimsSimulation::LotCamera camera(orientation, 64, 64);
            const auto overrides = SceneExporter::BuildPluginSpriteOverrides(
                *lot, *world, *registry, camera, 64, &modifier,
                [](XObject& obj) {
                    return Base::Vector3{static_cast<float>(obj.Position.X) / 16.f, static_cast<float>(obj.Position.Y) / 16.f,
                                         static_cast<float>(obj.Position.Height) * 0.25f};
                },
                [](const XObject*) { return false; });
            std::string line = name + " overrides " + std::to_string(orientation) + " ";
            if (!overrides) line += "null";
            else {
                bool first = true;
                for (const auto& [key, value] : *overrides) {
                    line += (first ? "" : ",") + std::to_string(std::get<0>(key)) + "/" + std::to_string(std::get<1>(key)) + "=" +
                            std::to_string(value.MediumRgba[0]);
                    first = false;
                }
            }
            std::printf("%s\n", line.c_str());
        }
        {
            const int houseNumber = std::atoi(name.c_str() + 5);
            const auto shadowParts = SceneExporter::GetShadowParts(*registry);
            for (const int terrain : {SceneExporter::TerrainType(static_cast<std::int16_t>(houseNumber)), 3, 1, 5})
                for (const bool withModifier : {false, true}) {
                    std::vector<SceneExporter::Texture> textures;
                    SceneExporter::FileMap files;
                    SceneExporter::SpriteTextureMap spriteTextures, depthTextures;
                    RecordingModifier modifier;
                    modifier.name = name + " scenery" + std::to_string(terrain);
                    const SimsSimulation::LotCamera camera(houseNumber % 4, 64, 64);
                    const auto result = SceneExporter::BuildSceneryPrototypes(
                        *world, *registry, camera, static_cast<std::int16_t>(houseNumber), terrain, 200, *shadowParts,
                        withModifier ? &modifier : nullptr, withModifier ? 3 : 0, textures, files, spriteTextures, depthTextures,
                        [](std::optional<int> id, int brightness, int light, int zoom, float x, float y, float) {
                            std::optional<SceneExporter::ZoomImage> zoomImage;
                            if (id && *id % 2 == 0) {
                                SceneExporter::ZoomImage z;
                                z.Texture = *id * 7 + zoom;
                                z.X = x * 3 + static_cast<float>(brightness);
                                z.Y = y * 5 + static_cast<float>(light);
                                z.Width = 5;
                                z.Height = 6;
                                zoomImage = z;
                            }
                            return zoomImage;
                        });
                    std::printf("%s scenery terrain %d mod %s groups %s textures %zu\n", name.c_str(), terrain,
                                withModifier ? "True" : "False",
                                result.Prototypes ? std::to_string(result.Prototypes->size()).c_str() : "null", textures.size());
                    if (result.Prototypes)
                        for (std::size_t g = 0; g < result.Prototypes->size(); g++) {
                            std::printf("%s  type %s\n", name.c_str(), (*result.Types)[g].ToJson().ToString().c_str());
                            for (const auto& sprite : (*result.Prototypes)[g])
                                std::printf("%s   %s\n", name.c_str(), sprite.ToJson().ToString().c_str());
                        }
                    for (const auto& t : textures)
                        std::printf("%s  tex %s %d %d %s\n", name.c_str(), t.File.c_str(), t.Width, t.Height, t.Encoding.c_str());
                    std::vector<std::pair<std::string, SceneExporter::ByteArray>> sortedFiles;
                    for (const auto& [key, bytes] : files) sortedFiles.emplace_back(key, bytes);
                    std::ranges::sort(sortedFiles, [](const auto& a, const auto& b) { return Base::CompareOrdinal(a.first, b.first) < 0; });
                    for (const auto& [key, bytes] : sortedFiles)
                        std::printf("%s  file %s %s\n", name.c_str(), key.c_str(), DigestOf(bytes.get()).c_str());
                }
        }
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
