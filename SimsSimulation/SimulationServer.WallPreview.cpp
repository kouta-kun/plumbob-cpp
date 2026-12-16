#include "SimsSimulation/SimulationServer.hpp"

#include "Base/Exceptions.hpp"
#include "SimsEngine/World/LotFloors.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/LotPool.hpp"
#include "SimsEngine/World/LotTerrain.hpp"
#include "SimsEngine/World/LotTiles.hpp"
#include "SimsEngine/World/LotWalls.hpp"
#include "SimsEngine/World/LotWater.hpp"
#include "SimsEngine/World/WallTool.hpp"
#include "SimsSimulation/ServerRequest.hpp"

namespace SimsSimulation {

using namespace SimsEngine::World;
using Base::Json;

SimulationServer::FilePointer SimulationServer::ExportedLot() {
    if (wallPreview && wallPreview->Base == lot) return wallPreview->Lot;
    if (roofPreview && roofPreview->Base == lot) return roofPreview->Lot;
    if (lot) {
        if (const auto selected = SelectionLot(lot)) return selected;
    }
    return lot;
}

Json SimulationServer::WallPreview(const Json& request) {
    if (world == nullptr || !lot) throw Base::InvalidOperationException("There is no loaded native lot.");
    auto& current = *world;
    const auto currentLot = lot;
    const auto previousExists = wallPreview.has_value();
    const auto previousIsCurrent = wallPreview && wallPreview->Base == currentLot;
    const auto reply = [](bool previewChanged) {
        return Json::Object({{"applied", true}, {"previewChanged", previewChanged}});
    };
    const auto* preview = request.Find("preview");
    if (preview == nullptr || !preview->IsObject()) {
        wallPreview.reset();
        return reply(previousExists);
    }

    const auto number = [](const Json& source, const char* name) {
        const auto* value = source.Find(name);
        const auto parsed = value != nullptr && value->IsNumber() ? value->TryInt32() : std::nullopt;
        if (!parsed) throw Base::ArgumentException(std::string("Wall preview ") + name + " must be an integer");
        return *parsed;
    };
    const auto level = number(*preview, "level");
    const auto buildable = BuildableStories();
    if (!LevelExists(level, buildable))
        throw Base::ArgumentException("level must be between 1 and " + std::to_string(buildable));
    const auto* path = preview->Find("segments");
    if (path == nullptr || !path->IsArray() || path->Items().size() > 128)
        throw Base::ArgumentException("Wall preview must contain at most 128 segments");

    const auto key = std::to_string(level) + ":" + path->ToString();
    if (previousIsCurrent && wallPreview->Key == key) return reply(false);

    auto walls = LotWalls::Read(*currentLot, level);
    const auto terrain = LotTerrain::Read(*currentLot);
    if (!wallCatalogCache) wallCatalogCache = std::make_unique<WallCatalog>(WallCatalog::Open(game, language));
    UnconstrainedFamilyBudget funds;
    const auto pool = LotPool::Read(*currentLot);
    const auto tiles = EffectiveLotTiles(*currentLot, &current);
    const auto water = LotWater::Read(*currentLot);
    auto floors = LotFloors::Read(*currentLot, level);
    WallTool tool(current, walls, terrain, *wallCatalogCache, funds, &pool, &tiles, &water, &floors);
    tool.Scaffold = true;
    std::optional<LotFoundation> foundation;
    if (level == 1) {
        foundation = LotFoundation::Read(*currentLot);
        tool.Foundation = &*foundation;
    }
    auto placed = 0;
    for (const auto& segment : path->Items()) {
        const auto* actionValue = segment.IsObject() ? segment.Find("command") : nullptr;
        if (actionValue == nullptr) throw Base::ArgumentException("Wall preview segment is invalid");
        const auto action = actionValue->IsNull() ? std::string() : actionValue->GetString();
        if (action != "WALL_LINE" && action != "WALL_RECT")
            throw Base::ArgumentException("Wall preview action is invalid");
        const auto style = number(segment, "style");
        const auto pattern = number(segment, "pattern");
        const auto x = number(segment, "x");
        const auto y = number(segment, "y");
        const auto x2 = number(segment, "x2");
        const auto y2 = number(segment, "y2");
        placed += action == "WALL_RECT" ? tool.Rectangle(x, y, x2, y2, style, pattern)
                                        : tool.Line(x, y, x2, y2, style, pattern, false);
    }

    if (placed == 0) {
        wallPreview.reset();
        auto result = reply(previousIsCurrent);
        result.Set("error", tool.Error());
        return result;
    }

    wallPreview = WallPreviewCache{currentLot, std::make_shared<SimsEngine::Formats::IffFile>(walls.WriteTo(*currentLot)), key};
    auto result = reply(true);
    result.Set("error", tool.Error());
    return result;
}

}  // namespace SimsSimulation
