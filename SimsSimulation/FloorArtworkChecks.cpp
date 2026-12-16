#include "SimsSimulation/FloorArtworkChecks.hpp"

#include <map>
#include <set>
#include <tuple>

#include "Base/Exceptions.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Formats/Palette.hpp"
#include "SimsEngine/Formats/Sprite.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/SceneExporter.hpp"

using Base::Json;
using SimsEngine::Formats::DepthSprite;
using SimsEngine::Formats::Palette;
using SimsEngine::Formats::ResourceType;
using SimsEngine::World::FloorCatalog;

namespace SimsSimulation {

namespace {

int Int(const Json& element) {
    const auto value = element.TryInt32();
    if (!value) throw Base::InvalidOperationException("The requested operation requires a number");
    return *value;
}

}  // namespace

Json FloorArtworkChecks::Run(const std::string& gameRoot, const std::optional<std::string>& scenePath) {
    const auto floors = FloorCatalog::TryOpenCoreIff(gameRoot, "floors.iff");
    if (!floors) throw Base::FileNotFoundException("floors.iff was not found");
    // floors.iff medium-zoom SPR2 IDs are pattern ID + 256.
    const auto* spriteChunk = floors->Find(ResourceType::Spr2, 268);
    if (spriteChunk == nullptr) throw Base::InvalidDataException("Base-game floor pattern 12 has no SPR2 268");
    const auto sprite = DepthSprite::Read(*floors, *spriteChunk);
    if (sprite.PaletteId() < 0 || sprite.PaletteId() > 0xFFFF) throw Base::OverflowException("Arithmetic operation resulted in an overflow.");
    const auto* paletteChunk = floors->Find(ResourceType::Palt, static_cast<std::uint16_t>(sprite.PaletteId()));
    if (paletteChunk == nullptr)
        throw Base::InvalidDataException("Base-game floor SPR2 268 names missing PALT " + std::to_string(sprite.PaletteId()));
    const auto palette = Palette::Read(*floors, *paletteChunk);
    if (sprite.Frames().empty()) throw Base::InvalidDataException("Base-game floor SPR2 268 has no frames");
    const auto& frame = sprite.Frames().front();
    std::set<std::tuple<int, int, int>> distinct;
    for (std::size_t index = 0; index < frame.Indices.size(); index++) {
        if (frame.Alpha.at(index) == 0) continue;
        const auto& color = palette.Colors().at(frame.Indices[index]);
        distinct.insert({color.Red, color.Green, color.Blue});
    }
    const int visibleColors = static_cast<int>(distinct.size());
    if (sprite.PaletteId() != 12 || visibleColors < 2)
        throw Base::InvalidDataException("Base-game floor pattern 12 did not resolve to its colored SPR2-header palette");
    if (SceneExporter::HasFloorArtwork(0xff))
        throw Base::InvalidDataException("The special 0xff floor value was treated as a missing SPR2 pattern");
    if (!SceneExporter::HasFloorArtwork(12))
        throw Base::InvalidDataException("A painted base-game floor pattern was treated as empty");

    int dynamicChecked = 0;
    if (scenePath) {
        const auto document = InMemorySessionAssets::ReadAllBytes(*scenePath);
        const auto scene = Json::Parse(std::string_view(reinterpret_cast<const char*>(document->data()), document->size()));
        std::map<int, const SimsEngine::World::DynamicMaterialEntry*> resources;
        for (const auto& entry : FloorCatalog::DynamicEntries(gameRoot))
            if (!resources.emplace(entry.PatternId, &entry).second)
                throw Base::ArgumentException("An item with the same key has already been added.");
        for (const auto& mesh : scene["meshes"].Items()) {
            const Json* surface = mesh.Find("floor");
            if (surface == nullptr) continue;
            const int pattern = Int((*surface)["pattern"]);
            if (pattern < 256 || pattern >= 65534) continue;
            const auto found = resources.find(pattern);
            if (found == resources.end()) throw Base::KeyNotFoundException("The given key was not present in the dictionary.");
            const auto resource = found->second->Open();
            const auto* artChunk = resource->Find(ResourceType::Spr2, 257);
            const auto art = DepthSprite::Read(*resource, *artChunk);
            const auto& source = art.Frames().at(0);
            const auto* colorsChunk = resource->Find(ResourceType::Palt, static_cast<std::uint16_t>(art.PaletteId()));
            const auto colors = Palette::Read(*resource, *colorsChunk).Colors();
            const auto& texture = scene["textures"].Items().at(static_cast<std::size_t>(Int(mesh["texture"])));
            if (Int(texture["width"]) != source.Width || Int(texture["height"]) != source.Height)
                throw Base::InvalidDataException("Floor " + std::to_string(pattern) + " does not use its original medium dimensions");
            const auto bytes = InMemorySessionAssets::ReadAllBytes(
                Base::Path::Combine(Base::Path::GetDirectoryName(*scenePath).value_or(""), texture["file"].GetString()));
            if (bytes->size() != static_cast<std::size_t>(source.Width * source.Height * 4))
                throw Base::InvalidDataException("Floor " + std::to_string(pattern) + " has an invalid RGBA texture length");
            for (std::size_t i = 0; i < source.Indices.size(); i++) {
                const auto& color = colors.at(source.Indices[i]);
                std::uint8_t expected[4] = {};
                if (source.Alpha.at(i) != 0) {
                    expected[0] = color.Red;
                    expected[1] = color.Green;
                    expected[2] = color.Blue;
                    expected[3] = static_cast<std::uint8_t>((source.Alpha[i] * 255 + 15) / 31);
                }
                for (int channel = 0; channel < 4; channel++)
                    if (bytes->at(i * 4 + channel) != expected[channel])
                        throw Base::InvalidDataException("Floor " + std::to_string(pattern) + " differs from its original resource at pixel " +
                                                         std::to_string(i));
            }
            dynamicChecked++;
        }
        if (dynamicChecked == 0) throw Base::InvalidDataException("Scene contains no standalone floor surfaces to verify");
    }

    return Json::Object({{"result", "passed"},
                         {"pattern", 12},
                         {"sprite", 268},
                         {"palette", sprite.PaletteId()},
                         {"visibleColors", visibleColors},
                         {"specialNoArtPattern", 255},
                         {"dynamicChecked", dynamicChecked}});
}

}  // namespace SimsSimulation
