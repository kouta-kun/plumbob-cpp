// SimsSDL's art and text decoders. The cases that need the game read SIMS_GAME_DIR and pass without it.
#include <cstdlib>
#include <doctest.h>

#include "Base/Path.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/Core/HouseholdCreation.hpp"
#include "SimsSDL/Core/InstalledGameLanguage.hpp"
#include "SimsSDL/UI/OriginalUIStrings.hpp"
#include "SimsSDL/UI/UITexture.hpp"
#include "SimsSimulation/BitmapCodec.hpp"
#include "SimsSimulation/HouseholdAppearancePreview.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "TestSupport.hpp"

using namespace SimsSDL;
using SimsEngine::Tests::Ascii;
using SimsEngine::Tests::B;

namespace {

void Le(Base::Bytes& out, std::uint32_t value, int count = 4) {
    for (int i = 0; i < count; i++) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}
void Be(Base::Bytes& out, std::uint32_t value, int count) {
    for (int i = count - 1; i >= 0; i--) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}
void Append(Base::Bytes& out, const Base::Bytes& more) { out.insert(out.end(), more.begin(), more.end()); }

Base::Bytes Bmp(int width, int height, int bits, int compression, const Base::Bytes& palette,
                const Base::Bytes& pixels) {
    Base::Bytes out = Ascii("BM");
    const auto offset = static_cast<std::uint32_t>(54 + palette.size());
    Le(out, offset + static_cast<std::uint32_t>(pixels.size()));
    Le(out, 0);
    Le(out, offset);
    Le(out, 40);
    Le(out, static_cast<std::uint32_t>(width));
    Le(out, static_cast<std::uint32_t>(height));
    Le(out, 1, 2);
    Le(out, static_cast<std::uint32_t>(bits), 2);
    Le(out, static_cast<std::uint32_t>(compression));
    for (int i = 0; i < 3; i++) Le(out, 0);
    Le(out, static_cast<std::uint32_t>(palette.size() / 4));
    Le(out, 0);
    Append(out, palette);
    Append(out, pixels);
    return out;
}

// Glyphs 'L' and '?', each 2x4 pixels, one pixel apart, in a 4x4 atlas. 'L' sits one row lower than '?'.
Base::Bytes Font() {
    Base::Bytes table;
    const auto Glyph = [&](int code, int x, int dx, int dy) {
        Le(table, static_cast<std::uint32_t>(code), 2);
        Append(table, B({2, 4}));
        Le(table, static_cast<std::uint32_t>(x), 2);
        Le(table, 0, 2);
        Append(table, B({0, dx, dy}));
    };
    Glyph('?', 2, 1, 0);
    Glyph('L', 0, 1, 1);
    const std::uint32_t atlas = 32 + static_cast<std::uint32_t>(table.size());
    Base::Bytes out = Ascii("FNTF");
    Le(out, atlas + 16 + 8);
    Le(out, 101, 2);
    Le(out, 2, 2);
    Le(out, 0);
    Le(out, 0);
    Le(out, 32);
    Le(out, 0);
    Le(out, atlas);
    Append(out, table);
    Le(out, 0x7A);
    Le(out, 4, 2);
    Le(out, 4, 2);
    Le(out, 0);
    Le(out, 0);
    Append(out, B({0xF0, 0xFF, 0xF0, 0x00, 0xF0, 0x00, 0xFF, 0x0F}));
    return out;
}

const char* GameDirectory() {
    const char* game = std::getenv("SIMS_GAME_DIR");
    return game && Base::Directory::Exists(game) ? game : nullptr;
}

}  // namespace

TEST_SUITE("ClientContent") {
    TEST_CASE("BitmapDecodesPaletteRunsAndAlpha") {
        const Base::Bytes palette = B({0, 0, 0, 0, 30, 20, 10, 0});
        // Bottom row: a run of two; top row: left alone, so it keeps colour 0.
        const SimsBitmap runs(Bmp(2, 2, 8, 1, palette, B({2, 1, 0, 1})));
        CHECK(runs.Width() == 2);
        CHECK(runs.Rgba() == B({0, 0, 0, 255, 0, 0, 0, 255, 10, 20, 30, 255, 10, 20, 30, 255}));
        CHECK_FALSE(runs.HasAlpha());

        const SimsBitmap alpha(Bmp(2, -1, 32, 0, {}, B({1, 2, 3, 0, 4, 5, 6, 128})));
        CHECK(alpha.Rgba() == B({3, 2, 1, 0, 6, 5, 4, 128}));
        CHECK(alpha.HasAlpha());

        CHECK_THROWS_AS(SimsBitmap(Bmp(2, 1, 8, 1, palette, B({3, 1, 0, 1}))), ContentError);
        CHECK_THROWS_AS(SimsBitmap(B({'B', 'M'})), ContentError);
    }

    TEST_CASE("TargaDecodesRunsFromTheBottom") {
        const Base::Bytes data = B({0, 0, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 2, 0, 24, 0,
                                    0x81, 3, 2, 1, 1, 6, 5, 4, 9, 8, 7});
        const SimsTarga image(data);
        CHECK(image.Rgba() == B({4, 5, 6, 255, 7, 8, 9, 255, 1, 2, 3, 255, 1, 2, 3, 255}));
        CHECK_THROWS_AS(SimsTarga(Base::Bytes(data.begin(), data.end() - 1)), ContentError);
    }

    TEST_CASE("PremultipliedClearsKeyColours") {
        const Base::Bytes pixels = B({255, 0, 255, 255, 0, 0, 255, 255});
        CHECK(SpritePixels::PremultipliedSRGB(pixels, true) == B({0, 0, 0, 0, 0, 0, 255, 255}));
        CHECK(SpritePixels::PremultipliedSRGB(pixels, false, true) == B({255, 0, 255, 255, 0, 0, 0, 0}));
    }

    TEST_CASE("BitmapFontMeasuresWrapsAndDraws") {
        const SimsBitmapFont font(Font());
        CHECK(font.LineHeight() == 5);
        CHECK(font.SpaceAdvance() == 1);
        CHECK(font.Advance('L') == 3);
        CHECK(font.TextWidth("L L") == 7);
        // Missing characters show as '?'.
        CHECK(font.TextWidth("x\xF0\x9F\x98\x80") == 9);
        CHECK(font.CanRenderText("L ?"));
        CHECK_FALSE(font.CanRenderText("x"));
        CHECK(font.WrappedLines("L L L\r\nLLLL", 7) == std::vector<std::string>{"L L", "L", "LL", "LL"});

        const auto raster = font.Rasterize("L", 7, 8, 9);
        CHECK(raster.Width == 9);
        CHECK(raster.Height == 11);
        const auto pixel = static_cast<std::size_t>((3 + 1) * 9 + 4) * 4;
        CHECK(Base::Bytes(raster.Rgba.begin() + static_cast<long>(pixel),
                          raster.Rgba.begin() + static_cast<long>(pixel) + 8) == B({7, 8, 9, 255, 7, 8, 9, 0}));
        CHECK(font.RasterizeHiDpi("L", 7, 8, 9).PixelWidth == 9);
        CHECK_THROWS_AS(SimsBitmapFont(B({'F', 'N', 'T', 'F'})), ContentError);
    }

    TEST_CASE("StringResourcePicksTheLanguage") {
        Base::Bytes body;
        Le(body, static_cast<std::uint16_t>(-3), 2);
        Le(body, 4, 2);
        for (const auto& [language, text] : {std::pair{1, "Yes"}, {1, "No"}, {3, "Oui \xE9"}, {0, "Any"}}) {
            body.push_back(static_cast<std::uint8_t>(language));
            Append(body, Ascii(text));
            Append(body, B({0, 0}));
        }
        Base::Bytes data = Ascii("IFF FILE 2.5:TYPE FOLLOWED BY SIZE");
        data.resize(64);
        Append(data, Ascii("STR#"));
        Be(data, 76 + static_cast<std::uint32_t>(body.size()), 4);
        Be(data, 152, 2);
        data.resize(64 + 76);
        Append(data, body);

        const auto french = OriginalStringResource(data, 3).Tables().at(152);
        // A language of 0 stands for the selected one and here follows it, so it goes on with its list.
        CHECK(french == std::vector<std::string>{"Oui \xC3\xA9", "Any"});
        CHECK(OriginalStringResource(data, 4).Tables().at(152).at(0) == "Any");
        CHECK(OriginalStringResource(data, 1).Tables().at(152).at(1) == "No");
        CHECK_FALSE(OriginalStringResource::TryParse(B({1, 2, 3}), 1));
    }

    TEST_CASE("StringHelpers") {
        CHECK(OriginalUIStrings::Format("%s has %d%", {"Bob", "3"}) == "Bob has 3%");
        CHECK(OriginalUIStrings::Simoleons(-1234567) == "\xC2\xA7-1,234,567");
        CHECK(OriginalUIStrings::Simoleons(-100) == "\xC2\xA7-100");
        CHECK(OriginalUIStrings::Point(" ( 3 ; -4) ") == CGPoint{3, -4});
        CHECK_FALSE(OriginalUIStrings::Point("(3;4;5)"));
        CHECK(InstalledGameLanguage::EnglishUS().Code == 1);
        CHECK_FALSE(InstalledGameLanguage::Parse(B({'M', 'Z'})));
    }

    TEST_CASE("TextureReplaceCopiesARegion") {
        UITexture texture(2, 2);
        texture.Replace(UIRegion::Make2D(1, 1, 1, 1), 0, B({1, 2, 3, 4}), 4);
        CHECK(texture.Version() == 1);
        CHECK(texture.Pixels()[12] == 1);
        texture.Replace(UIRegion::Make2D(0, 2, 1, 1), 0, B({1, 2, 3, 4}), 4);
        CHECK(texture.Version() == 1);
    }

    TEST_CASE("GameFontsAndStringsLoad") {
        const char* game = GameDirectory();
        if (!game) return;
        const GameContent content(game);
        for (const char* size : {"07", "08", "09", "10", "12", "14", "16", "18", "48"}) {
            const SimsBitmapFont font(content.Read(std::string("UIGraphics/Fonts/variablesans_") + size + ".ffn"));
            CHECK(font.TextWidth("Hello") > 0);
            CHECK(font.CapInkSpanPx() >= 3);
        }
        const SimsBitmap panel(content.Read("UIGraphics/cpanel/Backgrounds/PanelBack.bmp"));
        CHECK(panel.Width() > 0);
        const OriginalUIStrings strings(content);
        CHECK_FALSE(strings.PausedText().empty());
        CHECK_FALSE(strings.HelpTopics().empty());
        CHECK_THROWS_AS(content.Read("UIGraphics/none.bmp"), ContentError);
        CHECK_THROWS_AS(content.Read("../outside"), ContentError);
    }
}

TEST_SUITE("HouseholdCreation") {
    TEST_CASE("TextLimitsAndFilters") {
        using F = HouseholdCreationRequest::TextField;
        CHECK(HouseholdCreationRequest::CanInsert("Smith", "", F::FamilyName));
        CHECK_FALSE(HouseholdCreationRequest::CanInsert("a.b", "", F::FamilyName));
        CHECK_FALSE(HouseholdCreationRequest::CanInsert("ab", std::string(23, 'x'), F::FamilyName));
        CHECK(HouseholdCreationRequest::CanInsert("a", std::string(23, 'x'), F::FamilyName));
        CHECK_FALSE(HouseholdCreationRequest::CanInsert("a\nb", "", F::FirstName));
        CHECK(HouseholdCreationRequest::CanInsert("a\nb", "", F::Biography));
        CHECK_FALSE(HouseholdCreationRequest::CanInsert("", "", F::Biography));
    }

    TEST_CASE("RequestValidation") {
        HouseholdCreationRequest request{"Smith", {{"Ann", "", "faabc", "med", {500, 500, 500, 500, 500}, {}, {}, {}}}};
        CHECK_NOTHROW(request.Validate());
        request.Members[0].Code = "fcabc";
        CHECK_THROWS_AS(request.Validate(), ContentError);  // no adult
        request.Members[0].Code = "faabc";
        request.Members[0].Personality = {1000, 1000, 1000, 1000, 100};  // over 2500
        CHECK_THROWS_AS(request.Validate(), ContentError);
        request.Members[0].Personality = {500, 500, 500, 500, 500};
        request.FamilyName = "  ";
        CHECK_THROWS_AS(request.Validate(), ContentError);
    }

    TEST_CASE("PersonalityStepsAndCache") {
        const std::vector<int> values{500, 500, 500, 500, 400};
        CHECK(HouseholdPersonalityEditor::Step(values, 4, true) == std::vector<int>{500, 500, 500, 500, 500});
        CHECK_FALSE(HouseholdPersonalityEditor::Step({500, 500, 500, 500, 500}, 0, true));
        CHECK_FALSE(HouseholdPersonalityEditor::Step({0, 0, 0, 0, 0}, 2, false));
        HouseholdAppearanceSelectionCache cache;
        CHECK_FALSE(cache.Selection("m", "adult"));
        cache.Remember({2, 3}, "m", "adult");
        CHECK(cache.Selection("m", "adult")->Body == 3);
        CHECK(HouseholdAppearanceSelectionCache::Sanitized(9, 4) == 3);
        CHECK(HouseholdAppearanceSelectionCache::Sanitized(1, 0) == -1);
    }

    TEST_CASE("AppearancePreviewValidateAndLoad") {
        using Assets = SimsSimulation::InMemorySessionAssets;
        using Direct = SimsSimulation::HouseholdAppearancePreview::DirectAppearancePreview;
        const std::string root = "/preview-test-session";
        Assets::EnableRoot(root);
        const auto bmp = std::make_shared<const Base::Bytes>(
            SimsSimulation::BitmapCodec::Write(2, 2, Base::Bytes(16, 200)));

        Direct direct;
        direct.Textures.push_back({"textures/a.bmp", 2, 2, "bmp", bmp});
        direct.Meshes.push_back({0, 0, 0.5f, {{0.1f, 0.1f, 0.5f, 0, 0, 0, 0, 1}, {0.9f, 0.1f, 0.5f, 1, 0, 0, 0, 1},
                                              {0.9f, 0.9f, 0.5f, 1, 1, 0, 0, 1}}, 1});
        direct.PreviewScale = 0.5f;
        direct.MaxProjectedY = 100;
        direct.CenterV = 3;
        const auto path = root + "/cas-preview/preview.json";
        Assets::StoreScene<Direct>(path, std::make_shared<const Direct>(direct), [] { return Base::Bytes{}; });

        const auto [preview, pixels] = HouseholdAppearancePreview::Load(path);
        CHECK(preview.Textures.size() == 1);
        CHECK(preview.Meshes[0].Vertices.size() == 3);
        CHECK(preview.PreviewScale == 0.5f);
        CHECK(preview.CenterV == 3.0f);
        REQUIRE(pixels.size() == 1);
        CHECK(pixels[0].size() == 16);

        // The same document read as JSON through the files of the session.
        const auto json = Base::Json::Parse(
            R"({"schemaVersion":1,"width":1,"height":1,"textures":[{"file":"textures/a.bmp","width":2,"height":2,"encoding":"bmp"}],)"
            R"("meshes":[{"texture":0,"objectID":0,"depth":0.5,"layer":1,"vertices":[)"
            R"({"x":0.1,"y":0.1,"z":0.5,"u":0,"v":0,"nx":0,"ny":0,"nz":1},{"x":0.9,"y":0.1,"z":0.5,"u":1,"v":0,"nx":0,"ny":0,"nz":1},)"
            R"({"x":0.9,"y":0.9,"z":0.5,"u":1,"v":1,"nx":0,"ny":0,"nz":1}]}],"previewScale":0.5,"maxProjectedY":100,"centerV":3})");
        Assets::StoreFile(root + "/cas-preview/textures/a.bmp", *bmp);
        const auto text = json.ToString();
        Assets::StoreFile(root + "/cas-preview/other.json", Base::Bytes(text.begin(), text.end()));
        const auto [fromJson, jsonPixels] = HouseholdAppearancePreview::Load(root + "/cas-preview/other.json");
        CHECK(fromJson.Meshes[0].Vertices[1].X == 0.9f);
        CHECK(fromJson.MaxProjectedY == 100.0f);
        CHECK(jsonPixels[0] == pixels[0]);

        auto bad = preview;
        CHECK_NOTHROW(bad.Validate());
        bad.Meshes[0].Vertices[0].X = 2.0f;
        CHECK_THROWS_AS(bad.Validate(), ContentError);
        bad = preview;
        bad.Meshes[0].Vertices.pop_back();
        CHECK_THROWS_AS(bad.Validate(), ContentError);
        bad = preview;
        bad.Textures[0].File = "../x.bmp";
        CHECK_THROWS_AS(bad.Validate(), ContentError);
        bad = preview;
        bad.Meshes[0].Layer = 2;
        CHECK_THROWS_AS(bad.Validate(), ContentError);
        bad = preview;
        bad.Meshes[0].Texture = 1;
        CHECK_THROWS_AS(bad.Validate(), ContentError);
        bad = preview;
        bad.SchemaVersion = 2;
        CHECK_THROWS_AS(bad.Validate(), ContentError);
        Assets::DisableAndClearRoot(root);
    }
}
