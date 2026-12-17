// E2E/SimulationBuildSaveE2ETests.cs: the save cases.
#include <doctest.h>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "SimsEngine.Tests/SaveTestSupport.hpp"

using namespace SimsEngine::Tests;
using Json = Base::Json;

TEST_SUITE("SimulationBuildSaveE2ETests") {

TEST_CASE("T2_F20_04_SaveFailurePreservesExistingSaveAndBackups") {
    const auto game = LocateSaveGame();
    if (!game) return;
    const IsolatedProfile profile(*game, {5});
    SaveServer server(*game, profile, 5);
    const auto save = [&] { return server.Ok(Json::Object({{"op", "save"}, {"slot", "protect"}})); };
    const auto backups = [&] {
        const auto response = server.Send(Json::Object({{"op", "saveBackups"}, {"slot", "protect"}}));
        std::vector<std::string> names;
        for (const auto& name : response["result"]["backups"].Items()) names.push_back(name.GetString());
        return names;
    };

    REQUIRE(save());
    REQUIRE(save());
    const auto before = backups();
    REQUIRE_FALSE(before.empty());

    const auto saves = profile.Profile / "Saves";
#ifndef _WIN32
    if (geteuid() != 0) {
        namespace fs = std::filesystem;
        const auto mode = fs::status(saves).permissions();
        fs::permissions(saves, fs::perms::owner_read | fs::perms::owner_exec);
        const bool saved = save();
        fs::permissions(saves, mode);
        CHECK_FALSE(saved);
    }
#endif

    const auto after = backups();
    CHECK(std::find(after.begin(), after.end(), before[0]) != after.end());

    CHECK(server.Ok(Json::Object({{"op", "restoreBackup"}, {"slot", "protect"}, {"backup", before[0]}})));
    CHECK(server.Ok(Json::Object({{"op", "load"}, {"slot", "protect"}})));
}

}
