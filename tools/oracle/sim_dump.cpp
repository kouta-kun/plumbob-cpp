// Loads saved houses into the simulation, ticks them, and prints state digests. Mirrors SimDump.cs.
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "SimsEngine/Content/GlobalLibrary.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/SavedLotObjectLoader.hpp"
#include "SimsEngine/Simulation/SimulationWorld.hpp"
#include "SimsEngine/Simulation/TreeRunner.hpp"
#include "SimsEngine/Simulation/WorldEntities.hpp"
#include "SimsEngine/World/LotFoundation.hpp"
#include "SimsEngine/World/RoomMap.hpp"

using namespace SimsEngine;
using namespace SimsEngine::Simulation;

namespace {

constexpr std::uint64_t Offset = 14695981039346656037ULL;

std::uint64_t Fnv(std::uint64_t hash, std::uint64_t value) {
    for (int i = 0; i < 8; i++) hash = (hash ^ ((value >> (8 * i)) & 0xFF)) * 1099511628211ULL;
    return hash;
}

std::uint64_t Shorts(const std::vector<std::int16_t>& values) {
    auto hash = Offset;
    for (const auto value : values) hash = Fnv(hash, static_cast<std::uint16_t>(value));
    return hash;
}

std::uint64_t Floats(const std::vector<float>& values) {
    auto hash = Offset;
    for (const auto value : values) hash = Fnv(hash, std::bit_cast<std::uint32_t>(value));
    return hash;
}

std::uint64_t Text(const std::string& value) {
    auto hash = Offset;
    for (const auto b : value) hash = (hash ^ static_cast<std::uint8_t>(b)) * 1099511628211ULL;
    return hash;
}

std::string Hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof text, "%llx", static_cast<unsigned long long>(value));
    return text;
}

void State(const std::string& stage, SimulationWorld& world) {
    auto all = Offset;
    std::vector<std::string> lines;
    for (auto* item : world.WalkOrder) {
        std::string line = "o " + std::to_string(item->Id) + " " +
                           std::to_string(item->TypeRecord ? item->TypeRecord->Key : 0) + " " +
                           std::to_string(item->Position.X) + " " + std::to_string(item->Position.Y) + " " +
                           std::to_string(item->Position.Height) + " " +
                           std::to_string((*item)[ObjectData::Direction]) + " " +
                           std::to_string((*item)[ObjectData::Hidden]) + " " + Hex(Shorts(item->Attributes)) + " " +
                           Hex(Shorts(item->Data)) + " " + Hex(Shorts(item->Temporaries));
        if (auto* person = dynamic_cast<XPerson*>(item))
            line += " p " + Hex(Shorts(person->PersonData)) + " " + Hex(Floats(person->Motives));
        if (const char* full = std::getenv("SIM_FULL"); full && std::string(full) == "1") {
            const auto join = [](const auto& values) {
                std::string text;
                for (std::size_t i = 0; i < values.size(); i++)
                    text += (i ? "," : "") + std::to_string(values[i]);
                return text;
            };
            line += " | A " + join(item->Attributes) + " | D " + join(item->Data) + " | T " + join(item->Temporaries);
            if (auto* person = dynamic_cast<XPerson*>(item)) {
                std::vector<std::int32_t> motives;
                for (const auto m : person->Motives) motives.push_back(std::bit_cast<std::int32_t>(m));
                line += " | P " + join(person->PersonData) + " | M " + join(motives);
            }
        }
        all = Fnv(all, Text(line));
        lines.push_back(std::move(line));
    }
    auto errors = Offset;
    for (const auto& error : world.ThreadErrors)
        errors = Fnv(Fnv(errors, static_cast<std::uint16_t>(error.ObjectId)), Text(error.Message));
    std::printf("%s objects %zu all %s globals %s clock %d %d %d %d random %u %u errors %zu %s\n", stage.c_str(),
                world.WalkOrder.size(), Hex(all).c_str(), Hex(Shorts(world.Globals)).c_str(),
                static_cast<int>(world.Clock.Ticks), static_cast<int>(world.Clock.Hour),
                static_cast<int>(world.Clock.Minute), static_cast<int>(world.Clock.Second), world.RandomState,
                world.ObjectManagerRandomState, world.ThreadErrors.size(), Hex(errors).c_str());
    for (const auto& line : lines) std::printf("%s %s\n", stage.c_str(), line.c_str());
}

void Probe(SimulationWorld* world_) {
    auto* world = world_;
    if (const char* probe = std::getenv("SIM_PROBE"); probe && *probe) {
        auto* who = dynamic_cast<XPerson*>(world->ObjectById(static_cast<std::int16_t>(std::atoi(probe))));
        const auto walk = world->WalkOrder;
        for (auto* item : walk) {
            if (!who || item->Id == who->Id || item->Position.Height != who->Position.Height) continue;
            const auto tree = SimulationWorld::FunctionTreeId(item, 5);
            std::string result = "-";
            if ((!item->TypeRecord || item->TypeRecord->ObjectType != 2) && tree != 0 && item->TypeRecord &&
                item->TypeRecord->BehaviorScope)
                result = TreeRunner::RunWithParameters(*world, item, item->TypeRecord->BehaviorScope, tree,
                                                       who->StackObjectKey(), {})
                             ? "True"
                             : "False";
            std::printf("probe %d %s type %s pen %d flags %d tree %d %s\n", item->Id,
                        item->TypeRecord ? std::to_string(item->TypeRecord->Key).c_str() : "",
                        item->TypeRecord ? std::to_string(item->TypeRecord->ObjectType).c_str() : "",
                        (*item)[ObjectData::RoutePenalty], (*item)[ObjectData::Flags], tree, result.c_str());
        }
    }
}

}  // namespace

void DumpSimState(const std::string& stage, SimulationWorld& world) { State(stage, world); }

void DumpSim(const std::string& game) {
    auto library = Content::GlobalLibrary::Open(game);
    const auto userData = std::filesystem::path(game) / "UserData";
    auto registry = Content::ObjectRegistry::Scan(game, (userData / "Characters").string());
    const auto neighborhood = Formats::IffFile::Open((userData / "Neighborhood.iff").string());
    std::vector<std::string> houses;
    for (const auto& entry : std::filesystem::directory_iterator(userData / "Houses")) {
        const auto name = entry.path().filename().string();
        if (name.size() > 9 && name.rfind("House", 0) == 0 && name.substr(name.size() - 4) == ".iff")
            houses.push_back(entry.path().string());
    }
    std::sort(houses.begin(), houses.end());
    for (const auto& path : houses) {
        const auto name = std::filesystem::path(path).filename().string();
        if (const char* only = std::getenv("SIM_HOUSE"); only && *only && name != only) continue;
        std::unique_ptr<SimulationWorld> world;
        try {
            const auto lot = Formats::IffFile::Open(path);
            world = SavedLotObjectLoader::Load(lot, registry, *library, 1, &neighborhood);
        } catch (const std::exception&) {
            std::printf("%s load-error\n", name.c_str());
            continue;
        }
        if (const char* id = std::getenv("SIM_TRACE"); id && *id) world->CaptureExecutionTrace = true;
        if (const char* id = std::getenv("SIM_TRACE"); id && *id) {
            for (const auto& [level, map] : world->LotRoomMaps) {
                int walls = 0;
                std::uint64_t h = Offset;
                for (int y = 0; y < map->Height; y++)
                    for (int x = 0; x < map->Width; x++)
                        if (const auto w = map->ExpandedWallAt(x, y)) {
                            walls++;
                            h = Fnv(h, w->UInt32At(0));
                            h = Fnv(h, static_cast<std::uint64_t>(y * 1000 + x));
                        }
                std::printf("map %d %dx%d walls %d %s foundation %s\n", level, map->Width, map->Height, walls,
                            Hex(h).c_str(),
                            world->LotFoundation ? (world->LotFoundation->Any() ? "True" : "False") : "");
            }
        }
        State(name + " t0", *world);
        const SimulationClockControl control{1, 1, 1};
        int done = 0;
        const char* ticksText = std::getenv("SIM_TICKS");
        const int ticks = ticksText && *ticksText ? std::atoi(ticksText) : 200;
        for (const int target : {30, ticks}) {
            try {
                for (; done < target; done++) {
                    if (done == 29) Probe(world.get());
                    world->AdvanceSimulationTick(control, 0, world->Clock.Ticks);
                    if (const char* id = std::getenv("SIM_TRACE"); id && *id) {
                        if (auto* traced = dynamic_cast<XPerson*>(world->ObjectById(static_cast<std::int16_t>(std::atoi(id))))) {
                            std::string text;
                            for (int i = 0; i < 70; i++) text += (i ? "," : "") + std::to_string(traced->PersonData[i]);
                            std::string temps;
                            for (std::size_t i = 0; i < traced->Temporaries.size(); i++)
                                temps += (i ? "," : "") + std::to_string(traced->Temporaries[i]);
                            std::printf("trace %d %d %d %d %s %s\n", done, traced->Position.X, traced->Position.Y,
                                        static_cast<int>(traced->Position.Height), text.c_str(), temps.c_str());
                        }
                    }
                }
            } catch (const std::exception&) {
                std::printf("%s tick-error %d\n", name.c_str(), done);
                break;
            }
            State(name + " t" + std::to_string(target), *world);
            if (const char* actor = std::getenv("SIM_TRACE"); actor && *actor)
                for (const auto& search : world->RouteSearchTrace)
                    if (search.ActorId == std::atoi(actor))
                        std::printf("search (%d, %d) (%d, %d) %d %d %d %s\n", search.StartTile.X, search.StartTile.Y,
                                    search.EndTile.X, search.EndTile.Y, search.VisitedTiles, search.RejectedPlacements,
                                    search.RejectedEdges, search.VisitedRooms.c_str());
            if (const char* actor = std::getenv("SIM_TRACE"); actor && *actor)
                for (const auto& route : world->NativeRouteTrace)
                    if (route.ActorId == std::atoi(actor))
                        std::printf("route %d %d %d %d %s %s\n", route.AnchorId, route.Destination.X,
                                    route.Destination.Y, static_cast<int>(route.Destination.Height),
                                    route.Phase.c_str(), route.Failure ? route.Failure->c_str() : "");
        }
    }
}
