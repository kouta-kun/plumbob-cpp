// OriginalHouseholdCreationOverlay's logic. It reads the game's art, so it needs SIMS_GAME_DIR and passes without it.
#include <cstdlib>
#include <doctest.h>

#include "Base/Path.hpp"
#include "SimsSDL/UI/OriginalHouseholdCreationOverlay.hpp"

using namespace SimsSDL;

namespace {

const char* GameDirectory() {
    const char* game = std::getenv("SIMS_GAME_DIR");
    return game && Base::Directory::Exists(game) ? game : nullptr;
}

HouseholdAppearanceCatalog Catalog(const std::string& gender, const std::string& age, const std::string& skin) {
    HouseholdAppearanceCatalog catalog;
    catalog.Gender = gender;
    catalog.Age = age;
    catalog.Skin = skin;
    catalog.Heads = {{"h0", "t", ""}, {"h1", "t", ""}};
    catalog.Bodies = {{"b0", "t", "fit"}, {"b1", "t", "fat"}};
    return catalog;
}

const CGSize Canvas{800, 600};

}  // namespace

TEST_SUITE("HouseholdCreationOverlay") {
    TEST_CASE("FamilyIsBuiltFromTypedNamesAndSimDrafts") {
        const char* game = GameDirectory();
        if (!game) return;
        GameContent content(game);
        OriginalHouseholdCreationOverlay overlay(content);
        std::vector<HouseholdCreationRequest> submitted;
        const auto submit = [&](const HouseholdCreationRequest& r) { submitted.push_back(r); };
        std::vector<std::string> requests;
        const auto catalogRequest = [&](const std::string& g, const std::string& a, const std::string& s) {
            requests.push_back(g + a + s);
        };

        CHECK(overlay.ShowsFamilyPage());
        CHECK_FALSE(overlay.SubmitFamilyIfReady(submit));
        // Type a family name in the (default) family field.
        overlay.Click({300, 60}, Canvas, submit);
        for (const char* c : {"S", "m", "i", "t", "h"}) overlay.Key(c);
        overlay.Key("\x7f");
        overlay.Key("h");
        CHECK(overlay.Controls(Canvas).size() == 6);

        // Add a Sim; it asks for the catalog of a male adult of medium skin.
        overlay.Click({650, 150}, Canvas, submit, {}, {}, catalogRequest);
        CHECK_FALSE(overlay.ShowsFamilyPage());
        CHECK(requests == std::vector<std::string>{"madultmed"});
        overlay.Key("A");
        overlay.Key("n");
        CHECK(overlay.AppearancePreviewRect(Canvas).has_value());
        CHECK_FALSE(overlay.AppearancePreviewSelection().has_value());
        overlay.SetAppearanceCatalog(Catalog("f", "adult", "med"));  // wrong gender: ignored
        CHECK_FALSE(overlay.AppearancePreviewSelection().has_value());
        overlay.SetAppearanceCatalog(Catalog("m", "adult", "med"));
        auto selection = overlay.AppearancePreviewSelection();
        REQUIRE(selection.has_value());
        CHECK(selection->HeadChoice == "h0");
        CHECK(selection->Gender == "m");

        // Next head button.
        std::vector<std::string> previews;
        overlay.Click({720, 170}, Canvas, submit, {}, {}, catalogRequest,
                      [&](const auto&, const auto&, const auto&, const std::string& head, const std::string&) {
                          previews.push_back(head);
                      });
        CHECK(previews == std::vector<std::string>{"h1"});

        // Done with unspent points asks first, then returns to the family page.
        std::function<void()> pending;
        overlay.ConfirmUnspent = [&](std::function<void()> finish) { pending = std::move(finish); };
        overlay.Click({200, 545}, Canvas, submit);
        REQUIRE(static_cast<bool>(pending));
        CHECK_FALSE(overlay.ShowsFamilyPage());
        pending();
        CHECK(overlay.ShowsFamilyPage());
        CHECK(overlay.MemberPreviewSelections().size() == 1);
        CHECK(overlay.PreviewRects(Canvas).count(1) == 1);

        // Done on the family page submits.
        CHECK(overlay.SubmitFamilyIfReady(submit));
        REQUIRE(submitted.size() == 1);
        CHECK(submitted[0].FamilyName == "Smith");
        REQUIRE(submitted[0].Members.size() == 1);
        CHECK(submitted[0].Members[0].Name == "An");
        CHECK(submitted[0].Members[0].HeadChoice == "h1");

        overlay.DeleteMember(0);
        CHECK(overlay.PreviewRects(Canvas).empty());
        overlay.BeginSubmission();
        CHECK(overlay.Submitting);
        overlay.Failed("nope");
        CHECK_FALSE(overlay.Submitting);
        CHECK_FALSE(overlay.DrawItems(Canvas).empty());
    }

    TEST_CASE("CaretEditingMovesByTextElement") {
        const char* game = GameDirectory();
        if (!game) return;
        GameContent content(game);
        OriginalHouseholdCreationOverlay overlay(content);
        overlay.Key("a");
        overlay.Key("b");
        overlay.Key("\xEF\x9C\x82");  // left
        overlay.Key("X");
        overlay.Key("\xEF\x9C\xA8");  // forward delete removes "b"
        overlay.Key("\xEF\x9C\xA9");  // home
        overlay.Key("Z");
        overlay.ShowSimPreview();
        CHECK_FALSE(overlay.ShowsFamilyPage());
        bool cancelled = false;
        overlay.Key("\x1b", [&] { cancelled = true; });
        CHECK(overlay.ShowsFamilyPage());
        overlay.Key("\x1b", [&] { cancelled = true; });
        CHECK(cancelled);
    }
}
