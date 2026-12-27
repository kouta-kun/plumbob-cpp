// Base wallpapers use Build.iff STR# 0x83, walls.iff SPR1 1792+id (medium) and BMP_ 512+id; .wll files use SPR1 1793.
#include "SimsSimulation/WallCatalogPage.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "Base/Exceptions.hpp"
#include "Base/Number.hpp"
#include "Base/Path.hpp"
#include "SimsEngine/Formats/Palette.hpp"
#include "SimsEngine/Formats/ResourceReader.hpp"
#include "SimsEngine/Formats/Sprite.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "SimsEngine/World/FloorCatalog.hpp"
#include "SimsEngine/World/FoundationTool.hpp"
#include "SimsEngine/World/WallpaperCatalog.hpp"
#include "SimsSimulation/CatalogBitmap.hpp"
#include "SimsSimulation/CatalogPictures.hpp"
#include "SimsSimulation/SceneExporter.hpp"

namespace SimsSimulation {

using Base::Json;
using namespace SimsEngine::Formats;
using SimsEngine::World::FloorCatalog;
using SimsEngine::World::WallpaperCatalog;

namespace {

struct Item {
    int Id = 0;
    std::string Name, Description;
    int Price = 0;
    std::string File;
    std::shared_ptr<const IffFile> ArtFile;
    std::uint16_t PatternSpriteId = 0;
    std::optional<std::uint16_t> BmpChunkId;
};

struct Rgb {
    std::uint8_t R = 0, G = 0, B = 0;
    bool Opaque = false;
};

struct Opened {
    std::shared_ptr<const IffFile> Build, Walls;
    std::optional<StringTable> Strings;
    int Patterns = 0;
};

Opened OpenWallStrings(const std::string& game, std::uint8_t language) {
    Opened opened;
    opened.Build = FloorCatalog::TryOpenCoreIff(game, "Build.iff");
    if (!opened.Build) throw Base::FileNotFoundException("Build.iff was not found");
    opened.Walls = FloorCatalog::TryOpenCoreIff(game, "walls.iff");
    const auto* chunk = opened.Build->Find(ResourceType::Str, 0x83);
    if (chunk == nullptr) throw Base::InvalidDataException("Build.iff has no wallpaper STR# 0x83");
    opened.Strings = StringTable::Read(*opened.Build, *chunk);
    opened.Patterns = std::min(30, static_cast<int>(opened.Strings->ForLanguage(language).size()) / 3);
    return opened;
}

int BasePrice(const StringTable& table, int at, std::uint8_t language) {
    return Base::TryParseInt32(Base::Trim(table.GetString(at, language))).value_or(0);
}

struct DynamicStrings {
    std::string Name;
    int Price = 0;
    std::string Description;
};

DynamicStrings ReadDynamicStrings(const IffFile& iff, const std::string& fileName, std::uint8_t language) {
    DynamicStrings result;
    std::optional<StringTable> table;
    if (const auto* chunk = iff.Find(ResourceType::Str, 0)) table = StringTable::Read(iff, *chunk);
    const auto rawName = table ? table->GetString(0, language) : std::string();
    result.Name = !Base::Trim(rawName).empty() ? rawName : Base::Path::GetFileNameWithoutExtension(fileName);
    const auto rawPrice = table ? table->GetString(1, language) : std::string();
    if (!rawPrice.empty()) {
        if (const auto parsed = Base::TryParseInt32(Base::Trim(rawPrice))) result.Price = std::max(0, *parsed);
    }
    if (table) result.Description = table->GetString(2, language);
    return result;
}

// Calls read for every .wll file, skipping the ones that cannot be read.
template <class F>
void ForEachWallpaper(const std::string& game, F&& read) {
    for (const auto& entry : WallpaperCatalog::DynamicEntries(game)) {
        try {
            read(entry);
        } catch (const Base::IOException&) {
        } catch (const Base::InvalidDataException&) {
        } catch (const ResourceFormatException&) {
        } catch (const Base::ArgumentException&) {
        } catch (const Base::OverflowException&) {
        }
    }
}

const IffChunk* PatternPalette(const IffFile& file, int paletteId) {
    const auto id = static_cast<std::uint16_t>(paletteId >= 0 && paletteId <= 0xFFFF ? paletteId : 0);
    if (const auto* chunk = file.Find(ResourceType::Palt, id)) return chunk;
    const auto all = file.OfType(ResourceType::Palt);
    return all.empty() ? nullptr : all.front();
}

constexpr int SourceWidth = 64;
constexpr int SourceHeight = 120;

std::optional<std::vector<Rgb>> BuildFlatWall64x120(const IffFile& walls, const IffFile& patternFile, std::uint16_t patternSpriteId) {
    const auto* patternChunk = patternFile.Find(ResourceType::Spr1, patternSpriteId);
    const auto* maskChunk = walls.Find(ResourceType::Spr1, 514);
    if (patternChunk == nullptr || maskChunk == nullptr) return std::nullopt;
    const auto patternSprite = Sprite::Read(patternFile, *patternChunk);
    const auto maskSprite = Sprite::Read(walls, *maskChunk);
    const auto* paletteChunk = PatternPalette(patternFile, patternSprite.PaletteId());
    if (paletteChunk == nullptr || patternSprite.Frames().empty() || maskSprite.Frames().empty()) return std::nullopt;
    const auto palette = Palette::Read(patternFile, *paletteChunk);
    const auto& colors = palette.Colors();

    const bool threeFrames = patternSprite.Frames().size() >= 3;
    const IndexedFrame& faceArt = threeFrames ? patternSprite.Frames()[2] : patternSprite.Frames().back();
    const IndexedFrame* faceMask = threeFrames && maskSprite.Frames().size() >= 3 ? &maskSprite.Frames()[2] : nullptr;

    std::optional<IndexedFrame> topCapFrame;
    std::vector<PaletteColor> topCapColors;
    const auto* capChunk = walls.Find(ResourceType::Spr1, 4097);
    const auto* capPaltChunk = walls.Find(ResourceType::Palt, 4096);
    if (capChunk != nullptr && capPaltChunk != nullptr) {
        const auto capSprite = Sprite::Read(walls, *capChunk);
        if (capSprite.Frames().size() > 39 && capSprite.Frames()[39].Width == 64 && capSprite.Frames()[39].Height >= 16) {
            topCapFrame = capSprite.Frames()[39];
            topCapColors = Palette::Read(walls, *capPaltChunk).Colors();
        }
    }

    constexpr int srcW = SourceWidth, srcH = SourceHeight;
    std::vector<Rgb> srcRgb(srcW * srcH);
    for (int sy = 0; sy < srcH; sy++)
        for (int sx = 0; sx < srcW; sx++) {
            if (sy < 4) {
                if (topCapFrame) {
                    const auto capIdx = static_cast<std::size_t>((12 + sy) * 64 + sx);
                    if (topCapFrame->Opaque.at(capIdx) && topCapFrame->Indices.at(capIdx) < topCapColors.size()) {
                        const auto& cc = topCapColors[topCapFrame->Indices[capIdx]];
                        srcRgb[sy * srcW + sx] = {cc.Red, cc.Green, cc.Blue, true};
                        continue;
                    }
                }
                srcRgb[sy * srcW + sx] = {144, 112, 72, true};
                continue;
            }

            const int ax = faceArt.Width == srcW ? sx : std::clamp(sx * faceArt.Width / srcW, 0, std::max(0, faceArt.Width - 1));
            const int ay = faceArt.Height == srcH ? sy
                           : faceArt.Height <= 8
                               ? std::clamp((sy - 4) * faceArt.Height / (srcH - 4), 0, std::max(0, faceArt.Height - 1))
                               : std::clamp(sy * faceArt.Height / srcH, 0, std::max(0, faceArt.Height - 1));
            if (faceMask != nullptr && faceMask->Width == srcW && faceMask->Height == srcH && faceArt.Height > 8 &&
                !faceMask->Opaque.at(static_cast<std::size_t>(sy * srcW + sx)))
                continue;

            const auto aIdx = static_cast<std::size_t>(ay * faceArt.Width + ax);
            if (!faceArt.Opaque.at(aIdx) || faceArt.Indices.at(aIdx) >= colors.size()) continue;
            const auto& c = colors[faceArt.Indices[aIdx]];
            srcRgb[sy * srcW + sx] = {c.Red, c.Green, c.Blue, true};
        }
    return srcRgb;
}

std::uint8_t RoundByte(float value) { return static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::nearbyint(value)), 0, 255)); }

Json WallThumbnailIcon(const IffFile& walls, const IffFile& patternFile, std::uint16_t patternSpriteId, const std::string& session) {
    try {
        constexpr int srcW = SourceWidth, srcH = SourceHeight;
        const auto srcRgb = BuildFlatWall64x120(walls, patternFile, patternSpriteId);
        if (!srcRgb) return Json();

        constexpr int boxSize = 37;
        constexpr int sheetW = boxSize * 2;
        constexpr int sheetH = boxSize;
        auto bytes = CatalogBitmap::Keyed(sheetW, sheetH);

        // Maxis walls.iff BMP_ 513..545 downsample the 64x120 flat front wall + 4px wood cap at 37/120 scale (19.73x37 centered at x=8.63..28.37).
        constexpr float scale = static_cast<float>(boxSize) / srcH;
        constexpr float dstW = srcW * scale;
        constexpr float dstLeft = (boxSize - dstW) * 0.5f;
        constexpr float dstRight = dstLeft + dstW;

        for (int dstY = 0; dstY < boxSize; dstY++) {
            const float sy0 = static_cast<float>(dstY) / scale;
            const float sy1 = (static_cast<float>(dstY) + 1.f) / scale;
            const int iy0 = std::clamp(static_cast<int>(std::floor(sy0)), 0, srcH - 1);
            const int iy1 = std::clamp(static_cast<int>(std::ceil(sy1)) - 1, 0, srcH - 1);

            for (int dstX = 8; dstX <= 28; dstX++) {
                const float ovX0 = std::max(static_cast<float>(dstX), dstLeft);
                const float ovX1 = std::min(static_cast<float>(dstX) + 1.f, dstRight);
                const float coverage = ovX1 - ovX0;
                if (coverage <= 0.f) continue;

                const float sx0 = std::clamp((ovX0 - dstLeft) / scale, 0.f, static_cast<float>(srcW));
                const float sx1 = std::clamp((ovX1 - dstLeft) / scale, 0.f, static_cast<float>(srcW));
                const int ix0 = std::clamp(static_cast<int>(std::floor(sx0)), 0, srcW - 1);
                const int ix1 = std::clamp(static_cast<int>(std::ceil(sx1)) - 1, 0, srcW - 1);

                float sumR = 0.f, sumG = 0.f, sumB = 0.f, sumW = 0.f, totalW = 0.f;
                for (int iy = iy0; iy <= iy1; iy++) {
                    const float wy = std::min(static_cast<float>(iy) + 1.f, sy1) - std::max(static_cast<float>(iy), sy0);
                    if (wy <= 0.f) continue;
                    for (int ix = ix0; ix <= ix1; ix++) {
                        const float wx = std::min(static_cast<float>(ix) + 1.f, sx1) - std::max(static_cast<float>(ix), sx0);
                        if (wx <= 0.f) continue;
                        const float w = wx * wy;
                        totalW += w;
                        const Rgb& p = (*srcRgb)[iy * srcW + ix];
                        if (!p.Opaque) continue;
                        sumR += static_cast<float>(p.R) * w;
                        sumG += static_cast<float>(p.G) * w;
                        sumB += static_cast<float>(p.B) * w;
                        sumW += w;
                    }
                }

                if (sumW <= 0.f || totalW <= 0.f) continue;
                const float alpha = coverage * (sumW / totalW);
                const float avgR = sumR / sumW;
                const float avgG = sumG / sumW;
                const float avgB = sumB / sumW;

                for (int col = 0; col < 2; col++) {
                    const std::array<float, 3> bg = col == 0 ? std::array<float, 3>{104.f, 164.f, 184.f}
                                                             : std::array<float, 3>{152.f, 196.f, 208.f};
                    const auto target = static_cast<std::size_t>(54 + (dstY * sheetW + col * boxSize + dstX) * 4);
                    bytes[target] = RoundByte(avgB * alpha + bg[2] * (1.f - alpha));
                    bytes[target + 1] = RoundByte(avgG * alpha + bg[1] * (1.f - alpha));
                    bytes[target + 2] = RoundByte(avgR * alpha + bg[0] * (1.f - alpha));
                    bytes[target + 3] = 255;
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

Json WallpaperFlatPreview(const IffFile& walls, const IffFile& patternFile, std::uint16_t patternSpriteId, const std::string& session) {
    try {
        constexpr int srcW = SourceWidth, boxW = 160, boxH = 119;
        const auto srcRgb = BuildFlatWall64x120(walls, patternFile, patternSpriteId);
        if (!srcRgb) return Json();

        auto bytes = CatalogBitmap::Keyed(boxW, boxH);
        constexpr int dstX0 = (boxW - srcW) / 2;
        for (int dy = 0; dy < boxH; dy++)
            for (int sx = 0; sx < srcW; sx++) {
                const Rgb& p = (*srcRgb)[dy * srcW + sx];
                if (!p.Opaque) continue;
                const auto target = static_cast<std::size_t>(54 + (dy * boxW + dstX0 + sx) * 4);
                bytes[target] = p.B;
                bytes[target + 1] = p.G;
                bytes[target + 2] = p.R;
                bytes[target + 3] = 255;
            }

        return CatalogBitmap::StoreIfBitmap(bytes, 1, session);
    } catch (const Base::IOException&) {
    } catch (const Base::InvalidDataException&) {
    } catch (const ResourceFormatException&) {
    } catch (const Base::OverflowException&) {
    }
    return Json();
}

// The description of a wallpaper reused as foundation siding: only its first paragraph.
std::string FirstParagraph(const std::string& description) {
    std::string text;
    for (std::size_t i = 0; i < description.size(); i++) {
        if (description[i] != '\r') {
            text += description[i];
            continue;
        }
        text += '\n';
        if (i + 1 < description.size() && description[i + 1] == '\n') i++;
    }
    text.resize(std::min(text.size(), text.find("\n\n")));
    const auto trimmed = Base::Trim(text);
    if (trimmed.empty()) return "";
    return text.substr(0, static_cast<std::size_t>(trimmed.data() - text.data()) + trimmed.size());
}

}  // namespace

Json WallCatalogPage::Page(const std::string& game, std::uint8_t language, int offset, int count, const std::string& session,
                           bool foundation) {
    if (offset < 0 || offset > 1'000'000 || count < 1 || count > 64) throw Base::ArgumentException("Invalid native wallpaper catalog page");
    const auto opened = OpenWallStrings(game, language);
    const auto& walls = opened.Walls;
    const auto& stringTable = *opened.Strings;
    std::vector<Item> items;
    if (walls) {
        for (int pattern = 1; pattern <= opened.Patterns; pattern++) {
            const auto spriteId = static_cast<std::uint16_t>(1792 + pattern);
            if (walls->Find(ResourceType::Spr1, spriteId) == nullptr) continue;
            const int at = (pattern - 1) * 3;
            const int price = BasePrice(stringTable, at, language);
            items.push_back({pattern, stringTable.GetString(at + 1, language), stringTable.GetString(at + 2, language), price, "global",
                             walls, spriteId, static_cast<std::uint16_t>(512 + pattern)});
        }
    }
    ForEachWallpaper(game, [&](const auto& entry) {
        const auto iff = entry.Open();
        const std::uint16_t spriteId = iff->Find(ResourceType::Spr1, 1793) != nullptr   ? 1793
                                       : iff->Find(ResourceType::Spr1, 2049) != nullptr ? 2049
                                       : iff->Find(ResourceType::Spr1, 1) != nullptr    ? 1
                                                                                        : 0;
        if (spriteId == 0) return;
        const auto text = ReadDynamicStrings(*iff, entry.FileName, language);
        items.push_back({entry.PatternId, text.Name, text.Description, text.Price, entry.FileName, iff, spriteId, std::nullopt});
    });
    if (foundation) {
        for (auto& item : items) {
            item.Price = SimsEngine::World::FoundationTool::TilePrice;
            item.Description = FirstParagraph(item.Description);
        }
    }
    std::stable_sort(items.begin(), items.end(),
                     [](const Item& a, const Item& b) { return a.Price != b.Price ? a.Price < b.Price : a.Id < b.Id; });
    Json page = Json::Array();
    for (std::size_t i = static_cast<std::size_t>(offset); i < items.size() && i < static_cast<std::size_t>(offset) + count; i++) {
        const auto& item = items[i];
        const auto key = "w/" + item.File + "/" + std::to_string(item.Id);  // foundation sides show the same pictures
        const auto icon = CatalogPictures::Get(game, key + "i", [&] {
            Json made;
            if (item.BmpChunkId && walls) {
                if (const auto* bmp = walls->Find(ResourceType::Parse("BMP_"), *item.BmpChunkId))
                    made = CatalogBitmap::StoreIfBitmap(bmp->Data().ToArray(), 2, session);
            }
            if (made.IsNull() && walls) made = WallThumbnailIcon(*walls, *item.ArtFile, item.PatternSpriteId, session);
            return made;
        });
        const auto preview = CatalogPictures::Get(game, key + "p", [&] {
            return walls ? WallpaperFlatPreview(*walls, *item.ArtFile, item.PatternSpriteId, session) : Json();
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
                         {"kind", foundation ? "foundation" : "wall"},
                         {"offset", offset},
                         {"total", static_cast<int>(items.size())},
                         {"items", std::move(page)}});
}

Json WallCatalogPage::All(const std::string& game, std::uint8_t language) {
    const auto opened = OpenWallStrings(game, language);
    const auto& stringTable = *opened.Strings;
    struct Row {
        int Id;
        std::string File, Name;
        int Price;
    };
    std::vector<Row> items;
    if (opened.Walls) {
        for (int pattern = 1; pattern <= opened.Patterns; pattern++) {
            if (opened.Walls->Find(ResourceType::Spr1, static_cast<std::uint16_t>(1792 + pattern)) == nullptr) continue;
            const int at = (pattern - 1) * 3;
            const int price = BasePrice(stringTable, at, language);
            items.push_back({pattern, "global", stringTable.GetString(at + 1, language), price});
        }
    }
    ForEachWallpaper(game, [&](const auto& entry) {
        const auto iff = entry.Open();
        if (iff->Find(ResourceType::Spr1, 1793) == nullptr && iff->Find(ResourceType::Spr1, 2049) == nullptr &&
            iff->Find(ResourceType::Spr1, 1) == nullptr)
            return;
        const auto text = ReadDynamicStrings(*iff, entry.FileName, language);
        items.push_back({entry.PatternId, entry.FileName, text.Name, text.Price});
    });
    std::stable_sort(items.begin(), items.end(), [](const Row& a, const Row& b) { return a.Id < b.Id; });
    Json array = Json::Array();
    for (const auto& item : items)
        array.Add(Json::Object({{"id", item.Id}, {"file", item.File}, {"name", item.Name}, {"price", item.Price}}));
    return array;
}

Json WallCatalogPage::WallSegmentPreview(const IffFile& walls, const IffFile& patternFile, std::uint16_t style,
                                         std::uint16_t patternSpriteId, const std::string& session) {
    try {
        const auto* patternChunk = patternFile.Find(ResourceType::Spr1, patternSpriteId);
        const auto maskId = SceneExporter::WallMaskId(style, /*down=*/false, /*zoom=*/1);
        const auto* maskChunk = walls.Find(ResourceType::Spr1, maskId);
        if (patternChunk == nullptr || maskChunk == nullptr) return Json();
        const auto patternSprite = Sprite::Read(patternFile, *patternChunk);
        const auto maskSprite = Sprite::Read(walls, *maskChunk);
        const auto* paletteChunk = PatternPalette(patternFile, patternSprite.PaletteId());
        if (paletteChunk == nullptr || patternSprite.Frames().size() < 2 || maskSprite.Frames().size() < 2) return Json();
        const auto palette = Palette::Read(patternFile, *paletteChunk);
        const auto& colors = palette.Colors();

        constexpr int boxW = 160, boxH = 119;
        const int anchorX = boxW / 2;
        const int baseY = (boxH * 3) / 4;
        const int anchorY = style == 2 || style == 13 || style == 14 ? baseY - 16 : style == 12 ? baseY - 2 : baseY + 14;
        const int bottomY = anchorY + 16;
        const int faceLeftX = anchorX - 16;

        auto bytes = CatalogBitmap::Keyed(boxW, boxH);

        const auto blit = [&](const IndexedFrame& art, const IndexedFrame& mask, int dstX0, int dstY0, int clipX0, int clipWidth) {
            for (int sy = 0; sy < art.Height; sy++) {
                const int dy = dstY0 + sy;
                if (dy < 0 || dy >= boxH) continue;
                const int my = sy * mask.Height / art.Height;
                for (int sx = clipX0; sx < clipX0 + clipWidth && sx < art.Width; sx++) {
                    const int dx = dstX0 + (sx - clipX0);
                    if (dx < 0 || dx >= boxW) continue;
                    const auto idx = static_cast<std::size_t>(sy * art.Width + sx);
                    const int mx = sx * mask.Width / art.Width;
                    if (!art.Opaque.at(idx) || !mask.Opaque.at(static_cast<std::size_t>(my * mask.Width + mx)) ||
                        art.Indices.at(idx) >= colors.size())
                        continue;
                    const auto& color = colors[art.Indices[idx]];
                    const auto target = static_cast<std::size_t>(54 + (dy * boxW + dx) * 4);
                    bytes[target] = color.Blue;
                    bytes[target + 1] = color.Green;
                    bytes[target + 2] = color.Red;
                    bytes[target + 3] = 255;
                }
            }
        };

        const auto& faceArt = patternSprite.Frames()[1];
        const auto& faceMask = maskSprite.Frames()[1];
        const int faceTopY = bottomY - faceArt.Height;
        if (style == 1) {
            const auto& capArt = patternSprite.Frames()[0];
            const auto& capMask = maskSprite.Frames()[0];
            blit(capArt, capMask, faceLeftX - 6, bottomY - capArt.Height, 0, 6);
        }
        blit(faceArt, faceMask, faceLeftX, faceTopY, 0, faceArt.Width);

        return CatalogBitmap::StoreIfBitmap(bytes, 1, session);
    } catch (const Base::IOException&) {
    } catch (const Base::InvalidDataException&) {
    } catch (const ResourceFormatException&) {
    } catch (const Base::OverflowException&) {
    }
    return Json();
}

}  // namespace SimsSimulation
