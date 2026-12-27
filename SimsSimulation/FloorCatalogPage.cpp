// Base floors in floors.iff use SPR2 pattern+256 (medium) and pattern+512 (preview); dynamic .flr files use 257 and 513.
#include "SimsSimulation/FloorCatalogPage.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

#include "Base/Exceptions.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Formats/Palette.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Formats/Sprite.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsSimulation/CatalogBitmap.hpp"
#include "SimsSimulation/CatalogPictures.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"

namespace SimsSimulation {

using Base::Json;
using namespace SimsEngine::Formats;
using SimsEngine::World::FloorCatalog;

namespace {

struct Item {
    int Id = 0;
    std::string Name, Description;
    int Price = 0;
    std::string File;
    std::shared_ptr<const IffFile> Art;
    std::uint16_t SpriteId = 0, PreviewSpriteId = 0;
};

struct Row {
    int Id;
    std::string File, Name;
    int Price;
};

std::shared_ptr<const IffFile> OpenCore(const std::string& game, const char* name) {
    auto file = FloorCatalog::TryOpenCoreIff(game, name);
    if (!file) throw Base::FileNotFoundException(std::string(name) + " was not found");
    return file;
}

StringTable ReadStrings(const IffFile& build, std::uint16_t id, const char* missing) {
    const auto* chunk = build.Find(ResourceType::Str, id);
    if (chunk == nullptr) throw Base::InvalidDataException(missing);
    return StringTable::Read(build, *chunk);
}

// The .flr files that hold a floor, with their strings; the ones that cannot be read are skipped.
template <class F>
void ForEachFloor(const std::string& game, std::uint8_t language, F&& add) {
    for (const auto& entry : FloorCatalog::DynamicEntries(game)) {
        try {
            const auto iff = entry.Open();
            if (iff->Find(ResourceType::Spr2, 257) == nullptr && iff->Find(ResourceType::Spr2, 513) == nullptr) continue;
            std::optional<StringTable> table;
            if (const auto* chunk = iff->Find(ResourceType::Str, 0)) table = StringTable::Read(*iff, *chunk);
            const auto rawName = table ? table->GetString(0, language) : std::string();
            const auto name = !Base::Trim(rawName).empty() ? rawName : Base::Path::GetFileNameWithoutExtension(entry.FileName);
            const auto rawPrice = table ? table->GetString(1, language) : std::string();
            int price = 0;
            if (!rawPrice.empty()) {
                if (const auto parsed = Base::TryParseInt32(Base::Trim(rawPrice))) price = std::max(0, *parsed);
            }
            const auto description = table ? table->GetString(2, language) : std::string();
            add(Item{entry.PatternId, name, description, price, entry.FileName, iff, 257, 513});
        } catch (const Base::IOException&) {
        } catch (const Base::InvalidDataException&) {
        } catch (const ResourceFormatException&) {
        } catch (const Base::ArgumentException&) {
        } catch (const Base::OverflowException&) {
        }
    }
}

int Price(const StringTable& table, int at, std::uint8_t language) {
    return Base::TryParseInt32(Base::Trim(table.GetString(at, language))).value_or(0);
}

struct SpriteFrame {
    DepthFrame Frame;
    std::vector<PaletteColor> Colors;
};

std::optional<SpriteFrame> ReadFrame(const IffFile& file, std::uint16_t spriteId) {
    const auto* chunk = file.Find(ResourceType::Spr2, spriteId);
    if (chunk == nullptr) return std::nullopt;
    const auto sprite = DepthSprite::Read(file, *chunk);
    const auto id = static_cast<std::uint16_t>(sprite.PaletteId() >= 0 && sprite.PaletteId() <= 0xFFFF ? sprite.PaletteId() : 0);
    const auto* paletteChunk = file.Find(ResourceType::Palt, id);
    if (paletteChunk == nullptr) {
        const auto all = file.OfType(ResourceType::Palt);
        if (!all.empty()) paletteChunk = all.front();
    }
    if (sprite.Frames().empty() || paletteChunk == nullptr) return std::nullopt;
    const auto& frame = sprite.Frames().front();
    if (frame.Width < 1 || frame.Width > 512 || frame.Height < 1 || frame.Height > 512) return std::nullopt;
    return SpriteFrame{frame, Palette::Read(file, *paletteChunk).Colors()};
}

Json Icon(const IffFile& file, std::uint16_t spriteId, const std::string& session) {
    try {
        const auto read = ReadFrame(file, spriteId);
        if (!read) return Json();
        const auto& [frame, colors] = *read;
        auto bytes = CatalogBitmap::Header(frame.Width, frame.Height, -frame.Height);
        for (std::size_t i = 0; i < static_cast<std::size_t>(frame.Width) * frame.Height; i++) {
            const auto target = 54 + i * 4;
            if (frame.Alpha.at(i) == 0 || frame.Indices.at(i) >= colors.size()) {
                bytes[target] = 255;
                bytes[target + 2] = 255;
                bytes[target + 3] = 255;
                continue;
            }
            const auto& color = colors[frame.Indices[i]];
            bytes[target] = color.Blue;
            bytes[target + 1] = color.Green;
            bytes[target + 2] = color.Red;
            bytes[target + 3] = 255;
        }
        return CatalogBitmap::Store(bytes, 1, session);
    } catch (const Base::IOException&) {
    } catch (const Base::InvalidDataException&) {
    } catch (const ResourceFormatException&) {
    } catch (const Base::OverflowException&) {
    }
    return Json();
}

Json FloorThumbnailIcon(const IffFile& file, std::uint16_t spriteId, const std::string& session) {
    try {
        const auto read = ReadFrame(file, spriteId);
        if (!read) return Json();
        const auto& [frame, colors] = *read;

        constexpr int boxSize = 37;
        const float scale = std::min(1.f, std::min(boxSize / static_cast<float>(frame.Width), boxSize / static_cast<float>(frame.Height)));
        const int outW = std::max(1, static_cast<int>(std::nearbyint(static_cast<float>(frame.Width) * scale)));
        const int outH = std::max(1, static_cast<int>(std::nearbyint(static_cast<float>(frame.Height) * scale)));
        const int padX = (boxSize - outW) / 2;
        const int padY = (boxSize - outH) / 2;
        constexpr int sheetW = boxSize * 2;
        constexpr int sheetH = boxSize;
        auto bytes = CatalogBitmap::Keyed(sheetW, sheetH);

        for (int dy = 0; dy < outH; dy++) {
            const int y0 = dy * frame.Height / outH;
            const int y1 = std::max(y0 + 1, (dy + 1) * frame.Height / outH);
            for (int dx = 0; dx < outW; dx++) {
                const int x0 = dx * frame.Width / outW;
                const int x1 = std::max(x0 + 1, (dx + 1) * frame.Width / outW);
                int r = 0, g = 0, b = 0, alphaSum = 0, total = 0;
                for (int sy = y0; sy < std::min(y1, frame.Height); sy++)
                    for (int sx = x0; sx < std::min(x1, frame.Width); sx++) {
                        total++;
                        const auto idx = static_cast<std::size_t>(sy * frame.Width + sx);
                        const int rawA = frame.Alpha.at(idx);
                        if (rawA == 0 || frame.Indices.at(idx) >= colors.size()) continue;
                        const int a = (rawA * 255 + 15) / 31;
                        const auto& c = colors[frame.Indices[idx]];
                        r += c.Red * a;
                        g += c.Green * a;
                        b += c.Blue * a;
                        alphaSum += a;
                    }
                if (alphaSum == 0 || total == 0) continue;
                const int maxAlpha = total * 255;
                const int bgAlpha = maxAlpha - alphaSum;
                for (int col = 0; col < 2; col++) {
                    const std::array<int, 3> bg = col == 0 ? std::array<int, 3>{104, 164, 184} : std::array<int, 3>{152, 196, 208};
                    const auto target = static_cast<std::size_t>(54 + ((padY + dy) * sheetW + col * boxSize + padX + dx) * 4);
                    const auto blend = [&](int sum, int ground) {
                        return static_cast<std::uint8_t>(std::clamp((sum + ground * bgAlpha + maxAlpha / 2) / maxAlpha, 0, 255));
                    };
                    bytes.at(target) = blend(b, bg[2]);
                    bytes.at(target + 1) = blend(g, bg[1]);
                    bytes.at(target + 2) = blend(r, bg[0]);
                    bytes.at(target + 3) = 255;
                }
            }
        }
        return CatalogBitmap::StoreIfBitmap(bytes, 2, session);
    } catch (const Base::IOException&) {
    } catch (const Base::InvalidDataException&) {
    } catch (const ResourceFormatException&) {
    } catch (const Base::OverflowException&) {
    }
    return Json();
}

}  // namespace

Json FloorCatalogPage::Page(const std::string& game, std::uint8_t language, int offset, int count, const std::string& session) {
    if (offset < 0 || offset > 1'000'000 || count < 1 || count > 64) throw Base::ArgumentException("Invalid native floor catalog page");
    const auto build = OpenCore(game, "Build.iff");
    const auto globals = FloorCatalog::TryOpenCoreIff(game, "floors.iff");
    const auto stringTable = ReadStrings(*build, 0x82, "Build.iff has no floor STR# 0x82");
    const int strings = static_cast<int>(stringTable.ForLanguage(language).size());
    std::vector<Item> items;
    if (globals) {
        for (int pattern = 1; pattern <= 29 && (pattern - 1) * 3 + 2 < strings; pattern++) {
            const int at = (pattern - 1) * 3;
            const int price = Price(stringTable, at, language);
            items.push_back({pattern, stringTable.GetString(at + 1, language), stringTable.GetString(at + 2, language), price, "global",
                             globals, static_cast<std::uint16_t>(pattern + 256), static_cast<std::uint16_t>(pattern + 512)});
        }
    }
    ForEachFloor(game, language, [&](Item item) { items.push_back(std::move(item)); });
    std::stable_sort(items.begin(), items.end(),
                     [](const Item& a, const Item& b) { return a.Price != b.Price ? a.Price < b.Price : a.Id < b.Id; });
    Json page = Json::Array();
    for (std::size_t i = static_cast<std::size_t>(offset); i < items.size() && i < static_cast<std::size_t>(offset) + count; i++) {
        const auto& item = items[i];
        const auto key = "f/" + item.File + "/" + std::to_string(item.Id);
        const auto icon = CatalogPictures::Get(game, key + "i", [&] {
            Json made;
            if (item.Id >= 1 && item.Id <= 29 && globals) {
                if (const auto* bmp = globals->Find(ResourceType::Parse("BMP_"), static_cast<std::uint16_t>(item.Id)))
                    made = CatalogBitmap::StoreIfBitmap(bmp->Data().ToArray(), 2, session);
            }
            if (made.IsNull()) made = FloorThumbnailIcon(*item.Art, item.PreviewSpriteId, session);
            if (made.IsNull()) made = FloorThumbnailIcon(*item.Art, item.SpriteId, session);
            return made;
        });
        const auto preview = CatalogPictures::Get(game, key + "p", [&] {
            auto made = Icon(*item.Art, item.PreviewSpriteId, session);
            if (made.IsNull()) made = Icon(*item.Art, item.SpriteId, session);
            return made;
        });
        page.Add(Json::Object({{"id", item.Id},
                               {"name", item.Name},
                               {"description", item.Description},
                               {"price", item.Price},
                               {"file", item.File},
                               {"icon", icon},
                               {"preview", preview}}));
    }
    return Json::Object({{"schemaVersion", 1},
                         {"kind", "floor"},
                         {"offset", offset},
                         {"total", static_cast<int>(items.size())},
                         {"items", std::move(page)}});
}

Json FloorCatalogPage::All(const std::string& game, std::uint8_t language) {
    const auto build = OpenCore(game, "Build.iff");
    const auto stringTable = ReadStrings(*build, 0x82, "Build.iff has no floor STR# 0x82");
    const int strings = static_cast<int>(stringTable.ForLanguage(language).size());
    std::vector<Row> items;
    for (int pattern = 1; pattern <= 29 && (pattern - 1) * 3 + 2 < strings; pattern++) {
        const int at = (pattern - 1) * 3;
        const int price = Price(stringTable, at, language);
        items.push_back({pattern, "global", stringTable.GetString(at + 1, language), price});
    }
    ForEachFloor(game, language, [&](const Item& item) { items.push_back({item.Id, item.File, item.Name, item.Price}); });
    if (const auto* waterChunk = build->Find(ResourceType::Str, 0x85)) {
        const auto waterTable = StringTable::Read(*build, *waterChunk);
        if (waterTable.ForLanguage(language).size() >= 6) {
            if (const auto pondPrice = Base::TryParseInt32(Base::Trim(waterTable.GetString(3, language))))
                items.push_back({65534, "global", waterTable.GetString(4, language), *pondPrice});
            if (const auto poolPrice = Base::TryParseInt32(Base::Trim(waterTable.GetString(0, language))))
                items.push_back({65535, "global", waterTable.GetString(1, language), *poolPrice});
        }
    }
    std::stable_sort(items.begin(), items.end(), [](const Row& a, const Row& b) { return a.Id < b.Id; });
    Json array = Json::Array();
    for (const auto& item : items)
        array.Add(Json::Object({{"id", item.Id}, {"file", item.File}, {"name", item.Name}, {"price", item.Price}}));
    return array;
}

Json FloorCatalogPage::WaterPage(const std::string& game, const SimsEngine::Content::ObjectRegistry& registry, std::uint8_t language,
                                 int offset, int count, const std::string& session) {
    if (offset < 0 || offset > 1'000'000 || count < 1 || count > 64) throw Base::ArgumentException("Invalid native water catalog page");
    const auto build = OpenCore(game, "Build.iff");
    const auto globals = OpenCore(game, "floors.iff");
    const auto strings = ReadStrings(*build, 0x85, "Build.iff has no water STR# 0x85").ForLanguage(language);
    struct Water {
        std::uint16_t Id;
        std::optional<std::uint32_t> Guid;
        std::string Name, Description;
        int Price;
        std::string File;
        Json Icon, Preview;
    };
    std::vector<Water> items;
    if (strings.size() >= 6) {
        if (const auto poolPrice = Base::TryParseInt32(Base::Trim(strings[0]))) {
            auto icon = CatalogPictures::Get(game, "q/65535", [&] { return Icon(*globals, 0x420, session); });
            items.push_back({65535, std::nullopt, strings[1], strings[2], *poolPrice, "global", icon, icon});
        }
        if (const auto pondPrice = Base::TryParseInt32(Base::Trim(strings[3]))) {
            auto icon = CatalogPictures::Get(game, "q/65534", [&] { return Icon(*globals, 0x800, session); });
            items.push_back({65534, std::nullopt, strings[4], strings[5], *pondPrice, "global", icon, icon});
        }
    }
    // OBJD BuildModeType 7 identifies pool accessories.
    for (const auto& [guid, source] : registry.ByGuid()) {
        const auto& definition = source->Definition;
        const int master = definition[ObjdField::MasterId];
        const int subIndex = definition[ObjdField::SubIndex];
        if (definition[ObjdField::BuildModeType] != 7 || definition[ObjdField::Disabled] != 0 ||
            (master != 0 && subIndex != 0xFFFF) || (master == 0 && subIndex != 0) ||
            (definition[ObjdField::NumGraphics] == 0 && master == 0))
            continue;
        const auto name = source->CatalogString(0, language);
        const auto description = source->CatalogString(1, language);
        char hex[9];
        std::snprintf(hex, sizeof hex, "%08X", source->Guid());
        auto icon = ObjectCatalog::PagePicture(*source, false, session, game);
        auto preview = ObjectCatalog::PagePicture(*source, true, session, game);
        items.push_back({0, source->Guid(), name ? *name : source->Chunk->Label.str(), description.value_or(""), definition[ObjdField::Price],
                         std::string("objects/") + hex, std::move(icon), std::move(preview)});
    }
    std::stable_sort(items.begin(), items.end(), [](const Water& a, const Water& b) {
        if (a.Price != b.Price) return a.Price < b.Price;
        if (a.Guid.has_value() != b.Guid.has_value()) return b.Guid.has_value();
        return a.Guid.value_or(a.Id) < b.Guid.value_or(b.Id);
    });
    Json page = Json::Array();
    for (std::size_t i = static_cast<std::size_t>(offset); i < items.size() && i < static_cast<std::size_t>(offset) + count; i++) {
        const auto& item = items[i];
        page.Add(Json::Object({{"id", item.Id},
                               {"guid", item.Guid ? Json(*item.Guid) : Json()},
                               {"name", item.Name},
                               {"description", item.Description},
                               {"price", item.Price},
                               {"file", item.File},
                               {"icon", item.Icon},
                               {"preview", item.Preview}}));
    }
    return Json::Object({{"schemaVersion", 1},
                         {"kind", "water"},
                         {"offset", offset},
                         {"total", static_cast<int>(items.size())},
                         {"items", std::move(page)}});
}

}  // namespace SimsSimulation
