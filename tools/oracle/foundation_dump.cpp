// The C++ half of FoundationDump.cs.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "SimsSimulation/SceneExporter.hpp"

using SimsEngine::World::LotFoundation;
using SimsSimulation::SceneExporter;

namespace {

std::uint64_t State = 0xD1B54A32D192ED03ULL;
std::uint32_t Next() {
    State ^= State << 13;
    State ^= State >> 7;
    State ^= State << 17;
    return static_cast<std::uint32_t>(State >> 16);
}
int I(int range) { return static_cast<int>(Next() % static_cast<std::uint32_t>(range)); }

std::uint32_t Bits(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

}  // namespace

void DumpFoundations() {
    for (int round = 0; round < 24; round++) {
        auto foundation = LotFoundation::Empty();
        const int edits = 10 + I(60);
        for (int k = 0; k < edits; k++) {
            const int x = 4 + I(14);
            const int y = 4 + I(14);
            switch (I(4)) {
                case 0: {
                    const int height = LotFoundation::HeightChoices[static_cast<std::size_t>(I(3))];
                    foundation.SetFoundation(x, y, true, height, static_cast<std::uint16_t>(10 + I(20)));
                    break;
                }
                case 1: {
                    const int half = 1 + I(4);
                    const int height = LotFoundation::HeightChoices[static_cast<std::size_t>(I(3))];
                    foundation.SetHalfFoundation(x, y, half, height, static_cast<std::uint16_t>(10 + I(20)));
                    break;
                }
                case 2: foundation.SetSteps(x, y, I(4)); break;
                default: foundation.SetFoundation(x, y, false); break;
            }
        }
        const int orientation = round % 4;
        const SimsSimulation::LotCamera camera(orientation, 24, 24);
        std::vector<SceneExporter::Mesh> meshes;
        SceneExporter::MeshVertexList vertices;
        const int salt = round;
        SceneExporter::FoundationTop top;
        top.Texture = 7;
        if (round % 2 == 0) top.Near = 8;
        top.Far = 9;
        SceneExporter::EmitFoundations(
            foundation, camera, 24, [](float x, float y) { return (x * 0.5f + y * 0.25f) * 0.1f; }, top,
            [](std::uint16_t pattern, bool down) -> std::optional<SceneExporter::FoundationSide> {
                if (pattern % 7 == 0) return std::nullopt;
                return SceneExporter::FoundationSide{pattern % 5 - 1 + (down ? 1 : 0), static_cast<float>(3 + pattern % 3)};
            },
            [](int x, int y) -> std::optional<int> {
                if ((x + y) % 3 == 0) return std::nullopt;
                return x * y;
            },
            [salt](int x, int y) -> std::optional<int> {
                if ((x + y + salt) % 4 == 0) return std::nullopt;
                return x + y;
            },
            [](int x, int y) { return (x + y) % 5 != 0; }, [salt](int x, int y, int d) { return (x * 7 + y * 3 + d + salt) % 4 == 0; },
            meshes, vertices);
        std::printf("round %d meshes %d vertices %d\n", round, static_cast<int>(meshes.size()), static_cast<int>(vertices.size()));
        for (const auto& mesh : meshes) std::printf("%s\n", mesh.ToJson().ToString().c_str());
        std::uint64_t hash = 14695981039346656037ULL;
        for (const auto& v : vertices)
            for (const float f : {std::get<0>(v).X, std::get<0>(v).Y, std::get<0>(v).Z, std::get<0>(v).U, std::get<0>(v).V, std::get<0>(v).Nx,
                                  std::get<0>(v).Ny, std::get<0>(v).Nz, static_cast<float>(std::get<1>(v)), static_cast<float>(std::get<2>(v))})
                hash = (hash ^ Bits(f)) * 1099511628211ULL;
        std::printf("hash %016llx\n", static_cast<unsigned long long>(hash));
        std::printf("lift %08x\n", Bits(SceneExporter::FoundationAreaLift(&foundation, 3, 3, 18 + round % 3, 18)));
        SimsEngine::World::RoofGrid grid(48);
        for (int k = 0; k < 120; k++) {
            const int row = I(48);
            const int column = I(48);
            grid.Seed(row, column, true, false);
        }
        const auto cell = SceneExporter::FoundationRoofCellLift(&foundation, grid);
        std::uint64_t cellHash = 14695981039346656037ULL;
        if (cell)
            for (const float f : *cell) cellHash = (cellHash ^ Bits(f)) * 1099511628211ULL;
        std::printf("cells %s %016llx\n", cell ? std::to_string(cell->size()).c_str() : "null", static_cast<unsigned long long>(cellHash));
    }
    for (const float shade : {0.5f, 1.0f, 1.25f}) {
        const auto soil = SceneExporter::StairwellSoil(shade);
        std::uint64_t hash = 14695981039346656037ULL;
        for (const auto b : soil) hash = (hash ^ b) * 1099511628211ULL;
        std::printf("soil %d %016llx\n", static_cast<int>(soil.size()), static_cast<unsigned long long>(hash));
    }
}
