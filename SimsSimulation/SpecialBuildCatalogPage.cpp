#include "SimsSimulation/SpecialBuildCatalogPage.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <vector>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/World/BasementTool.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/FoundationTool.hpp"
#include "SimsEngine/World/LotRoof.hpp"
#include "SimsEngine/World/WallCatalog.hpp"
#include "SimsSimulation/CatalogBitmap.hpp"
#include "SimsSimulation/CatalogPictures.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"
#include "SimsSimulation/WallCatalogPage.hpp"

namespace SimsSimulation {

using Base::Json;
using namespace SimsEngine::Formats;
using SimsEngine::World::FloorCatalog;
using SimsEngine::World::LotRoof;
using SimsEngine::World::WallCatalog;

namespace {

constexpr std::array<int, 5> WallStyleIds = {1, 2, 13, 12, 14};
constexpr std::array<int, 5> WallStylePatterns = {0, 248, 250, 249, 251};

void Validate(int offset, int count) {
    if (offset < 0 || offset > 1'000'000 || count < 1 || count > 64) throw Base::ArgumentException("Invalid native build catalog page");
}

// Tiles the roof bitmap across a 168x127 preview box inset by 16 pixels on all four sides.
Json RoofPatternPreview(const std::optional<Base::Bytes>& maybe, const std::string& session) {
    namespace Binary = Base::BinaryPrimitives;
    if (!maybe || maybe->size() < 54 || (*maybe)[0] != 'B' || (*maybe)[1] != 'M') return Json();
    const Base::Bytes& bmp = *maybe;
    const Base::ByteSpan data(bmp);
    const int dataOffset = Binary::ReadInt32LittleEndian(data.subspan(10));
    const int headerSize = Binary::ReadInt32LittleEndian(data.subspan(14));
    const int srcW = Binary::ReadInt32LittleEndian(data.subspan(18));
    int srcH = Binary::ReadInt32LittleEndian(data.subspan(22));
    const bool topDown = srcH < 0;
    if (srcH == INT32_MIN) throw Base::OverflowException("Negating the minimum value of a twos complement number is invalid.");
    srcH = std::abs(srcH);
    const std::uint16_t bpp = Binary::ReadUInt16LittleEndian(data.subspan(28));
    const std::uint32_t compression = Binary::ReadUInt32LittleEndian(data.subspan(30));
    if (srcW <= 0 || srcH <= 0 || srcW > 512 || srcH > 512 || compression != 0 || (bpp != 8 && bpp != 24 && bpp != 32)) return Json();

    const int paletteOffset = 14 + headerSize;
    const int srcStride = ((srcW * bpp + 31) / 32) * 4;
    if (dataOffset < 0 || dataOffset + srcStride * srcH > static_cast<int>(bmp.size())) return Json();

    constexpr int outW = 136, outH = 95;
    auto outBytes = CatalogBitmap::Header(outW, outH, outH);

    for (int y = 0; y < outH; y++) {
        const int sy = y % srcH;
        const int srcRow = topDown ? sy : (srcH - 1 - sy);
        const int rowBase = dataOffset + srcRow * srcStride;
        for (int x = 0; x < outW; x++) {
            const int sx = x % srcW;
            std::uint8_t b, g, r;
            const auto at = [&](int index) { return bmp.at(static_cast<std::size_t>(index)); };
            if (bpp == 8) {
                const int idx = at(rowBase + sx);
                const int pal = paletteOffset + idx * 4;
                if (pal + 3 > static_cast<int>(bmp.size())) {
                    b = g = r = 0;
                } else {
                    b = at(pal);
                    g = at(pal + 1);
                    r = at(pal + 2);
                }
            } else {
                const int p = rowBase + sx * (bpp / 8);
                b = at(p);
                g = at(p + 1);
                r = at(p + 2);
            }
            const auto dst = static_cast<std::size_t>(54 + ((outH - 1 - y) * outW + x) * 4);
            outBytes[dst] = b;
            outBytes[dst + 1] = g;
            outBytes[dst + 2] = r;
            outBytes[dst + 3] = 255;
        }
    }
    return CatalogBitmap::StoreIfBitmap(outBytes, 1, session);
}

}  // namespace

const std::array<SpecialBuildCatalogPage::FoundationMode, 4> SpecialBuildCatalogPage::FoundationModes = {{
    {"Foundation",
     "A raised stone base that lifts a house above the yard. Drag across level ground to lay it out, even under rooms that are already built. Pick a height and a stone or siding for the sides first. Hold Ctrl and drag to take it away.",
     SimsEngine::World::FoundationTool::TilePrice},
    {"Foundation Steps",
     "A short flight of steps up to a foundation. Click a tile right beside a foundation to build steps leading onto it, or drag along the edge for a wider flight. Click the steps again to turn them. Hold Ctrl and click to remove them.",
     SimsEngine::World::FoundationTool::StepsPrice},
    {"Raise House",
     "Sets a whole house on a foundation in one go, with steps outside each door. Click inside any room of the house. Pick a height and a stone or siding for the sides first. Hold Ctrl and click to lower the house back to the ground.",
     0},
    {"Basement",
     "A room dug out below the ground, under the yard or under the house. Drag across level ground to dig it out; it comes with walls and a plain floor. Put a staircase on the ground floor to lead down into it, then step down a story to look inside. Hold Ctrl and drag to fill it back in.",
     SimsEngine::World::BasementTool::TilePrice},
}};

const std::array<SpecialBuildCatalogPage::FoundationHeight, 3> SpecialBuildCatalogPage::FoundationHeights = {{
    {"Low Foundation", "Lifts the house a short step above the yard."},
    {"Medium Foundation", "Lifts the house about knee high, the usual height for a porch."},
    {"Tall Foundation", "Lifts the house well above the yard, with a longer flight of steps."},
}};

Json SpecialBuildCatalogPage::WallStyles(const std::string& game, const SimsEngine::Content::ObjectRegistry& registry,
                                         std::uint8_t language, int offset, int count, const std::string& session) {
    Validate(offset, count);
    const auto build = FloorCatalog::TryOpenCoreIff(game, "Build.iff");
    if (!build) throw Base::FileNotFoundException("Build.iff was not found");
    const auto walls = FloorCatalog::TryOpenCoreIff(game, "walls.iff");
    if (!walls) throw Base::FileNotFoundException("walls.iff was not found");
    const auto* stringsChunk = build->Find(ResourceType::Str, 129);
    if (stringsChunk == nullptr) throw Base::InvalidDataException("Build.iff has no wall STR# 129 (0x81)");
    const auto strings = StringTable::Read(*build, *stringsChunk).ForLanguage(language);
    const auto wallCatalog = WallCatalog::Open(game, language);

    struct Item {
        int Group = 0;
        int Id = 0;
        std::optional<int> Pattern;
        std::optional<std::uint32_t> Guid;
        std::string Name, Description;
        int Price = 0;
        std::string File;
        Json Icon, Preview;
    };
    std::vector<Item> items;
    for (std::size_t index = 0; index < WallStyleIds.size(); index++) {
        const int id = WallStyleIds[index];
        const int pattern = WallStylePatterns[index];
        const std::size_t at = index * 3;
        const auto name = at + 1 < strings.size() ? strings[at + 1] : std::string();
        const auto description = at + 2 < strings.size() ? strings[at + 2] : std::string();
        const int price = wallCatalog.Price(id);
        const auto key = "s/" + std::to_string(id);
        auto icon = CatalogPictures::Get(game, key + "i", [&] {
            const auto* chunk = walls->Find(ResourceType::Parse("BMP_"), static_cast<std::uint16_t>(id));
            return chunk != nullptr ? CatalogBitmap::StoreIfBitmap(chunk->Data().ToArray(), 2, session) : Json();
        });
        auto preview = CatalogPictures::Get(game, key + "p", [&] {
            return WallCatalogPage::WallSegmentPreview(*walls, *walls, static_cast<std::uint16_t>(id),
                                                       static_cast<std::uint16_t>(1792 + pattern), session);
        });
        items.push_back({id == 1 ? 0 : 1, id, pattern, std::nullopt, name, description, price, "wallstyles/" + std::to_string(id),
                         std::move(icon), std::move(preview)});
    }

    for (const auto& [guid, source] : registry.ByGuid()) {
        const auto& definition = source->Definition;
        const int master = definition[ObjdField::MasterId];
        const int subIndex = definition[ObjdField::SubIndex];
        if (definition[ObjdField::BuildModeType] != 6 || definition[ObjdField::Disabled] != 0 ||
            (master != 0 && subIndex != 0xFFFF) || (master == 0 && subIndex != 0) ||
            (definition[ObjdField::NumGraphics] == 0 && master == 0))
            continue;
        const auto name = source->CatalogString(0, language);
        const auto description = source->CatalogString(1, language);
        char hex[9];
        std::snprintf(hex, sizeof hex, "%08X", source->Guid());
        auto icon = ObjectCatalog::PagePicture(*source, false, session, game);
        auto preview = ObjectCatalog::PagePicture(*source, true, session, game);
        items.push_back({2, 0, std::nullopt, source->Guid(), name ? *name : source->Chunk->Label.str(), description.value_or(""),
                         definition[ObjdField::Price], std::string("objects/") + hex, std::move(icon), std::move(preview)});
    }

    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.Group != b.Group) return a.Group < b.Group;
        if (a.Price != b.Price) return a.Price < b.Price;
        if (a.Guid.has_value() != b.Guid.has_value()) return b.Guid.has_value();
        return a.Guid.value_or(static_cast<std::uint32_t>(a.Id)) < b.Guid.value_or(static_cast<std::uint32_t>(b.Id));
    });

    Json page = Json::Array();
    for (std::size_t i = static_cast<std::size_t>(offset); i < items.size() && i < static_cast<std::size_t>(offset) + count; i++) {
        const auto& item = items[i];
        page.Add(Json::Object({{"group", item.Group},
                               {"id", item.Id},
                               {"pattern", item.Pattern ? Json(*item.Pattern) : Json()},
                               {"guid", item.Guid ? Json(*item.Guid) : Json()},
                               {"name", item.Name},
                               {"description", item.Description},
                               {"price", item.Price},
                               {"file", item.File},
                               {"icon", item.Icon},
                               {"preview", item.Preview}}));
    }
    return Json::Object({{"schemaVersion", 1},
                         {"kind", "wallStyle"},
                         {"offset", offset},
                         {"total", static_cast<int>(items.size())},
                         {"items", std::move(page)}});
}

Json SpecialBuildCatalogPage::Roofs(const std::string& game, int offset, int count, const std::string& session) {
    Validate(offset, count);
    const auto styles = LotRoof::Styles(game);
    std::vector<Json> items;
    for (std::size_t id = 0; id < styles.size(); id++) {
        const auto& style = styles[id];
        const auto material = [&] {
            const auto path = LotRoof::MaterialPath(game, style);
            std::optional<Base::Bytes> data;
            if (path && Base::FileExists(*path)) data = Base::ReadAllBytes(*path);
            return data;
        };
        auto icon = CatalogPictures::Get(game, "r/" + style + "i",
                                         [&] { return CatalogBitmap::StoreIfBitmap(material(), 1, session); });
        auto preview = CatalogPictures::Get(game, "r/" + style + "p",
                                            [&] { return RoofPatternPreview(material(), session); });
        items.push_back(Json::Object({{"id", static_cast<int>(id)},
                                      {"name", style},
                                      {"description", ""},
                                      {"price", 0},
                                      {"file", style},
                                      {"icon", icon},
                                      {"preview", preview}}));
    }
    Json page = Json::Array();
    for (std::size_t i = static_cast<std::size_t>(offset); i < items.size() && i < static_cast<std::size_t>(offset) + count; i++)
        page.Add(items[i]);
    return Json::Object({{"schemaVersion", 1},
                         {"kind", "roof"},
                         {"offset", offset},
                         {"total", static_cast<int>(items.size())},
                         {"items", std::move(page)}});
}

}  // namespace SimsSimulation
