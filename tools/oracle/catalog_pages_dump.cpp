// The C++ half of CatalogPagesDump.cs.
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

#include "Base/Exceptions.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsSimulation/FloorCatalogPage.hpp"
#include "SimsSimulation/ObjectCatalog.hpp"
#include "SimsSimulation/SpecialBuildCatalogPage.hpp"
#include "SimsSimulation/WallCatalogPage.hpp"

using namespace SimsEngine;
using namespace SimsSimulation;
using Base::Json;

void DumpCatalogPages(const std::string& game, const std::string& session) {
    const auto registry = Content::ObjectRegistry::Scan(game, (std::filesystem::path(game) / "UserData" / "Characters").string());
    const auto out = [](const std::string& key, const std::function<Json()>& page) {
        std::string text;
        try {
            text = page().ToString();
        } catch (const Base::ArgumentException&) {
            text = "argument-error";
        } catch (const Base::InvalidDataException&) {
            text = "data-error";
        }
        std::printf("%s %s\n", key.c_str(), text.c_str());
    };

    out("objects", [&] { return ObjectCatalog::All(*registry, 1); });
    out("walls", [&] { return WallCatalogPage::All(game, 1); });
    out("floors", [&] { return FloorCatalogPage::All(game, 1); });
    for (int lotNumber = 0; lotNumber <= 5; lotNumber++) {
        const auto lot = static_cast<CatalogLotType>(lotNumber);
        const auto n = std::to_string(lotNumber);
        out("plugin " + n, [&] {
            Json array = Json::Array();
            for (const auto& p : ObjectCatalog::BuildPluginCatalogObjects(*registry, 1, lot, game))
                array.Add(Json::Array({p.Guid, p.Name, p.SourcePath, p.Price, p.CategoryMask, p.RoomMask, Json(p.IsCustomContent)}));
            return array;
        });
        const bool residential = lot == CatalogLotType::Residential;
        const auto walk = [&](const std::string& key, int category, std::optional<int> room, std::optional<int> subsort) {
            for (int offset = 0; offset < 2000; offset += 64) {
                const auto page = ObjectCatalog::Page(*registry, 1, category, offset, 64, session, room, subsort, game, lot);
                std::printf("%s %d %s\n", key.c_str(), offset, page.ToString().c_str());
                if (!residential || room || subsort || offset + 64 >= *page["total"].TryInt32()) break;
            }
        };
        for (int category = 0; category <= 12; category++) walk("page " + n + " " + std::to_string(category), category, {}, {});
        for (int room = 0; room < 8; room++) walk("room " + n + " " + std::to_string(room), -1, room, {});
        for (int subsort = 0; subsort < 8; subsort++) walk("sub " + n + " " + std::to_string(subsort), residential ? 2 : -1, {}, subsort);
    }
    out("bad1", [&] { return ObjectCatalog::Page(*registry, 1, -1, 0, 64, session); });
    out("bad2", [&] { return ObjectCatalog::Page(*registry, 1, 2, 0, 65, session); });
    std::vector<std::uint32_t> all;
    for (const auto& [guid, entry] : registry->ByGuid()) all.push_back(entry->Guid());
    std::sort(all.begin(), all.end());
    std::unordered_set<std::uint32_t> hidden;
    std::vector<std::uint32_t> guids;
    for (std::size_t i = 0; i < all.size(); i++) {
        if (i % 3 == 0) hidden.insert(all[i]);
        if (i % 41 == 0) guids.push_back(all[i]);
    }
    out("hidden", [&] {
        return ObjectCatalog::Page(*registry, 1, 1, 0, 64, session, {}, {}, game, CatalogLotType::Residential, &hidden);
    });
    for (int offset = 0; offset < 128; offset += 64)
        out("guids " + std::to_string(offset), [&] { return ObjectCatalog::PageByGuids(*registry, 1, guids, offset, 64, session, game); });
    for (int offset = 0; offset < 640; offset += 64) {
        const auto n = std::to_string(offset);
        out("wall " + n, [&] { return WallCatalogPage::Page(game, 1, offset, 64, session); });
        out("foundation " + n, [&] { return WallCatalogPage::Page(game, 1, offset, 64, session, true); });
        out("floor " + n, [&] { return FloorCatalogPage::Page(game, 1, offset, 64, session); });
    }
    for (int offset = 0; offset < 128; offset += 64) {
        const auto n = std::to_string(offset);
        out("water " + n, [&] { return FloorCatalogPage::WaterPage(game, *registry, 1, offset, 64, session); });
        out("wallstyle " + n, [&] { return SpecialBuildCatalogPage::WallStyles(game, *registry, 1, offset, 64, session); });
        out("roof " + n, [&] { return SpecialBuildCatalogPage::Roofs(game, offset, 64, session); });
    }
    for (const auto& mode : SpecialBuildCatalogPage::FoundationModes) std::printf("mode %s|%s|%d\n", mode.Name, mode.Description, mode.Price);
    for (const auto& height : SpecialBuildCatalogPage::FoundationHeights) std::printf("height %s|%s\n", height.Name, height.Description);
    std::vector<std::string> files;
    for (const auto& entry : std::filesystem::directory_iterator(session)) files.push_back(entry.path().filename().string());
    std::sort(files.begin(), files.end());
    for (const auto& file : files)
        std::printf("file %s %ju\n", file.c_str(), static_cast<std::uintmax_t>(std::filesystem::file_size(std::filesystem::path(session) / file)));
}
