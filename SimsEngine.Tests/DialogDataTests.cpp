// Dialog and personality data and the message dialog layout (DialogAndPersonalityModels.cs,
// OriginalMessageDialogLayout.cs). The dialogs here have invented text in the shape the server sends.
#ifdef SIMS_SDL_TESTS

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <thread>

#include <doctest.h>

#include "SimsSDL/Client/SimulationBridge.hpp"
#include "SimsSDL/Core/DialogAndPersonalityModels.hpp"
#include "SimsSDL/Core/OriginalMessageDialogLayout.hpp"
#include "SimsSDL/Core/Packs.hpp"
#include "TestSupport.hpp"

using namespace SimsSDL;
using SimsEngine::Tests::Ascii;
using SimsEngine::Tests::B;
using SimsEngine::Tests::TempDirectory;
namespace M = SimsSDL::OriginalMessageDialogLayout;

namespace {

const std::string ImageName = "ui-0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef.bmp";

std::string Dialog(int kind, const std::string& rest) {
    return R"({"token":"native-dialog-1","blocking":true,"caller":181,"icon":0,"kind":)" + std::to_string(kind) +
           R"(,"title":"T","message":"M")" + rest + "}";
}

std::vector<std::pair<std::string, int>> Buttons(const GameDialog& dialog) {
    std::vector<std::pair<std::string, int>> result;
    for (const auto& button : dialog.Buttons()) result.emplace_back(button.Label, button.Code);
    return result;
}

void Le(Base::Bytes& out, std::uint32_t value, int count = 4) {
    for (int i = 0; i < count; i++) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}
void Append(Base::Bytes& out, const Base::Bytes& more) { out.insert(out.end(), more.begin(), more.end()); }

// An FFN font with 'L' and '?' only: they advance 3 pixels, a space 1, and a line is 5 high.
Base::Bytes Font() {
    Base::Bytes table;
    for (const auto& [code, x, dy] : {std::tuple{'?', 2, 0}, {'L', 0, 1}}) {
        Le(table, static_cast<std::uint32_t>(code), 2);
        Append(table, B({2, 4}));
        Le(table, static_cast<std::uint32_t>(x), 2);
        Le(table, 0, 2);
        Append(table, B({0, 1, dy}));
    }
    const std::uint32_t atlas = 32 + static_cast<std::uint32_t>(table.size());
    Base::Bytes out = Ascii("FNTF");
    Le(out, atlas + 16 + 8);
    Le(out, 101, 2);
    Le(out, 2, 2);
    for (const std::uint32_t value : {0u, 0u, 32u, 0u, atlas}) Le(out, value);
    Append(out, table);
    Le(out, 0x7A);
    Le(out, 4, 2);
    Le(out, 4, 2);
    Le(out, 0);
    Le(out, 0);
    Append(out, B({0xF0, 0xFF, 0xF0, 0x00, 0xF0, 0x00, 0xFF, 0x0F}));
    return out;
}

std::vector<M::WrappedLine> Lines(std::initializer_list<M::WrappedLine> lines) { return lines; }

}  // namespace

TEST_SUITE("DialogData") {
    TEST_CASE("GameDialogReadsTheServerShape") {
        const auto dialog = GameDialog::Parse(Dialog(
            4, R"(,"tutorial":true,"yes":"Go","no":null,"cancel":null,"image":{"file":")" + ImageName +
                   R"(","columns":3,"rows":1},"phoneBook":null,"bookMode":null,"hideBookItem9":null,"extra":1)"));
        dialog.Validate();
        CHECK(dialog.Token == "native-dialog-1");
        CHECK(dialog.Blocking);
        CHECK(dialog.Caller == 181);
        CHECK(dialog.Tutorial == true);
        CHECK(dialog.Kind == 4);
        CHECK(dialog.Yes == "Go");
        CHECK_FALSE(dialog.No);
        REQUIRE(dialog.Image);
        CHECK(dialog.Image->Columns == 3);
        CHECK_FALSE(dialog.PhoneBook);
        CHECK_FALSE(dialog.HideBookItem9);
        CHECK_FALSE(dialog.IsBookScreen());

        CHECK_THROWS_AS(GameDialog::Parse(R"({"token":"t"})"), Base::JsonException);
        CHECK_THROWS_AS(GameDialog::Parse(Dialog(256, "")), Base::JsonException);
    }

    TEST_CASE("GameDialogReadsPhoneAndSpellBooks") {
        const auto phone = GameDialog::Parse(Dialog(
            10, R"(,"phoneBook":[{"familyId":2,"name":"F","contacts":[{"neighborId":7,"name":"N","portrait":null}]}])"));
        phone.Validate();
        REQUIRE(phone.PhoneBook);
        CHECK(phone.PhoneBook->at(0).Contacts.at(0).NeighborId == 7);

        auto twice = phone;
        twice.PhoneBook->push_back(twice.PhoneBook->at(0));
        CHECK_THROWS_AS(twice.Validate(), ContentError);
        CHECK_THROWS_AS(GameDialog::Parse(Dialog(10, "")).Validate(), ContentError);
        CHECK_THROWS_AS(GameDialog::Parse(Dialog(0, R"(,"phoneBook":[])")).Validate(), ContentError);

        const auto book = GameDialog::Parse(Dialog(
            12, R"(,"bookMode":2,"hideBookItem4":true,"bookAvailability":[{"contextItemId":1,"itemId":5,"made":true}])"));
        CHECK(book.IsBookScreen());
        CHECK(book.HideBookItem4 == true);
        CHECK(book.BookAvailability == std::vector<GameDialog::BookAvailabilityEntry>{{1, 5, true}});
    }

    TEST_CASE("GameDialogButtonsFollowTheKind") {
        using Pairs = std::vector<std::pair<std::string, int>>;
        auto dialog = GameDialog::LocalFeedback("t", "T", "M");
        CHECK(Buttons(dialog) == Pairs{{"OK", 0}});
        const std::map<int, Pairs> expected{
            {1, {{"Yes", 0}, {"No", 1}}}, {2, {{"Yes", 0}, {"No", 1}, {"Cancel", 2}}},
            {3, {{"OK", 0}}},             {4, {{"OK", 0}}},
            {5, {}},                      {6, {{"Cancel", 0}}},
            {10, {{"Call", 1}, {"Cancel", 0}}}, {12, {{"OK", 0}}},
            {14, {{"Yes", 0}, {"No", 1}}}, {16, {{"OK", 0}}}};
        for (const auto& [kind, buttons] : expected) {
            CAPTURE(kind);
            dialog = GameDialog::LocalPrompt("t", "T", "M", static_cast<std::uint8_t>(kind), std::nullopt,
                                             std::nullopt, std::nullopt);
            CHECK(Buttons(dialog) == buttons);
        }
        dialog.Kind = 0;
        dialog.Blocking = false;
        CHECK(dialog.Buttons().empty());
        CHECK(GameDialog::LocalProgress("t", "T", "M").Buttons().empty());
        CHECK_THROWS_AS(GameDialog::LocalFeedback("", "T", "M").Validate(), ContentError);
    }

    TEST_CASE("GameDialogReadsItsPicture") {
        const TempDirectory temp("sims-dialog-");
        // A 1x1 24-bit bitmap.
        Base::Bytes bmp = Ascii("BM");
        for (const std::uint32_t value : {58u, 0u, 54u, 40u, 1u, 1u}) Le(bmp, value);
        Le(bmp, 1, 2);
        Le(bmp, 24, 2);
        for (int i = 0; i < 6; i++) Le(bmp, 0);
        Le(bmp, 0x00FF00FF);
        Base::WriteAllBytes(temp.File(ImageName), bmp);

        auto dialog = GameDialog::LocalFeedback("t", "T", "M");
        CHECK_FALSE(dialog.ReadImage(temp.Path.string()));
        dialog.Image = GameplayPanelState::Image{ImageName, 1, 1};
        const auto picture = dialog.ReadImage(temp.Path.string());
        REQUIRE(picture);
        CHECK(picture->Width() == 1);
        CHECK_THROWS_AS(dialog.ReadImage(""), ContentError);
        dialog.Image->File = "../" + ImageName;
        CHECK_THROWS_AS(dialog.ReadImage(temp.Path.string()), ContentError);
        dialog.Image->File = "ui-" + std::string(64, 'f') + ".bmp";
        CHECK_THROWS_AS(dialog.ReadImage(temp.Path.string()), Base::FileNotFoundException);
    }

    TEST_CASE("PersonalityPopupPicksTheTier") {
        std::vector<std::string> strings;
        for (int i = 0; i < 36; i++) strings.push_back(std::to_string(i));
        CHECK(PersonalityPopup::Text(0, 299, strings) == PersonalityPopup::TraitText{"2", "5"});
        CHECK(PersonalityPopup::Text(1, 700, strings) == PersonalityPopup::TraitText{"10", "13"});
        CHECK(PersonalityPopup::Text(4, 800, strings) == PersonalityPopup::TraitText{"32", "35"});
        CHECK_FALSE(PersonalityPopup::Text(5, 0, strings));
        CHECK_FALSE(PersonalityPopup::Text(4, 800, std::vector<std::string>(35)));
        CHECK(PersonalityPopup::Selection(std::nullopt, 2) == 2);
        CHECK_FALSE(PersonalityPopup::Selection(2, 2));
        CHECK(PersonalityPopup::Selection(2, 5) == 2);
    }

    TEST_CASE("MessageLinesGoBesideThePictureThenUnderIt") {
        const SimsBitmapFont font(Font());
        CHECK(M::FlowWrappedLines("L L L L L", font, 7, 11, 1) == Lines({{"L L", true}, {"L L L", false}}));
        CHECK(M::FlowWrappedLines("L L L\r\nL", font, 7, 11, 5) == Lines({{"L L", true}, {"L", true}, {"L", true}}));
        CHECK(M::FlowWrappedLines("LLLLL", font, 6, 9, 1) == Lines({{"LL", true}, {"LLL", false}}));
        CHECK(M::FlowWrappedLines("L L L", font, 11, 7, 0) == Lines({{"L L", false}, {"L", false}}));
        CHECK(M::NearestExclusionLines(12, 5) == 2);
        CHECK(M::NearestExclusionLines(13, 5) == 3);
    }

    TEST_CASE("MessageDialogIsAboutTwiceAsWideAsHigh") {
        const SimsBitmapFont font(Font());
        M::Input input{.Viewport = {800, 600}, .TitleText = "", .TitleSize = {}, .MessageText = "L L",
                       .BodyFont = &font};
        const auto bare = M::Solve(input);
        CHECK(bare.Rect == CGRect{329, 272, 142, 56});
        CHECK(bare.BodyRect == CGRect{350, 293, 100, 5});
        CHECK(bare.ButtonRects.empty());

        input.ButtonLabelWidths = {9};
        const auto button = M::Solve(input);
        CHECK(button.Rect == CGRect{302, 251, 196, 98});
        CHECK(button.ButtonRects == std::vector<CGRect>{{350, 295, 100, 33}});
        CHECK(button == M::Solve(input));
    }
}

// Runs the simulation on a real house. Set SIMS_GAME to the game folder; nothing is written there.
TEST_CASE("GameDialog reads the tutorial's first dialog and lays it out") {
    const char* game = std::getenv("SIMS_GAME");
    if (game == nullptr) return;
    const TempDirectory temp("sims-dialog-house-");
    SimulationBridge bridge(temp.File("workspace"), temp.File("data"));
    bridge.Start(game, 7);
    auto id = bridge.Send("state");
    bool read = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    while (!read && std::chrono::steady_clock::now() < deadline) {
        for (const auto& message : bridge.Poll()) {
            const auto* answered = message.Find("id");
            if (answered == nullptr || answered->TryString() != id) continue;
            const auto& dialogs = message["result"]["dialogs"].Items();
            // The tutorial opens it on its first ticks.
            if (dialogs.empty()) {
                id = bridge.Send("state");
                continue;
            }
            REQUIRE(dialogs.size() == 1);
            const auto dialog = GameDialog::FromJson(dialogs[0]);
            dialog.Validate();
            CHECK(dialog.Tutorial == true);
            CHECK(dialog.Buttons().size() == 1);

            REQUIRE(dialog.Image);
            std::string directory;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(temp.Path))
                if (entry.path().filename() == dialog.Image->File) directory = entry.path().parent_path().string();
            const auto picture = dialog.ReadImage(directory);
            REQUIRE(picture);

            const GameContent content(game);
            const SimsBitmapFont body(content.Read("UIGraphics/Fonts/variablesans_10.ffn"));
            const auto layout = M::Solve({.Viewport = {800, 600}, .TitleText = dialog.Title, .TitleSize = {},
                                          .MessageText = dialog.Message, .BodyFont = &body,
                                          .ImageFrame = {static_cast<double>(picture->Width()),
                                                         static_cast<double>(picture->Height())},
                                          .ButtonLabelWidths = {20}});
            CHECK(layout.HasImage);
            CHECK_FALSE(layout.Lines.empty());
            CHECK(layout.ButtonRects.size() == 1);
            CHECK(layout.Rect.MinX() >= 0);
            CHECK(layout.Rect.MaxY() <= 600);
            read = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    CHECK(read);
    bridge.Close();
}

#endif
