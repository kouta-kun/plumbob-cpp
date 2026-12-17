// LotSaveIntegrityTests.cs.
#include <doctest.h>

#include <algorithm>

#include "SimsEngine.Tests/SaveTestSupport.hpp"
#include "SimsEngine/Simulation/AvatarInventory.hpp"
#include "SimsEngine/Simulation/InteractionBehaviorScope.hpp"
#include "SimsEngine/Simulation/MakeNewCharacterPrimitive.hpp"
#include "SimsEngine/Simulation/Variables.hpp"
#include "SimsEngine/Simulation/WardrobeSuitService.hpp"
#include "SimsSimulation/AtomicSaveCommitter.hpp"

using namespace SimsEngine::Simulation;
using namespace SimsEngine::Tests;
using SimsSimulation::AtomicSaveCommitter;
using Json = Base::Json;

namespace {

XPerson* FirstHouseholdSim(SimulationWorld& world) {
    for (auto* object : world.WalkOrder)
        if (auto* person = dynamic_cast<XPerson*>(object);
            person && (*person)[PersonData::FamilyNumber] > 0 && person->TypeRecord && person->TypeRecord->Key != 0)
            return person;
    return nullptr;
}

int InventoryCount(SimulationWorld& world, std::int16_t neighbor, std::optional<int> key1, int key2) {
    int count = 0;
    for (const auto& entry : world.NeighborInventory(neighbor)->Entries())
        if ((!key1 || entry.Key1 == *key1) && entry.Key2 == key2) count += entry.Count;
    return count;
}

}  // namespace

TEST_SUITE("LotSaveIntegrityTests") {

TEST_CASE("HomeLot_ExitWithoutSaving_RevertsAllMidLotNeighborhoodCharacterAndHouseMutations_WithoutWarmDaemonBleed") {
    const auto game = LocateSaveGame();
    if (!game) return;
    const IsolatedProfile profile(*game, {1, 5});
    const auto baseline = SnapshotDirectoryHashes(profile.UserData);
    REQUIRE_FALSE(baseline.empty());

    SaveServer server(*game, profile, 5);
    REQUIRE(server.Server->CurrentWorld() != nullptr);
    auto& world = server.World();
    auto* sim = FirstHouseholdSim(world);
    REQUIRE(sim != nullptr);
    const auto simGuid = static_cast<std::uint32_t>(sim->TypeRecord->Key);
    const auto neighborId = (*sim)[PersonData::NeighborId];

    world.FamilyBudget->AlterFamilyBudget(0, 1500);
    world.NeighborInventory(neighborId)->Add(7, static_cast<int>(0xCAFEBEEFu), 4);
    (*sim)[PersonData::CookingHouseBrokenSkill] = 900;

    world[SimulationGlobal::IsTutorialHouseNoYes] = 1;
    world.RunGenericSimsCallInitialization(0);

    const auto registry = world.ObjectRegistry;
    const auto entryBefore = registry->Find(simGuid);
    REQUIRE(entryBefore);
    const auto simCharRelPath =
        "Characters/" + std::filesystem::path(entryBefore->Source).filename().string();
    const auto headActions = WardrobeSuitService::GetActionList(world, sim, nullptr, 0, true);
    if (headActions && headActions->Entries.size() > 1) {
        const auto currentHead = sim->SavedCharacter ? sim->SavedCharacter->Parts.at(4).first : std::string();
        std::size_t other = 0;
        while (other < headActions->Entries.size() && headActions->Entries[other]->First == currentHead) other++;
        REQUIRE(other < headActions->Entries.size());
        const auto scope = InteractionBehaviorScope::Initialize();
        auto* context = WardrobeSuitService::BeginPersonScope(world, sim, *scope);
        const auto& head = headActions->Entries[other]->First;
        context->SetString(0x03, head + ",HEAD=" + head);
        WardrobeSuitService::CommitContext(registry, entryBefore.get(), world.Language, *context, sim);
        world.DispatchNotice(0x20000000, 0);
        server.Drain();
    }

    StackFrame frame(sim->Id, std::vector<std::int16_t>(8), {0, 1, 0});
    const TreeContext context{&world, sim, &frame, nullptr};
    const std::uint8_t operand[] = {0, 1, 2, 1, 0, 0, 0, 0};
    MakeNewCharacterPrimitive::Execute(context, operand);
    server.Server->BatchRun(1);
    server.Drain();

    CHECK(SnapshotDirectoryHashes(profile.UserData) == baseline);

    CHECK(server.Ok(Json::Object({{"op", "closeLot"}, {"save", false}})));
    CHECK(SnapshotDirectoryHashes(profile.UserData) == baseline);

    CHECK(server.Ok(Json::Object({{"op", "openLot"}, {"house", 1}})));
    CHECK(server.Ok(Json::Object({{"op", "save"}, {"slot", "manual"}, {"lot", true}})));

    auto after = SnapshotDirectoryHashes(profile.UserData);
    CHECK(after[simCharRelPath] == baseline.at(simCharRelPath));
    CHECK(after["Houses/House05.iff"] == baseline.at("Houses/House05.iff"));
}

TEST_CASE("AwayTrip_LeaveWithoutSavingDiscardsVisitChanges_WhileReturnHomeAndSaveCommitsAtomically") {
    const auto game = LocateSaveGame();
    if (!game) return;
    const IsolatedProfile profile(*game, {5, 21, 22});
    const auto house21 = profile.UserData / "Houses" / "House21.iff";
    const auto house22 = profile.UserData / "Houses" / "House22.iff";
    if (!std::filesystem::exists(house21)) return;
    if (!std::filesystem::exists(house22)) std::filesystem::copy_file(house21, house22);

    SaveServer server(*game, profile, 5);
    auto* traveller = FirstHouseholdSim(server.World());
    REQUIRE(traveller != nullptr);
    const auto travellerGuid = traveller->TypeRecord->Key;
    const auto familyNumber = (*traveller)[PersonData::FamilyNumber];
    const auto neighborId = (*traveller)[PersonData::NeighborId];
    const int preTripBudget = server.World().FamilyBudget->ReadFamilyBudget();

    const auto travel = [&](std::int16_t house) {
        server.World().PendingLotSwitch = {house, travellerGuid, familyNumber};
        server.Server->BatchRun(1);
        server.Drain();
    };

    travel(21);
    const auto departure = SnapshotDirectoryHashes(profile.UserData);

    server.World().FamilyBudget->AlterFamilyBudget(0, 1200);
    server.World().NeighborInventory(neighborId)->Add(7, 0x77778888, 2);

    travel(22);
    CHECK(InventoryCount(server.World(), neighborId, 7, 0x77778888) == 2);
    CHECK(SnapshotDirectoryHashes(profile.UserData) == departure);

    CHECK(server.Ok(Json::Object({{"op", "closeLot"}, {"save", false}})));
    CHECK(SnapshotDirectoryHashes(profile.UserData) == departure);

    CHECK(server.Ok(Json::Object({{"op", "openLot"}, {"house", 5}})));
    CHECK(server.World().FamilyBudget->ReadFamilyBudget() == preTripBudget);
    CHECK(InventoryCount(server.World(), neighborId, 7, 0x77778888) == 0);

    travel(21);
    server.World().FamilyBudget->AlterFamilyBudget(0, 400);
    server.World().NeighborInventory(neighborId)->Add(7, static_cast<int>(0x9999AAAAu), 5);

    travel(-1);
    CHECK(server.World().ActiveLotNumber == 5);
    CHECK(server.Ok(Json::Object({{"op", "save"}, {"slot", "manual"}, {"lot", true}})));
    CHECK(server.Ok(Json::Object({{"op", "closeLot"}, {"save", false}})));

    CHECK(server.Ok(Json::Object({{"op", "openLot"}, {"house", 5}})));
    CHECK(server.World().FamilyBudget->ReadFamilyBudget() == preTripBudget - 400);
    CHECK(InventoryCount(server.World(), neighborId, std::nullopt, static_cast<int>(0x9999AAAAu)) == 5);
}

TEST_CASE("AtomicSaveCommitter_InterruptedMidCommitJournal_RollsBackOverwritesDeletesAndNewFiles") {
    namespace fs = std::filesystem;
    const TempDirectory temp("sims-journal-recovery-");
    const auto root = temp.Path;
    const auto house = root / "UserData" / "Houses" / "House05.iff";
    const auto ngh = root / "UserData" / "Neighborhood.iff";
    const auto deleted = root / "UserData" / "Characters" / "User00015.iff";
    const auto added = root / "UserData" / "Characters" / "User00999.iff";
    fs::create_directories(house.parent_path());
    fs::create_directories(deleted.parent_path());

    const auto write = [](const fs::path& path, const std::string& text) {
        Base::WriteAllBytes(path.string(), Ascii(text));
    };
    write(house, "original-house-05-bytes");
    write(ngh, "original-neighborhood-bytes");
    write(deleted, "original-char-00015-bytes");

    const auto journal = root / ".save-journal";
    fs::create_directories(journal);
    write(journal / "orig-0.bin", "original-house-05-bytes");
    write(journal / "orig-1.bin", "original-neighborhood-bytes");
    write(journal / "orig-2.bin", "original-char-00015-bytes");

    auto entries = Json::Array();
    int index = 0;
    for (const auto& path : {house, ngh, deleted, added}) {
        entries.Add(Json::Object(
            {{"index", index}, {"targetPath", path.string()}, {"hadOriginal", index < 3}}));
        index++;
    }
    write(journal / "manifest.json",
          Json::Object({{"schemaVersion", 1}, {"txId", "crashed-tx"}, {"entries", entries}}).ToString());

    write(house, "partially-committed-new-house");
    fs::remove(deleted);
    write(added, "partially-added-new-char");
    write(ngh.string() + ".save-tmp-crashed-tx", "staged-ngh");

    CHECK(AtomicSaveCommitter::RecoverIfNeeded(root.string()));

    CHECK(Base::ReadAllBytes(house.string()) == Ascii("original-house-05-bytes"));
    CHECK(Base::ReadAllBytes(ngh.string()) == Ascii("original-neighborhood-bytes"));
    REQUIRE(fs::exists(deleted));
    CHECK(Base::ReadAllBytes(deleted.string()) == Ascii("original-char-00015-bytes"));
    CHECK_FALSE(fs::exists(added));
    CHECK_FALSE(fs::exists(journal));
    for (const auto& entry : fs::recursive_directory_iterator(root))
        CHECK(entry.path().filename().string().find(".save-tmp-") == std::string::npos);
}

}
