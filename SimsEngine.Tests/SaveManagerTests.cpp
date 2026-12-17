// SaveManagerTests.cs, the neighborhood cases.
#include <doctest.h>

#ifdef SIMS_SDL_TESTS

#include <algorithm>
#include <filesystem>

#include "Base/File.hpp"
#include "Base/Json.hpp"
#include "SimsEngine.Tests/TestSupport.hpp"
#include "SimsSDL/Client/SaveManager.hpp"
#include "SimsSimulation/ProfileBootstrap.hpp"

using namespace SimsEngine::Tests;
using SimsSDL::SaveManager;
namespace fs = std::filesystem;

namespace {

Base::Bytes MinimalStrIff(std::uint16_t chunkId, const std::string& label) {
    Base::Bytes bytes(64);
    const std::string signature = "IFF FILE 2.5:TYPE FOLLOWED BY SIZE JAMIE DOORNBOS & MAXIS 1";
    std::copy_n(signature.begin(), std::min<std::size_t>(60, signature.size()), bytes.begin());
    Base::Bytes payload{0xFD, 0xFF, 0x01, 0x00};
    payload.insert(payload.end(), label.begin(), label.end());
    payload.push_back(0);
    const auto size = static_cast<std::uint32_t>(76 + payload.size());
    Base::Bytes chunk(76);
    const std::string type = "STR#";
    std::copy(type.begin(), type.end(), chunk.begin());
    for (int i = 0; i < 4; i++) chunk[4 + i] = static_cast<std::uint8_t>(size >> (24 - 8 * i));
    chunk[8] = static_cast<std::uint8_t>(chunkId >> 8);
    chunk[9] = static_cast<std::uint8_t>(chunkId);
    chunk[11] = 0x10;
    std::copy_n(label.begin(), std::min<std::size_t>(label.size(), 60), chunk.begin() + 12);
    bytes.insert(bytes.end(), chunk.begin(), chunk.end());
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    return bytes;
}

void WriteFile(const fs::path& path, const Base::Bytes& data) {
    fs::create_directories(path.parent_path());
    Base::WriteAllBytes(path.string(), data);
}

void SeedMinimalGameInstall(const fs::path& game) {
    WriteFile(game / "GameData" / "LotLocations.iff", MinimalStrIff(1, "base_layout"));
    WriteFile(game / "UserData" / "Neighborhood.iff", MinimalStrIff(1, "modified_game_userdata"));
    WriteFile(game / "UserData" / "LotLocations.iff", MinimalStrIff(1, "base_layout"));
    WriteFile(game / "UserData" / "StreetNames.iff", MinimalStrIff(2001, "short"));
    WriteFile(game / "UserData" / "Houses" / "House01.iff", MinimalStrIff(1, "house01_userdata"));

    WriteFile(game / "UserData2" / "Neighborhood.iff", MinimalStrIff(1, "userdata2_nbhd"));
    WriteFile(game / "UserData2" / "LotLocations.iff", MinimalStrIff(1, "base_layout"));
    WriteFile(game / "UserData2" / "StreetNames.iff", MinimalStrIff(2001, "short"));
    WriteFile(game / "UserData2" / "Houses" / "House01.iff", MinimalStrIff(1, "house01_n2"));
    WriteFile(game / "UserData2" / "Characters" / "User00000.iff", MinimalStrIff(1, "mashuga_char"));

    const auto templates = game / "TemplateUserData";
    WriteFile(templates / "Neighborhood.iff", MinimalStrIff(1, "pristine_empty_template"));
    WriteFile(templates / "LotLocations.iff", MinimalStrIff(1, "base_layout"));
    WriteFile(templates / "StreetNames.iff", MinimalStrIff(2001, "short"));
    WriteFile(templates / "Houses" / "House01.iff", MinimalStrIff(1, "pristine_empty_house01"));

    WriteFile(templates / "UserData" / "Neighborhood.iff", MinimalStrIff(1, "pristine_factory_nbhd1"));
    WriteFile(templates / "UserData" / "LotLocations.iff", MinimalStrIff(1, "base_layout"));
    WriteFile(templates / "UserData" / "StreetNames.iff", MinimalStrIff(2001, "short"));
    WriteFile(templates / "UserData" / "Houses" / "House01.iff", MinimalStrIff(1, "pristine_factory_house01"));
    WriteFile(templates / "UserData" / "Web Templates" / "bloat.html", Ascii("<html></html>"));
    WriteFile(templates / "UserData" / "Other Web Templates" / "bloat2.html", Ascii("<html></html>"));
    WriteFile(templates / "UserData" / "UserData" / "Houses" / "NestedHouse.iff", MinimalStrIff(1, "nested_duplicate"));
}

std::string ReadText(const fs::path& path) {
    const auto bytes = Base::ReadAllBytes(path.string());
    return std::string(bytes.begin(), bytes.end());
}

bool Has(const fs::path& path, const std::string& text) { return ReadText(path).find(text) != std::string::npos; }

std::vector<int> Numbers(const std::vector<SaveManager::NeighborhoodSummary>& list) {
    std::vector<int> numbers;
    for (const auto& summary : list) numbers.push_back(summary.Number);
    return numbers;
}

}  // namespace

TEST_SUITE("SaveManagerTests") {

TEST_CASE("NeighborhoodChooser_CreateDuplicateRenameAndDelete_LifecyclesCleanly") {
    const TempDirectory temp("sims-nghchooser-");
    const auto game = temp.File("game"), data = temp.File("data");
    SeedMinimalGameInstall(game);
    const auto initial = SaveManager::DiscoverNeighborhoods(game, data, "player", 1);
    REQUIRE(Numbers(initial) == std::vector<int>{1, 2});
    CHECK(initial[0].Name == "Neighborhood 1");
    CHECK(initial[0].IsActive);
    CHECK(initial[1].Name == "Neighborhood 2");
    CHECK_FALSE(initial[1].IsActive);
    CHECK_FALSE(initial[1].LastModifiedUtc.has_value());

    const auto families = SaveManager::CreateNeighborhood(game, data, "player", 1, true);
    CHECK(families.Number == 3);
    CHECK(families.Name == "Neighborhood 3");
    const fs::path familiesDir = families.UserDataDirectory;
    CHECK(Has(familiesDir / "Houses" / "House01.iff", "pristine_factory_house01"));
    CHECK_FALSE(fs::exists(familiesDir / "Web Templates"));
    CHECK_FALSE(fs::exists(familiesDir / "Other Web Templates"));
    CHECK_FALSE(fs::exists(familiesDir / "UserData"));
    CHECK_FALSE(SimsSimulation::ProfileBootstrap::EnsureNeighborhoodImported(
        game, SaveManager::ProfileDirectory(data, "player"), 3));

    const auto empty = SaveManager::CreateNeighborhood(game, data, "player", 1, false);
    CHECK(empty.Number == 4);
    CHECK(Has(fs::path(empty.UserDataDirectory) / "Houses" / "House01.iff", "pristine_empty_house01"));

    CHECK(SaveManager::RenameNeighborhood(game, data, "player", 2, "Livin Large") == "Livin Large");
    CHECK_FALSE(fs::exists(fs::path(game) / "UserData2" / "Town.json"));
    CHECK(fs::exists(fs::path(SaveManager::ProfileDirectory(data, "player")) / "UserData2" / "Town.json"));

    WriteFile(familiesDir / "Town.json", Ascii("{\"music\":\"station_unleashed\"}"));
    CHECK(SaveManager::RenameNeighborhood(game, data, "player", 3, "Pleasantview") == "Pleasantview");
    const auto town = Base::Json::Parse(ReadText(familiesDir / "Town.json"));
    CHECK(town["name"].GetString() == "Pleasantview");
    CHECK(town["music"].GetString() == "station_unleashed");

    const auto copy = SaveManager::DuplicateNeighborhood(game, data, "player", 3, 1);
    CHECK(copy.Number == 5);
    CHECK(copy.Name == "Pleasantview Copy");

    const int next = SaveManager::DeleteNeighborhood(game, data, "player", 1, 1);
    CHECK(next == 2);
    CHECK(SaveManager::ResolveStoredNeighborhood(data, "player", 1, game) == 2);

    const auto remaining = SaveManager::DiscoverNeighborhoods(game, data, "player", next);
    REQUIRE(Numbers(remaining) == std::vector<int>{2, 3, 4, 5});
    CHECK(remaining[0].IsActive);

    SaveManager::DeleteNeighborhood(game, data, "player", 3, 2);
    SaveManager::DeleteNeighborhood(game, data, "player", 4, 2);
    SaveManager::DeleteNeighborhood(game, data, "player", 5, 2);
    CHECK_THROWS_AS(SaveManager::DeleteNeighborhood(game, data, "player", 2, 2), Base::InvalidOperationException);

    CHECK(SaveManager::CreateNeighborhood(game, data, "player", 2, false).Number == 1);
}

TEST_CASE("NeighborhoodChooser_ResetNeighborhood_SupportsStartingFamiliesAndEmptyAndPreservesCustomName") {
    const TempDirectory temp("sims-nghreset-");
    const auto game = temp.File("game"), data = temp.File("data");
    SeedMinimalGameInstall(game);
    const fs::path profile = SaveManager::ProfileDirectory(data, "player");
    SimsSimulation::ProfileBootstrap::EnsureNeighborhoodImported(game, profile.string(), 1);
    SimsSimulation::ProfileBootstrap::EnsureNeighborhoodImported(game, profile.string(), 2);

    SaveManager::RenameNeighborhood({}, data, "player", 1, "My Simsville");
    Base::WriteAllBytes((profile / "UserData" / "Houses" / "House01.iff").string(), MinimalStrIff(77, "bulldozed_lot"));
    WriteFile(profile / "Saves" / "manual.json", Ascii("{}"));
    WriteFile(profile / "native-saves" / "manual.iff", {1, 2, 3});
    WriteFile(profile / "Saves" / "neighborhood2-manual.json", Ascii("{}"));

    SaveManager::ResetNeighborhood(game, data, "player", 1, false);
    CHECK(Has(profile / "UserData" / "Houses" / "House01.iff", "pristine_empty_house01"));
    CHECK_FALSE(fs::exists(profile / "Saves" / "manual.json"));
    CHECK_FALSE(fs::exists(profile / "native-saves" / "manual.iff"));
    CHECK(fs::exists(profile / "Saves" / "neighborhood2-manual.json"));

    const auto after = SaveManager::DiscoverNeighborhoods(game, data, "player", 1);
    REQUIRE_FALSE(after.empty());
    CHECK(after[0].Name == "My Simsville");

    for (int i = 0; i < SaveManager::MaxAutomaticBackups + 3; i++)
        SaveManager::ResetNeighborhood(game, data, "player", 1, true);

    CHECK(Has(profile / "UserData" / "Houses" / "House01.iff", "pristine_factory_house01"));
    CHECK_FALSE(fs::exists(profile / "UserData" / "Web Templates"));
    CHECK_FALSE(fs::exists(profile / "UserData" / "Other Web Templates"));
    CHECK_FALSE(fs::exists(profile / "UserData" / "UserData"));

    Base::WriteAllBytes((profile / "UserData2" / "Houses" / "House01.iff").string(), MinimalStrIff(88, "edited_n2_lot"));
    SaveManager::ResetNeighborhood(game, data, "player", 2, true);
    CHECK(Has(profile / "UserData2" / "Houses" / "House01.iff", "house01_n2"));

    const fs::path backups = SaveManager::BackupsRoot(data, "player");
    REQUIRE(fs::is_directory(backups));
    int snapshots = 0;
    for (const auto& entry : fs::directory_iterator(backups)) snapshots += entry.is_directory() ? 1 : 0;
    CHECK(snapshots == SaveManager::MaxAutomaticBackups);
}

}

#endif
