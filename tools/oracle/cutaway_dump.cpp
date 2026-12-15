// The C++ half of CutawayDump.cs.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "Base/Text.hpp"
#include "SimsEngine/Formats/LotArray.hpp"
#include "SimsEngine/World/RoomMap.hpp"
#include "SimsSimulation/SceneExporter.hpp"

using namespace SimsEngine::Formats;
using SimsEngine::World::RoomMap;
using SimsSimulation::LotCamera;
using SimsSimulation::SceneExporter;

namespace {

std::uint64_t State = 0x9E3779B97F4A7C15ULL;
std::uint32_t Next() {
    State ^= State << 13;
    State ^= State >> 7;
    State ^= State << 17;
    return static_cast<std::uint32_t>(State >> 16);
}
int I(int range) { return static_cast<int>(Next() % static_cast<std::uint32_t>(range)); }

struct Hash {
    std::uint64_t Value = 14695981039346656037ULL;
    void Byte(std::uint8_t b) { Value = (Value ^ b) * 1099511628211ULL; }
    template <class T>
    void Raw(T value) {
        std::uint8_t bytes[sizeof(T)];
        std::memcpy(bytes, &value, sizeof(T));
        for (auto b : bytes) Byte(b);
    }
};

std::uint32_t Bits(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

void Out(const std::string& text) { std::puts(text.c_str()); }

}  // namespace

void DumpCutaway(const std::string& game) {
    std::vector<std::string> houses;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(game)) {
        const auto name = entry.path().filename().string();
        if (entry.is_regular_file() && name.size() >= 9 && Base::EqualsOrdinalIgnoreCase(name.substr(0, 5), "House") &&
            Base::EqualsOrdinalIgnoreCase(name.substr(name.size() - 4), ".iff"))
            houses.push_back(entry.path().string());
    }
    std::ranges::sort(houses);
    for (const auto& path : houses) {
        Out("HOUSE " + path.substr(game.size()));
        std::optional<IffFile> opened;
        try {
            opened.emplace(IffFile::Open(path));
        } catch (const std::exception&) {
            Out("open-error");
            continue;
        }
        const IffFile& lot = *opened;
        State = 0x9E3779B97F4A7C15ULL;
        const auto heights = SceneExporter::ReadHeights(lot);
        {
            Hash h;
            for (float f : heights) h.Raw(f);
            Out("heights " + std::to_string(h.Value));
        }
        {
            Hash h;
            for (auto b : SceneExporter::ReadGrass(lot)) h.Byte(b);
            Out("grass " + std::to_string(h.Value));
        }
        {
            Hash h;
            for (auto v : SceneExporter::TerrainHeights(lot, 64)) h.Raw(v);
            Out("terrain " + std::to_string(h.Value));
        }
        for (int level = 1; level <= 3; level++) {
            Hash h;
            for (auto v : SceneExporter::ReadFloors(lot, level)) h.Raw(v);
            Out("floors" + std::to_string(level) + " " + std::to_string(h.Value));
            const auto walls = SceneExporter::ReadWalls(lot, level);
            if (!walls) {
                Out("walls" + std::to_string(level) + " null");
            } else {
                Hash w;
                for (auto b : walls->Data()) w.Byte(b);
                Out("walls" + std::to_string(level) + " " + std::to_string(walls->Rows()) + " " +
                    std::to_string(walls->Width()) + " " + std::to_string(walls->ElementSize()) + " " + std::to_string(w.Value));
            }
        }
        for (int level = 1; level <= 2; level++) {
            if (level > 1 && !RoomMap::HasLevel(lot, level)) continue;
            std::optional<RoomMap> rooms;
            try {
                rooms.emplace(RoomMap::Build(lot, level, 64, 64, level == 1 || level % 2 == 0));
            } catch (const std::exception&) {
                Out("rooms-error");
                continue;
            }
            const auto walls = SceneExporter::ReadWalls(lot, level);
            std::vector<std::uint16_t> roomIds;
            for (auto r : rooms->RoomIds)
                if (r != RoomMap::NoRoom && std::ranges::find(roomIds, r) == roomIds.end()) roomIds.push_back(r);
            for (int round = 0; round < 40; round++) {
                const int orientation = round % 4;
                const LotCamera camera(orientation, 64, 64);
                std::optional<std::pair<int, int>> tile;
                if (I(5) != 0) {
                    const int a = I(70) - 3;
                    const int b = I(70) - 3;
                    tile = {a, b};
                }
                std::optional<std::pair<int, int>> sim;
                if (I(3) != 0) {
                    const int a = I(64);
                    const int b = I(64);
                    sim = {a, b};
                }
                std::vector<std::uint16_t> picked;
                for (int k = I(3); k > 0 && !roomIds.empty(); k--) picked.push_back(roomIds[static_cast<std::size_t>(I(static_cast<int>(roomIds.size())))]);
                const int zoom = 1 + I(3);
                const bool raise = I(2) == 0;
                const float baseHeight = static_cast<float>(I(3)) * 4.0f;
                const auto mask = SceneExporter::ComputeCutawayMask(&*rooms, camera, 64, "cutaway", tile, &picked, sim, zoom, heights,
                                                                    baseHeight, raise, walls ? &*walls : nullptr, nullptr);
                int count = -1;
                Hash h;
                if (mask) {
                    count = static_cast<int>(std::ranges::count(*mask, 1));
                    for (auto m : *mask) h.Byte(m ? 1 : 0);
                } else {
                    h.Value = 0;
                }
                Out("mask L" + std::to_string(level) + " r" + std::to_string(round) + " " + std::to_string(count) + " " +
                    std::to_string(mask ? h.Value : 0));
                const int px = I(64);
                const int py = I(64);
                Out("probe " + std::to_string(SceneExporter::CutawayProbeRoom(*rooms, camera, 64, px, py, zoom)));
                const int ex = px + I(3) - 1;
                const int ey = py + I(3) - 1;
                const auto edge = SceneExporter::EdgeOwner(px, py, ex, ey);
                Out("edge " + std::to_string(edge.X) + " " + std::to_string(edge.Y) + " " + std::to_string(edge.Side));
            }
            const auto off = SceneExporter::ComputeCutawayMask(&*rooms, LotCamera(0, 64, 64), 64, "down", std::nullopt, nullptr,
                                                               std::nullopt, 2, heights, 0.0f);
            Out(std::string("off ") + (off ? "mask" : "null"));
        }
    }
    for (int house = 0; house < 110; house++)
        Out("terrainType " + std::to_string(house) + " " + std::to_string(SceneExporter::TerrainType(static_cast<std::int16_t>(house))));
    for (int x = -2; x < 68; x += 3)
        for (int y = -2; y < 68; y += 5) {
            std::vector<float> hs(64 * 64);
            for (std::size_t i = 0; i < hs.size(); i++) hs[i] = static_cast<float>((i * 37) % 91) * 0.5f;
            char buffer[16];
            std::snprintf(buffer, sizeof buffer, "%08x", Bits(SceneExporter::ElevationAt(hs, 3.0f, static_cast<float>(x) * 0.37f, static_cast<float>(y) * 0.61f)));
            Out("elev " + std::to_string(x) + " " + std::to_string(y) + " " + buffer);
        }
}
