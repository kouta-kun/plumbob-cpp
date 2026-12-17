#pragma once

// What the save tests share: an isolated profile copied from the game, and a server that answers in memory. The game
// is only read. Tests that need it read SIMS_GAME_DIR and pass without it.
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "Base/File.hpp"
#include "Base/Json.hpp"
#include "Base/Sha256.hpp"
#include "SimsEngine.Tests/TestSupport.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/SimulationServer.hpp"

namespace SimsEngine::Tests {

inline std::optional<std::filesystem::path> LocateSaveGame() {
    const char* game = std::getenv("SIMS_GAME_DIR");
    if (game == nullptr || !std::filesystem::is_directory(std::filesystem::path(game) / "UserData")) return std::nullopt;
    return std::filesystem::path(game);
}

struct IsolatedProfile {
    TempDirectory Temp{"sims-save-integrity-"};
    std::filesystem::path Profile, UserData, Session;
    int Previous = SimsSimulation::Neighborhoods::Current();

    IsolatedProfile(const std::filesystem::path& game, const std::vector<int>& houses) {
        namespace fs = std::filesystem;
        SimsSimulation::Neighborhoods::SetCurrent(1);
        Profile = Temp.Path / "runtime" / "profiles" / "player";
        UserData = Profile / "UserData";
        Session = Temp.Path / "runtime" / "sessions" / "s1";
        fs::create_directories(UserData / "Houses");
        fs::create_directories(UserData / "Characters");
        fs::create_directories(Session);

        const auto source = fs::is_directory(game / "TemplateUserData" / "UserData") ? game / "TemplateUserData" / "UserData"
                                                                                    : game / "UserData";
        const auto copy = [](const fs::path& from, const fs::path& to) {
            fs::copy_file(from, to, fs::copy_options::overwrite_existing);
            fs::permissions(to, fs::perms::owner_write, fs::perm_options::add);
        };
        for (const char* name : {"Neighborhood.iff", "LotLocations.iff", "LotZoning.iff", "StreetNames.iff"}) {
            auto file = source / name;
            if (!fs::exists(file)) file = game / "UserData" / name;
            if (fs::exists(file)) copy(file, UserData / name);
        }
        for (const auto& entry : fs::directory_iterator(source / "Characters"))
            if (entry.path().extension() == ".iff") copy(entry.path(), UserData / "Characters" / entry.path().filename());
        for (const int house : houses) {
            char name[32];
            std::snprintf(name, sizeof name, "House%02d.iff", house);
            for (const auto& folder : {source / "Houses", game / "UserData" / "Houses", game / "TemplateDowntown" / "Houses",
                                       game / "TemplateCommunity" / "Houses", game / "TemplateVacation" / "Houses"}) {
                if (!fs::exists(folder / name)) continue;
                copy(folder / name, UserData / "Houses" / name);
                break;
            }
        }
    }
    ~IsolatedProfile() { SimsSimulation::Neighborhoods::SetCurrent(Previous); }
};

struct SaveServer {
    std::ostringstream Output;
    std::unique_ptr<SimsSimulation::SimulationServer> Server;

    SaveServer(const std::filesystem::path& game, const IsolatedProfile& profile, int house)
        : Server(SimsSimulation::SimulationServer::Load(game.string(), profile.Session.string(), profile.Profile.string(),
                                                        static_cast<std::int16_t>(house), Output)) {
        Drain();
    }
    SimsSimulation::SimulationServer::World& World() { return *Server->CurrentWorld(); }
    std::vector<Base::Json> Drain() {
        std::vector<Base::Json> events;
        std::istringstream lines(Output.str());
        Output.str({});
        for (std::string line; std::getline(lines, line);)
            if (!line.empty()) events.push_back(Base::Json::Parse(line));
        return events;
    }
    // Sends a request (its id is added) and returns the response.
    Base::Json Send(Base::Json request) {
        request.Set("id", "test");
        Server->Handle(request.ToString());
        for (auto& event : Drain()) {
            const auto* type = event.Find("type");
            const auto* id = event.Find("id");
            if (type && type->TryString() == "response" && id && id->TryString() == "test") return event;
        }
        return Base::Json();
    }
    bool Ok(Base::Json request) {
        const auto response = Send(std::move(request));
        const auto* ok = response.Find("ok");
        return ok && ok->kind() == Base::Json::Kind::True;
    }
};

inline std::map<std::string, std::string> SnapshotDirectoryHashes(const std::filesystem::path& directory) {
    std::map<std::string, std::string> map;
    if (!std::filesystem::is_directory(directory)) return map;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(directory)) {
        if (!entry.is_regular_file()) continue;
        const auto bytes = Base::ReadAllBytes(entry.path().string());
        const auto digest = Base::Sha256::Hash(bytes);
        map[std::filesystem::relative(entry.path(), directory).generic_string()] =
            std::string(digest.begin(), digest.end());
    }
    return map;
}

}  // namespace SimsEngine::Tests
