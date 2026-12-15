// The C++ half of VoxelDump.cs.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <string>
#include <vector>

#include "SimsEngine/Formats/FarArchive.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"
#include "SimsSimulation/SceneExporter.hpp"

using namespace SimsEngine::Formats;
using SimsSimulation::SceneExporter;

namespace {
std::uint64_t State = 0x3C6EF372FE94F82BULL;
std::uint32_t Next() {
    State ^= State << 13;
    State ^= State >> 7;
    State ^= State << 17;
    return static_cast<std::uint32_t>(State >> 16);
}
int I(int range) { return static_cast<int>(Next() % static_cast<std::uint32_t>(range)); }
}  // namespace

void DumpVoxel(const std::string& game) {
    std::vector<std::string> fars;
    for (const auto& item : std::filesystem::recursive_directory_iterator(game)) {
        if (!item.is_regular_file()) continue;
        const auto relative = std::filesystem::relative(item.path(), game).generic_string();
        if (relative.size() > 4 && relative.substr(relative.size() - 4) == ".far") fars.push_back(relative);
    }
    std::ranges::sort(fars);
    struct Object {
        const IffFile* File;
        const Objd* Definition;
        std::uint16_t Group;
    };
    std::deque<IffFile> files;  // the stamps point into these, so they stay alive
    std::deque<Objd> definitions;
    std::vector<Object> objects;
    for (const auto& relative : fars) {
        if (objects.size() >= 400) break;
        std::shared_ptr<FarArchive> archive;
        try {
            archive = FarArchive::Open(game + "/" + relative);
        } catch (const std::exception&) {
            continue;
        }
        for (const auto& entry : archive->Entries()) {
            if (entry.Name.size() < 4 || !Base::EqualsOrdinalIgnoreCase(entry.Name.substr(entry.Name.size() - 4), ".iff")) continue;
            try {
                files.push_back(archive->ReadIff(entry, relative));
            } catch (const std::exception&) {
                continue;
            }
            const IffFile& iff = files.back();
            auto chunks = iff.OfType(ResourceType::Objd);
            if (chunks.size() > 2) chunks.resize(2);
            for (const IffChunk* chunk : chunks) {
                try {
                    definitions.push_back(Objd::Read(iff, *chunk));
                    const auto group = static_cast<std::uint16_t>(definitions.back()[ObjdField::BaseGraphic]);
                    if (iff.Find(ResourceType::Dgrp, group) == nullptr) {
                        definitions.pop_back();
                        continue;
                    }
                    objects.push_back({&iff, &definitions.back(), group});
                } catch (const std::exception&) {
                }
            }
        }
    }
    std::printf("objects %zu\n", objects.size());
    for (int round = 0; round < 6; round++) {
        const int lotSize = 12 + round * 3;
        std::vector<SceneExporter::VoxelStamp> stamps;
        const int count = 20 + I(60);
        for (int k = 0; k < count; k++) {
            const auto& object = objects[static_cast<std::size_t>(I(static_cast<int>(objects.size())))];
            SceneExporter::VoxelStamp stamp;
            if (I(3) == 0) {
                const std::int16_t a = static_cast<std::int16_t>(I(2));
                const std::int16_t b = static_cast<std::int16_t>(I(2));
                stamp.DynamicSpriteFlags = std::vector<std::int16_t>{a, b, 1, 0};
            }
            const float scales[4] = {1.0f, 0.9f, 0.65f, 0.0f};
            stamp.GroundAoScale = scales[I(4)];
            const int xi = I(lotSize - 4);
            const int xf = I(16);
            const int yi = I(lotSize - 4);
            const int yf = I(16);
            stamp.OriginX = 2.0f + static_cast<float>(xi) + static_cast<float>(xf) / 16.0f;
            stamp.OriginY = 2.0f + static_cast<float>(yi) + static_cast<float>(yf) / 16.0f;
            const int zi = I(3);
            const int zf = I(4);
            stamp.OriginZ = static_cast<float>(zi) * 2.95f + static_cast<float>(zf) * 0.25f;
            stamp.Direction = I(4) * 2;
            stamp.Level = 1 + I(round + 1);
            stamp.IsFoliage = I(4) == 0;
            stamp.File = object.File;
            stamp.GroupId = object.Group;
            stamp.Definition = object.Definition;
            stamps.push_back(std::move(stamp));
        }
        std::function<float(float, float)> elevation, lift;
        if (round % 2 != 0) elevation = [](float x, float y) { return (x * 0.5f + y * 0.25f) * 0.8f; };
        if (round % 3 != 0) lift = [](float x, float y) { return x > 6 && y > 4 ? 8.0f : 0.0f; };
        const auto map = SceneExporter::BuildOrthoDepthMap(lotSize, round % 4, stamps, elevation, lift);
        std::uint64_t hash = 14695981039346656037ULL;
        for (auto b : map.Pixels) hash = (hash ^ b) * 1099511628211ULL;
        std::printf("round %d %d %d %d %d %zu:%016llx\n", round, lotSize, map.Width, map.Height, map.SamplesPerTile, map.Pixels.size(),
                    static_cast<unsigned long long>(hash));
    }
}
