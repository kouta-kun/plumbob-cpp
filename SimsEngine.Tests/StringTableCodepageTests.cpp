#include <doctest.h>

#include <vector>

#include "ChunkBuilder.hpp"
#include "SimsEngine/Formats/StringTable.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;
using Strings = std::vector<std::string>;

namespace {
void RoundTrips(std::uint8_t language, const std::string& originalText) {
    const auto& encoding = ResourceReader::EncodingForLanguage(language);
    const auto loaded = ChunkBuilder().S16(-3).S16(1)
        .U8(language).Raw(encoding.GetBytes(originalText)).Raw(B({0})).CString("")
        .InFile("STR#");

    const auto strings = StringTable::Read(*loaded.File, loaded.Chunk()).ForLanguage(language);

    CHECK(strings == Strings{originalText});
}
}  // namespace

TEST_SUITE("StringTableCodepageTests") {
    TEST_CASE("PreservesByteFidelityForCyrillicStrings") { RoundTrips(13, "Привет, мир!"); }
    TEST_CASE("PreservesByteFidelityForPolishCentralEuropeanStrings") { RoundTrips(16, "Zażółć gęślą jaźń"); }
    TEST_CASE("PreservesByteFidelityForJapaneseShiftJisStrings") { RoundTrips(15, "こんにちは"); }
    TEST_CASE("PreservesByteFidelityForTraditionalChineseStrings") { RoundTrips(17, "模擬市民"); }
    TEST_CASE("PreservesByteFidelityForSimplifiedChineseStrings") { RoundTrips(18, "模拟人生"); }

    TEST_CASE("WriteWithValuePreservesMultiByteCharacterEncoding") {
        const auto& encoding = ResourceReader::EncodingForLanguage(15);
        const std::string initialText = "初期テキスト";
        const std::string updatedText = "更新されたテキスト";

        const auto loaded = ChunkBuilder().S16(-3).S16(1)
            .U8(15).Raw(encoding.GetBytes(initialText)).Raw(B({0})).CString("Comment")
            .InFile("STR#");

        const auto table = StringTable::Read(*loaded.File, loaded.Chunk());
        const auto rewrittenBytes = table.WriteWithValue(1, updatedText, 15);

        const IffFile reloadedIff(ChunkBuilder::File({{"STR#", 100, rewrittenBytes}}), "reloaded.iff");
        const auto* reloadedChunk = reloadedIff.Find(ResourceType::Parse("STR#"), 100);
        REQUIRE(reloadedChunk);
        const auto reloadedTable = StringTable::Read(reloadedIff, *reloadedChunk);

        CHECK(reloadedTable.ForLanguage(15) == Strings{updatedText});
    }

    TEST_CASE("DecodesWindows1252PunctuationAcrossFormats") {
        const auto cp1252Bytes = B({'B', 'o', 'b', 0x92, 's', ' ', 0x93, 'T', 'V', 0x94, 0x97, 0x99});
        const std::string expected = "Bob’s “TV”—™";
        const auto only = [](const ChunkBuilder::Loaded& loaded) {
            return StringTable::Read(*loaded.File, loaded.Chunk()).ForLanguage(1);
        };

        CHECK(only(ChunkBuilder().S16(-1).S16(1).Raw(cp1252Bytes).Raw(B({0})).InFile("STR#")) == Strings{expected});
        CHECK(only(ChunkBuilder().S16(-3).S16(1).U8(0).Raw(cp1252Bytes).Raw(B({0})).CString("").InFile("STR#")) ==
              Strings{expected});
        CHECK(only(ChunkBuilder().S16(1).U8(static_cast<std::uint8_t>(cp1252Bytes.size())).Raw(cp1252Bytes).InFile("STR#")) ==
              Strings{expected});
    }
}
