#include "tools/index/pictures.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <tuple>
#include <vector>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/PaletteImage.hpp"
#include "Base/Path.hpp"
#include "Base/Zlib.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSimulation/CatalogPictures.hpp"
#include "SimsSimulation/FloorCatalogPage.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"
#include "SimsSimulation/SpecialBuildCatalogPage.hpp"
#include "SimsSimulation/WallCatalogPage.hpp"

namespace Pictures = SimsSimulation::CatalogPictures;
namespace Binary = Base::BinaryPrimitives;
using Base::Json;
using SimsSimulation::ObjectCatalog;

namespace {

// The picture as the file holds it: decoded as the client decodes the bitmap, then deflated.
Base::Bytes Encode(const Base::Bytes& bitmap, int columns) {
    const SimsSDL::SimsBitmap decoded(bitmap);
    const auto& rgba = decoded.Rgba();
    auto indexed = Base::PaletteImage::Pack(rgba.data(), rgba.size() / 4);
    const auto deflated = Base::ZlibCompress(indexed ? *indexed : rgba, 9);
    Base::Bytes out(Pictures::PictureHeaderSize);
    const std::span<std::uint8_t> header(out);
    Binary::WriteInt16LittleEndian(header, static_cast<std::int16_t>(decoded.Width()));
    Binary::WriteInt16LittleEndian(header.subspan(2), static_cast<std::int16_t>(decoded.Height()));
    out[4] = static_cast<std::uint8_t>(columns);
    out[5] = (decoded.HasAlpha() ? Pictures::HasAlpha : 0) | (indexed ? Pictures::Palettized : 0);
    Binary::WriteInt32LittleEndian(header.subspan(8), static_cast<std::int32_t>(deflated.size()));
    out.insert(out.end(), deflated.begin(), deflated.end());
    return out;
}

// Every page of one kind of the build catalog. A page that cannot be made is left to the game.
void EveryPage(const char* kind, const std::function<Json(int offset)>& page) {
    try {
        for (int offset = 0, total = 1; offset < total; offset += 64) {
            const Json made = page(offset);
            total = *made["total"].TryInt32();
        }
    } catch (const Base::Exception& error) {
        std::fprintf(stderr, "sims_index: %s pictures: %s\n", kind, error.what());
    }
}

}  // namespace

void WriteCatalogPictures(const SimsEngine::Content::ObjectRegistry& registry, const std::string& game,
                          const std::string& session, const std::string& path) {
    Base::Bytes pictures;
    std::map<std::string, std::uint32_t> made;  // the session's file name to the picture's place
    std::map<std::uint64_t, std::pair<std::string, std::uint32_t>> records;
    int palettized = 0;
    Pictures::Record([&](const std::string& key, const Json& reference) {
        std::uint32_t place = 0;  // one past its offset in `pictures`; 0 for no picture
        if (!reference.IsNull()) {
            const auto& file = reference["file"].GetString();
            auto [found, added] = made.try_emplace(file, static_cast<std::uint32_t>(pictures.size() + 1));
            if (added) {
                const auto bytes = Base::ReadAllBytes(Base::Path::Combine(session, file));
                const auto encoded = Encode(bytes, *reference["columns"].TryInt32());
                palettized += (encoded[5] & Pictures::Palettized) != 0;
                pictures.insert(pictures.end(), encoded.begin(), encoded.end());
            }
            place = found->second;
        }
        const auto [record, added] = records.try_emplace(Pictures::Hash(key), key, place);
        if (!added && record->second.first != key)
            throw Base::InvalidOperationException("two catalog pictures' keys have one hash");
    });

    // The objects in the order the buy pages show them, so that a page's pictures lie together.
    std::vector<std::tuple<bool, int, int, std::string, std::uint32_t>> order;
    for (const auto& [guid, entry] : registry.ByGuid()) {
        try {
            const auto item = ObjectCatalog::TryGetEntry(entry, 1);
            order.emplace_back(!item, item ? std::countr_zero(static_cast<std::uint32_t>(item->Categories)) : 0,
                               item ? item->Price : 0, item ? item->Name : std::string(), guid);
        } catch (const Base::Exception&) {
            order.emplace_back(true, 0, 0, std::string(), guid);
        }
    }
    std::sort(order.begin(), order.end());
    // Every object, not only those the catalog sells: the panel that sells an object shows its picture too.
    int failed = 0;
    for (const auto& ordered : order) {
        const auto entry = registry.Find(std::get<4>(ordered));
        if (!entry) continue;
        for (const bool preview : {false, true}) {
            try {
                ObjectCatalog::PagePicture(*entry, preview, session, game);
            } catch (const Base::Exception&) {
                failed++;  // made, or failed, in the game
            }
        }
    }
    EveryPage("floor", [&](int offset) { return SimsSimulation::FloorCatalogPage::Page(game, 1, offset, 64, session); });
    EveryPage("water", [&](int offset) {
        return SimsSimulation::FloorCatalogPage::WaterPage(game, registry, 1, offset, 64, session);
    });
    EveryPage("wall", [&](int offset) {
        return SimsSimulation::WallCatalogPage::Page(game, 1, offset, 64, session, false);
    });
    EveryPage("wall style", [&](int offset) {
        return SimsSimulation::SpecialBuildCatalogPage::WallStyles(game, registry, 1, offset, 64, session);
    });
    EveryPage("roof", [&](int offset) {
        return SimsSimulation::SpecialBuildCatalogPage::Roofs(game, offset, 64, session);
    });
    Pictures::Record(nullptr);
    std::filesystem::remove_all(session);

    const auto start = Pictures::HeaderSize + records.size() * Pictures::RecordSize;
    Base::Bytes out(start);
    std::copy(Pictures::Magic.begin(), Pictures::Magic.end(), out.begin());
    const std::span<std::uint8_t> data(out);
    Binary::WriteInt32LittleEndian(data.subspan(4), static_cast<std::int32_t>(records.size()));
    std::size_t at = Pictures::HeaderSize;
    for (const auto& [hash, record] : records) {
        const std::uint32_t offset = record.second ? static_cast<std::uint32_t>(start + record.second - 1) : 0;
        Binary::WriteInt32LittleEndian(data.subspan(at), static_cast<std::int32_t>(hash));
        Binary::WriteInt32LittleEndian(data.subspan(at + 4), static_cast<std::int32_t>(hash >> 32));
        Binary::WriteInt32LittleEndian(data.subspan(at + 8), static_cast<std::int32_t>(offset));
        at += Pictures::RecordSize;
    }
    out.insert(out.end(), pictures.begin(), pictures.end());
    Base::WriteAllBytes(path, out);
    std::printf("%s: %zu KB (%zu keys, %zu pictures, %d of them of 256 colours or fewer; %d not made)\n",
                std::string(Pictures::FileName).c_str(), out.size() / 1024, records.size(), made.size(), palettized,
                failed);
}
