#include <doctest.h>

#include <vector>

#include "ChunkBuilder.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;
using Strings = std::vector<std::string>;

TEST_SUITE("StringTableTests") {
    TEST_CASE("LanguageFormatPicksTheCurrentLanguageAndFallsBackToEnglish") {
        const auto loaded = ChunkBuilder().S16(-3).S16(3)
            .U8(1).CString("Eat").CString("")
            .U8(1).CString("Sleep").CString("")
            .U8(6).CString("Essen").CString("")
            .InFile("STR#");
        const auto table = StringTable::Read(*loaded.File, loaded.Chunk());
        CHECK(table.ForLanguage(1) == Strings{"Eat", "Sleep"});
        CHECK(table.ForLanguage(6) == Strings{"Essen"});
        CHECK(table.ForLanguage(9) == Strings{"Eat", "Sleep"});
    }

    TEST_CASE("CountFormatReplacesMacCharacters") {
        const auto loaded = ChunkBuilder().S16(1).U8(4).Raw(B({'d', 0xD5, 'n', 0xA1})).InFile("STR#");
        CHECK(StringTable::Read(*loaded.File, loaded.Chunk()).ForLanguage(1) == Strings{"d'no"});
    }

    TEST_CASE("CountFormatPastTheDataIsTruncated") {
        const auto loaded = ChunkBuilder().S16(3).U8(2).Raw(Ascii("ok")).U8(9).Raw(Ascii("x")).InFile("STR#");
        const auto table = StringTable::Read(*loaded.File, loaded.Chunk());
        CHECK(table.Truncated());
        CHECK(table.ForLanguage(1) == Strings{"ok"});
    }

    TEST_CASE("OnlineFormatIsDecodedButNotReadBySimsExe") {
        const auto loaded =
            ChunkBuilder().S16(-4).U8(1).U16(1).U8(0).VarString("Schneemann").VarString("note").InFile("STR#");
        const auto table = StringTable::Read(*loaded.File, loaded.Chunk());
        CHECK_FALSE(table.ReadBySimsExe());
        REQUIRE(table.Entries().size() == 1);
        CHECK(table.Entries()[0] == StringEntry{"Schneemann", "note", 1});
    }

    TEST_CASE("VariableLengthSizeSpansTwoBytes") {
        const std::string text(200, 'a');
        ChunkBuilder chunk;
        chunk.S16(-4).U8(1).U16(1).U8(0).VarString(text).VarString("");
        const auto bytes = chunk.ToArray();
        CHECK(Base::Bytes(bytes.begin() + 6, bytes.begin() + 8) == B({0xC8, 0x01}));
        const auto loaded = chunk.InFile("STR#");
        const auto table = StringTable::Read(*loaded.File, loaded.Chunk());
        REQUIRE(table.Entries().size() == 1);
        CHECK(table.Entries()[0].Value == text);
    }
}
