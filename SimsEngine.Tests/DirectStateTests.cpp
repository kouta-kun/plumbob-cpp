// Not in the C#: what SimsSDL::DirectState reads from the world is what State() says of it.
#include <chrono>
#include <cstdlib>
#include <thread>

#include <doctest.h>

#include "TestSupport.hpp"
#include "SimsSDL/Client/DirectState.hpp"
#include "SimsSDL/Client/SimulationBridge.hpp"
#include "SimsSimulation/SimulationServer.hpp"

using Base::Json;
using SimsSDL::DirectState;
using SimsSDL::GameplayPanelState;
using SimsSDL::SimulationBridge;
using Subpanel = SimsSDL::OriginalGameplayOverlay::Subpanel;

namespace {

// Polls (which steps the server) until the request is answered.
Json Ask(SimulationBridge& bridge, const std::string& operation, Json parameters = Json::Object()) {
    const auto id = bridge.Send(operation, std::move(parameters));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    while (std::chrono::steady_clock::now() < deadline) {
        for (const auto& message : bridge.Poll()) {
            const auto* type = message.Find("type");
            REQUIRE((type == nullptr || type->TryString() != "error"));
            const auto* answered = message.Find("id");
            if (answered != nullptr && answered->TryString() == id) return message;
        }
        bridge.TakeAnimation();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    FAIL("no answer to " << operation);
    return Json();
}

void CheckSim(const GameplayPanelState::Sim& a, const GameplayPanelState::Sim& b, Subpanel tab, bool selected) {
    CHECK(a.Id == b.Id);
    CHECK(a.Name == b.Name);
    CHECK(a.TooltipName == b.TooltipName);
    CHECK(a.InternalName == b.InternalName);
    CHECK(a.Household == b.Household);
    CHECK(a.NeighborID == b.NeighborID);
    CHECK(a.PersonType == b.PersonType);
    CHECK(a.Gender == b.Gender);
    CHECK(a.Zodiac == b.Zodiac);
    CHECK(a.Mood == b.Mood);
    CHECK(a.Portrait.has_value() == b.Portrait.has_value());
    if (a.Portrait && b.Portrait) CHECK(a.Portrait->File == b.Portrait->File);
    if (selected || b.Household) CHECK(a.Motives == b.Motives);
    if (!selected) return;
    CHECK(a.Personality == b.Personality);
    CHECK(a.Interests == b.Interests);
    CHECK(a.Skills == b.Skills);
    CHECK(a.PetSkills == b.PetSkills);
    REQUIRE(a.Actions.size() == b.Actions.size());
    for (std::size_t i = 0; i < a.Actions.size(); i++) {
        CHECK(a.Actions[i].Token == b.Actions[i].Token);
        CHECK(a.Actions[i].Name == b.Actions[i].Name);
        CHECK(a.Actions[i].Active == b.Actions[i].Active);
        CHECK(a.Actions[i].Icon.has_value() == b.Actions[i].Icon.has_value());
    }
    CHECK(a.Career.has_value() == b.Career.has_value());
    if (a.Career && b.Career) {
        CHECK(a.Career->Type == b.Career->Type);
        CHECK(a.Career->Level == b.Career->Level);
        CHECK(a.Career->Performance == b.Career->Performance);
        CHECK(a.Career->Age == b.Career->Age);
        CHECK(a.Career->AtWorkSchool == b.Career->AtWorkSchool);
        CHECK(a.Career->IsSchool() == b.Career->IsSchool());
        if (tab == Subpanel::Career) {
            CHECK(a.Career->Title == b.Career->Title);
            CHECK(a.Career->Salary == b.Career->Salary);
            CHECK(a.Career->NextLevelRequirements == b.Career->NextLevelRequirements);
            CHECK(a.Career->FamilyFriends == b.Career->FamilyFriends);
        }
    }
    CHECK(a.Fame.has_value() == b.Fame.has_value());
    CHECK(a.Relationships.has_value() == b.Relationships.has_value());
    CHECK(a.Inventory.has_value() == b.Inventory.has_value());
    if (tab == Subpanel::Relationships) {
        REQUIRE(a.Relationships->size() == b.Relationships->size());
        CHECK(!a.Relationships->empty());
        for (std::size_t i = 0; i < a.Relationships->size(); i++) {
            CHECK((*a.Relationships)[i].NeighborId == (*b.Relationships)[i].NeighborId);
            CHECK((*a.Relationships)[i].Name == (*b.Relationships)[i].Name);
            CHECK((*a.Relationships)[i].Values == (*b.Relationships)[i].Values);
        }
    }
    if (tab == Subpanel::Inventory) CHECK(a.Inventory->size() == b.Inventory->size());
}

}  // namespace

// Set SIMS_GAME to the game folder; nothing is written there.
TEST_CASE("DirectState reads what State() says of house 5") {
    const char* game = std::getenv("SIMS_GAME");
    if (game == nullptr) return;
    const SimsEngine::Tests::TempDirectory temp("sims-direct-");
    SimulationBridge bridge(temp.File("workspace"), temp.File("data"));
    bridge.RunInline(0.005);
    bridge.Start(game, 5);
    Ask(bridge, "stream", Json::Object({{"enabled", true}}));
    auto* server = bridge.Server();
    REQUIRE(server != nullptr);
    CHECK(server->DirectClient);

    // Let the household start doing things.
    Ask(bridge, "speed", Json::Object({{"value", 10}}));
    for (int i = 0; i < 400; i++) {
        bridge.Poll();
        bridge.TakeAnimation();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    Ask(bridge, "speed", Json::Object({{"value", 0}}));

    server->DirectClient = false;
    const auto reply = Ask(bridge, "state");
    server->DirectClient = true;
    const Json& json = reply["result"];
    const auto expected = GameplayPanelState::FromJson(json);

    DirectState direct(*server);
    for (const auto tab : {Subpanel::Needs, Subpanel::Relationships, Subpanel::House, Subpanel::Career,
                           Subpanel::Inventory}) {
        CAPTURE(static_cast<int>(tab));
        const auto actual = direct.Panel(tab);
        actual.Validate();
        CHECK(actual.SelectedSim == expected.SelectedSim);
        CHECK(actual.Hours == expected.Hours);
        CHECK(actual.Minutes == expected.Minutes);
        CHECK(actual.Budget == expected.Budget);
        CHECK(actual.FamilyFriends == expected.FamilyFriends);
        CHECK(actual.CanUndo == expected.CanUndo);
        CHECK(actual.House.has_value());
        if (tab == Subpanel::House) {
            CHECK(actual.House->SquareFeet == expected.House->SquareFeet);
            CHECK(actual.House->Bedrooms == expected.House->Bedrooms);
            CHECK(actual.House->FurnishingsScore == expected.House->FurnishingsScore);
            CHECK(actual.House->LayoutScore == expected.House->LayoutScore);
        }
        REQUIRE(actual.Sims.size() == expected.Sims.size());
        for (std::size_t i = 0; i < actual.Sims.size(); i++)
            CheckSim(actual.Sims[i], expected.Sims[i], tab, expected.Sims[i].Id == expected.SelectedSim);
    }

    const auto values = direct.ReadValues();
    const auto valuesJson = values.ToJson();
    for (const auto* name : {"house", "homeHouse", "lotTransitInfo", "selectedSim", "speed", "away",
                             "emergencyBuyBuildLocked", "simlessBuildMode", "wallMode"}) {
        CAPTURE(name);
        CHECK(valuesJson[name].ToString() == json[name].ToString());
    }

    const auto sims = direct.Sims();
    REQUIRE(sims.size() == expected.Sims.size());
    for (std::size_t i = 0; i < sims.size(); i++) CHECK(sims[i].Id == expected.Sims[i].Id);

    // A click on another of the household asks for this.
    std::size_t menus = 0;
    for (const auto& sim : sims) {
        if (sim.Id == values.SelectedSim) continue;
        const auto reply = Ask(bridge, "menu", Json::Object({{"objectID", sim.Id}}));
        CHECK(reply["ok"].GetBoolean());
        menus += reply["result"].Items().size();
    }
    CHECK(menus > 0);

    const auto objects = direct.Objects();
    std::size_t at = 0;
    for (const auto& entry : json["objects"].Items()) {
        if (entry["avatar"].GetBoolean()) continue;
        REQUIRE(at < objects.size());
        const auto& object = objects[at++];
        CHECK(entry["id"].TryInt32() == object.Id);
        CHECK(entry["direction"].TryInt32() == object.Direction);
        CHECK(entry["resaleValue"].TryInt32() == object.ResaleValue);
        CHECK(entry["movable"].GetBoolean() == object.Movable);
        CHECK(entry["catalogName"].GetString() == object.CatalogName);
    }
    CHECK(at == objects.size());

    const auto grid = direct.Buildable();
    const auto buildable = Json::Parse(json["buildable"].ToString());
    REQUIRE(buildable.Items().size() == grid.Level1.size());
    for (std::size_t i = 0; i < grid.Level1.size(); i++)
        REQUIRE((buildable.Items()[i].kind() == Json::Kind::True) == (grid.Level1[i] != 0));
    bridge.Close();
}
