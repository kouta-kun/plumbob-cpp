// The control panel's data and layouts (GameplayPanel.cs, OriginalGameplayLayout.cs, OriginalUiLayouts.cs).
// Test names taken from the C# suites keep them; the numbers in the others are what the C# prints.
#ifdef SIMS_SDL_TESTS

#include <chrono>
#include <cstdlib>
#include <thread>

#include <doctest.h>

#include "SimsSDL/Client/SimulationBridge.hpp"
#include "SimsSDL/Core/GameplayPanel.hpp"
#include "SimsSDL/Core/OriginalGameplayLayout.hpp"
#include "SimsSDL/Core/OriginalUiLayouts.hpp"
#include "TestSupport.hpp"

using namespace SimsSDL;
namespace L = SimsSDL::OriginalGameplayLayout;

namespace {

// The shapes SimulationServer::State writes, with invented content and the extra members the client ignores.
const char* const PanelJson = R"({
 "house": 5, "selectedSim": 21, "hours": 6, "minutes": 30, "budget": null, "familyFriends": 2, "canUndo": false,
 "housePanel": {"squareFeet": 1071, "bedrooms": null, "bathrooms": 1, "lotSize": 0, "sizeScore": 55,
   "furnishingsScore": 59, "yardScore": null, "upkeepScore": 100, "layoutScore": 0},
 "sims": [{"id": 21, "guid": 3229573508, "name": "A", "internalName": null, "tooltipName": "A", "household": true,
   "mood": 81, "personType": 0, "gender": 0, "zodiac": 0,
   "personality": {"Neat": 400, "Outgoing": 600, "Active": 400, "Playful": 700, "Nice": 400},
   "interests": [4, 3, 9, 3, 7, 0, 9, 4, 4, 3, 9, 3, 0, 0, 0, 5, 0, 5, 3],
   "motives": {"Hunger": 99, "Comfort": -20, "Hygiene": 99, "Bladder": 53, "Energy": 100, "Fun": 34, "Social": 99,
               "Room": 86},
   "skills": {"Cooking": 0, "Mechanical": 250, "Charisma": 0, "Body": 0, "Logic": 0, "Creativity": 0},
   "petSkills": {"HouseBroken": 0, "Obedience": 0, "Tricks": 0},
   "career": {"type": 9, "level": 0, "performance": 0, "age": 27, "atWorkSchool": 0, "school": false,
     "track": "Science", "title": "T", "jobDescription": "D", "salary": 155, "startHour": 9, "endHour": 15,
     "currentLevelRequirements": [0,0,0,0,0,0,0,0,0,0], "nextLevelRequirements": [3,0,500,0,0,0,0,0,0,0],
     "performanceLabel": "A-", "reportCardGrade": null, "familyFriends": 2},
   "fame": null,
   "relationships": [{"neighborID": 33, "guid": 4000000000, "name": "B", "description": "", "zodiac": 2,
     "personality": {"Neat": 0, "Outgoing": 0, "Active": 0, "Playful": 0, "Nice": 0}, "values": [60, 1, 40],
     "household": false, "portrait": null, "reverseDaily": 55, "famous": false, "mutualFriend": true,
     "livePosition": {"x": 1.5, "y": 2, "level": 1}},
     {"neighborID": 32, "guid": 1, "name": "C", "values": [90], "household": true},
     {"neighborID": 31, "guid": 2, "name": "no values", "values": [], "household": true}],
   "portrait": {"file": "ui-0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef.bmp",
                "columns": 3, "rows": 1},
   "inventory": [{"type": 5, "guid": 3000000000, "count": 2, "name": "gift", "description": "d", "icon": null},
                 {"type": 4, "guid": 7, "count": 1}, {"type": 4, "guid": 7, "count": 3}, {"type": 7, "guid": 8,
                  "count": 1}],
   "actions": [{"name": "Read", "callee": null, "token": "native-21-1", "active": true, "visible": true,
                "cancellable": true, "cancelRequested": false, "icon": null}]}]
})";

GameplayPanelState Parse() { return GameplayPanelState::FromJson(Base::Json::Parse(PanelJson)); }

}  // namespace

TEST_CASE("GameplayPanelState reads the server's state") {
    auto state = Parse();
    state.Validate();
    CHECK(state.SelectedSim == 21);
    CHECK(!state.Budget);
    CHECK(state.FamilyFriends == 2);
    REQUIRE(state.House);
    CHECK(state.House->SquareFeet == 1071);
    CHECK(!state.House->Bedrooms);
    const auto* sim = state.Selected();
    REQUIRE(sim != nullptr);
    CHECK(sim->Motives.at("Comfort") == -20);
    CHECK(sim->HasHumanInterests());
    CHECK(sim->HasHumanCareer());
    CHECK(sim->HasHumanPersonality());
    CHECK(!sim->HasPetSkills());
    CHECK(sim->Career->FriendsNeeded() == 3);
    CHECK(L::RequiredSkillWidth(1, 250, *sim->Career) == 20);
    CHECK(!L::RequiredSkillWidth(0, 0, *sim->Career));
    CHECK(sim->Relationships->at(0).Guid == 4000000000u);
    CHECK(sim->Relationships->at(0).Position->X == 1.5f);
    CHECK(sim->Actions.at(0).Token == "native-21-1");

    const auto all = L::Relationships(*sim->Relationships, L::RelationshipFilter::All);
    REQUIRE(all.size() == 2);
    CHECK(all[0]->NeighborId == 32);
    CHECK(L::Relationships(*sim->Relationships, L::RelationshipFilter::Friends).at(0)->NeighborId == 33);

    // By the GUID as a signed number; the later of two entries with one GUID wins.
    const auto gifts = L::InventoryItems(*sim->Inventory, L::InventorySort::Gift);
    REQUIRE(gifts.size() == 2);
    CHECK(gifts[0]->Guid == 3000000000u);
    CHECK(gifts[1]->Count == 3);
}

TEST_CASE("GameplayPanelState rejects bad state") {
    const auto with = [](const char* name, Base::Json value) {
        auto json = Base::Json::Parse(PanelJson);
        json.Set(name, std::move(value));
        return json;
    };
    CHECK_THROWS_AS(GameplayPanelState::FromJson(with("hours", Base::Json())), Base::JsonException);
    CHECK_THROWS_AS(GameplayPanelState::FromJson(with("sims", 1)), Base::JsonException);
    CHECK_THROWS_AS(GameplayPanelState::FromJson(with("minutes", 1.5)), Base::JsonException);
    CHECK_THROWS_AS(GameplayPanelState::FromJson(with("hours", 24)).Validate(), ContentError);
    CHECK_THROWS_AS(GameplayPanelState::FromJson(with("selectedSim", 3)).Validate(), ContentError);
    auto state = Parse();
    state.Sims[0].Portrait->File[3] = 'X';
    CHECK_THROWS_AS(state.Validate(), ContentError);
}

TEST_CASE("GameplayPanelWithNoHouseholdSims_ValidatesAndDisablesNeedsSubpanel") {
    GameplayPanelState state;
    state.Hours = 11;
    state.Minutes = 4;
    auto& sim = state.Sims.emplace_back();
    sim.Id = 21;
    sim.Name = "Sunny";
    sim.Mood = -22;
    sim.Motives["Hunger"] = -20;
    state.Validate();
    CHECK(state.Household().empty());
    CHECK(state.Selected() == nullptr);
}

TEST_CASE("OriginalGameplayAndScalingLayouts_MatchExactBinaryMetrics") {
    const CGRect need{100, 200, 120, 16};
    CHECK(L::MotiveArrowOrigin(need, true, 0) == CGPoint{181, 212});
    CHECK(L::MotiveArrowOrigin(need, true, 4) == CGPoint{197, 212});
    CHECK(L::MotiveArrowOrigin(need, false, 0) == CGPoint{116, 212});
    CHECK(L::MotiveArrowOrigin(need, false, 4) == CGPoint{100, 212});
    CHECK(L::MotiveArrowMaskPixel(true, 0, 0));
    CHECK(!L::MotiveArrowMaskPixel(true, 1, 0));
    CHECK(L::MotiveArrowMaskPixel(true, 2, 2));
    CHECK(L::MotiveArrowMaskPixel(false, 2, 0));
    CHECK(!L::MotiveArrowMaskPixel(false, 1, 0));

    namespace S = OriginalUIScalingLayout;
    CHECK(S::AutomaticUIScale(1600, 1200, 2.0f) == 2.0f);
    CHECK(S::AutomaticUIScale(1280, 960, 1.0f) == 1.15f);
    CHECK(S::FullscreenOverlayScale({400, 300}, 1.0f) == doctest::Approx(0.5));
    const auto popup = S::LivePopupOriginX(300, 1280);
    CHECK(popup >= 220);
    CHECK(popup <= 1280 - 559 - 8);
    CHECK(S::CatalogPopupOriginX(1600, 559, 220, 437.5) == 220);
    CHECK(S::CatalogPopupOriginX(1600, 559, 220, 900.0) == 620);
    CHECK(S::CatalogPopupOriginX(1600, 559, 220, 1550.0) == 1600 - 559 - 8);
    CHECK(S::CatalogPopupOriginX(800, 559, 220, 437.5) == 220);
    CHECK(S::CatalogPopupOriginX(800, 559, 220, 780.0) == 233);

    const auto& live = OriginalUniversalControl::All[0];
    const CGPoint center{live.Position.X + live.Size.Width / 2,
                         600 - OriginalSpeedControl::PanelHeight + live.Position.Y + live.Size.Height / 2};
    const auto* hit = OriginalUniversalControl::Hit(center, {800, 600}, 1.0);
    REQUIRE(hit != nullptr);
    CHECK(hit->Kind == OriginalUniversalControl::Action::Live);
}

TEST_CASE("FullscreenOverlayScale_AspectFitsLargeViewportsAndKeepsSmallScaling") {
    namespace S = OriginalUIScalingLayout;
    CHECK(S::FullscreenOverlayScale({2560, 1600}, 2.0f) == doctest::Approx(2.3).epsilon(0.0001));
    CHECK(S::FullscreenOverlayScale({1920, 1080}, 1.0f) == doctest::Approx(1.15).epsilon(0.0001));
}

TEST_CASE("OriginalBuyLayout_ShiftsRightSectionAndCentersCatalogStrip") {
    namespace Buy = OriginalBuyLayout;
    namespace Build = OriginalBuildLayout;
    const CGSize canvas{1280, 720}, arrow{9, 49};
    CHECK(Buy::Positions[3].Y == 57.0);
    CHECK(Buy::ExtraPluginColumns(0) == 0);
    CHECK(Buy::ExtraPluginColumns(2) == 1);
    CHECK(Buy::ExtraPluginColumns(3) == 2);

    for (int plugins = 0; plugins <= 1; plugins++) {
        const auto previous = Buy::Arrow(false, arrow, canvas, plugins);
        const auto next = Buy::Arrow(true, arrow, canvas, plugins);
        const int cols = Buy::Columns(canvas, plugins);
        CHECK(Buy::Thumbnail(0, canvas, plugins).X - previous.MaxX() ==
              doctest::Approx(next.X - Buy::Thumbnail(cols - 1, canvas, plugins).MaxX()));
        const double left = previous.X - (395.0 + plugins * Buy::PluginCategoryColumnWidth);
        CHECK(std::abs(left - (canvas.Width - next.MaxX())) <= 1.0);
    }
    CHECK(Buy::Thumbnail(0, canvas, 1).X >= Buy::Thumbnail(0, canvas, 0).X + Buy::PluginCategoryColumnWidth);

    const auto previous = Build::Arrow(false, arrow, canvas);
    const auto next = Build::Arrow(true, arrow, canvas);
    CHECK(Build::Thumbnail(0, canvas).X - previous.MaxX() ==
          doctest::Approx(next.X - Build::Thumbnail(Build::Columns(canvas) - 1, canvas).MaxX()));
    CHECK(std::abs((previous.X - 577.0) - (canvas.Width - next.MaxX())) <= 1.0);
}

TEST_CASE("T1_F11_01_MotiveBarsOrderAndColorGradient_MatchOriginalGameplayLayout") {
    CHECK(L::Motives[0] == "Hunger");
    CHECK(L::Motives[7] == "Room");
    CHECK(L::BarWidth(-100) == 0);
    CHECK(L::BarWidth(0) == 30);
    CHECK(L::BarWidth(100) == 60);
    CHECK(L::BarColors(100).Green == L::Rgb{0, 202, 57});
    CHECK(L::BarColors(-100).Red == L::Rgb{209, 0, 0});
    CHECK(L::NeedRect(3, 800) == CGRect{620, 90, 100, 20});
}

TEST_CASE("T1_F11_02_CriticalLowMotiveRedPulsing_AnimatesMotiveBarState") {
    L::MotiveBarState bar(80);
    CHECK(!bar.Evaluate(1000).IsAnimating);
    bar.SetValue(-85, 1000);
    const auto pulseA = bar.Evaluate(1150);
    const auto pulseB = bar.Evaluate(1450);
    CHECK(pulseA.IsAnimating);
    CHECK(pulseA.RedRgb != pulseB.RedRgb);
}

TEST_CASE("T2_F11_01_MotiveClampingAtBounds_Minus100ToPlus100") {
    CHECK(L::BarWidth(-500) == 0);
    CHECK(L::BarWidth(500) == 60);
    CHECK(L::MotiveBarState(-500).Value() == -100);
    CHECK(L::MotiveBarState(500).Value() == 100);
}

TEST_CASE("T2_F11_02_CriticalMotiveRecoveryAndSimSwitching_StopsRedPulse") {
    L::MotiveBarState barA(-85), barB(75);
    CHECK(!barB.Evaluate(1200).IsAnimating);
    barA.SetValue(60, 2000);
    const auto recovered = barA.Evaluate(5000);
    CHECK(!recovered.IsAnimating);
    CHECK(recovered.GreenRgb == L::MotiveColorRamp::PackRgb(L::BarColors(60).Green));
}

TEST_CASE("MotiveBarState_CriticalPulseRespectsEffectsToggleAndPingPongs") {
    L::MotiveBarState disabled(50);
    disabled.SetValue(-85, 1000, false);
    CHECK(!disabled.Evaluate(1150).IsAnimating);

    L::MotiveBarState enabled(50);
    enabled.SetValue(-85, 1000, true);
    const auto leg1 = enabled.Evaluate(1250);
    const auto peak = enabled.Evaluate(1500);
    const auto leg2 = enabled.Evaluate(1750);
    CHECK(leg1.IsAnimating);
    CHECK(peak.IsAnimating);
    CHECK(leg2.IsAnimating);
    CHECK(peak.RedRgb == L::MotiveArrowFallingFlashRgb);
    CHECK(leg1.RedRgb != peak.RedRgb);
}

TEST_CASE("Zodiac signs and their personalities round-trip") {
    CHECK(L::Zodiac({{"Neat", 400}, {"Outgoing", 600}, {"Active", 400}, {"Playful", 700}, {"Nice", 400}}, 0) == 2);
    CHECK(L::Zodiac({}, 40) == 12);
    CHECK(!L::ZodiacPersonality(0));
    CHECK(L::ZodiacPersonality(1)->at("Outgoing") == 800);
    for (int sign = 1; sign <= 12; sign++) CHECK(L::Zodiac(*L::ZodiacPersonality(sign), 0) == sign);
}

TEST_CASE("SimInteraction entries build the pie menu tree") {
    const auto entries = SimInteraction::ListFromJson(Base::Json::Parse(
        R"([{"name":"Talk/Joke","interaction":3,"param0":0,"global":false,"objectID":18},
            {"name":"Talk/Gossip","interaction":4,"param0":-1,"global":false,"objectID":null},
            {"name":"Hug","interaction":5,"param0":0,"global":true}])"));
    const auto roots = OriginalPieNode::Build(entries);
    REQUIRE(roots.size() == 2);
    CHECK(roots[0].Label == "Talk");
    CHECK(!roots[0].Action);
    CHECK(roots[0].Children.size() == 2);
    CHECK(roots[1].Action->Global);
    CHECK(entries[0].InteractParameters(7).ToString() ==
          R"({"objectID":18,"interaction":3,"param0":0,"global":false})");
    CHECK(entries[1].InteractParameters(7).ToString() ==
          R"({"objectID":7,"interaction":4,"param0":-1,"global":false})");
    auto bad = entries;
    bad[0].Name = "Talk//Joke";
    CHECK_THROWS_AS(OriginalPieNode::Build(bad), ContentError);
}

TEST_CASE("OriginalPieLayout places and hits the spokes") {
    const OriginalPieLayout pie({400, 300}, {{40, 14}, {40, 14}}, {800, 600});
    CHECK(pie.Center() == CGPoint{400, 300});
    CHECK(pie.Rectangles().at(0) == CGRect{380, 226, 40, 14});
    CHECK(pie.Rectangles().at(1) == CGRect{380, 360, 40, 14});
    CHECK(pie.Hit({400, 230}) == 0);
    CHECK(pie.Hit({400, 400}) == 1);
    CHECK(!pie.Hit({400, 310}));
    CHECK(OriginalPieLayout::Direction(pie.Rectangles()[1], pie.Center()) == 4);
}

TEST_CASE("Credits entries split at line breaks") {
    using Tokens = std::vector<std::string>;
    CHECK(OriginalCreditsLayout::TokenizeEntry("") == Tokens{});
    CHECK(OriginalCreditsLayout::TokenizeEntry("a\r\nb") == Tokens{"a", "b"});
    CHECK(OriginalCreditsLayout::TokenizeEntry("a\r\n") == Tokens{"a", ""});
    CHECK(OriginalCreditsLayout::Blocks({"deluxe", "EXPANSIONPACK7"}) == std::vector<std::uint16_t>{171, 168});
}

// Runs the simulation on a real house. Set SIMS_GAME to the game folder; nothing is written there.
TEST_CASE("GameplayPanelState reads the panel state of house 5") {
    const char* game = std::getenv("SIMS_GAME");
    if (game == nullptr) return;
    const SimsEngine::Tests::TempDirectory temp("sims-panel-");
    SimulationBridge bridge(temp.File("workspace"), temp.File("data"));
    bridge.Start(game, 5);
    const auto id = bridge.Send("state");
    bool read = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    while (!read && std::chrono::steady_clock::now() < deadline) {
        for (const auto& message : bridge.Poll()) {
            const auto* type = message.Find("type");
            REQUIRE((type == nullptr || type->TryString() != "error"));
            const auto* answered = message.Find("id");
            if (answered == nullptr || answered->TryString() != id) continue;
            auto state = GameplayPanelState::FromJson(message["result"]);
            state.Validate();
            CHECK(state.Household().size() == 3);
            REQUIRE(state.Selected() != nullptr);
            CHECK(state.Selected()->Name == "Mortimer");
            CHECK(state.Selected()->HasHumanCareer());
            CHECK(state.Selected()->HasHumanInterests());
            CHECK(state.Selected()->Portrait);
            read = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    CHECK(read);
    bridge.Close();
}

#endif
