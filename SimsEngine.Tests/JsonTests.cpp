#include "Base/Json.hpp"

#include <doctest.h>

using Base::Json;

TEST_CASE("Json writes numbers like System.Text.Json") {
    CHECK(Json(1.5).ToString() == "1.5");
    CHECK(Json(0.0001).ToString() == "0.0001");
    CHECK(Json(0.00001).ToString() == "1E-05");
    CHECK(Json(1e21).ToString() == "1E+21");
    CHECK(Json(123456789012345.0).ToString() == "123456789012345");
    CHECK(Json(1e15).ToString() == "1E+15");
    CHECK(Json(-2.0).ToString() == "-2");
    CHECK(Json(0.1f).ToString() == "0.1");
    CHECK(Json(16777216.0f).ToString() == "16777216");
    CHECK(Json(0.0).ToString() == "0");
    CHECK(Json(static_cast<unsigned long long>(18446744073709551615ULL)).ToString() == "18446744073709551615");
    CHECK_THROWS_AS(Json(1.0 / 0.0).ToString(), Base::ArgumentException);
}

TEST_CASE("Json escapes strings like the default encoder") {
    CHECK(Json("a\"b\\c").ToString() == "\"a\\u0022b\\\\c\"");
    CHECK(Json("<a&b>'+`").ToString() == "\"\\u003Ca\\u0026b\\u003E\\u0027\\u002B\\u0060\"");
    CHECK(Json("tab\tnl\n\x01").ToString() == "\"tab\\tnl\\n\\u0001\"");
    CHECK(Json("caf\xC3\xA9 \xF0\x9F\x98\x80").ToString() == "\"caf\\u00E9 \\uD83D\\uDE00\"");
}

TEST_CASE("Json parses and reads back") {
    const Json doc = Json::Parse(R"( {"op":"state","n":12,"f":1.5,"big":4294967295,"a":[1,2,{"x":null}],"s":"\u00e9\ud83d\ude00","t":true,"n":13} )");
    CHECK(doc["op"].GetString() == "state");
    CHECK(doc["n"].TryInt32() == 13);  // the last duplicate wins
    CHECK(!doc["f"].TryInt32().has_value());
    CHECK(doc["f"].TryDouble() == 1.5);
    CHECK(!doc["big"].TryInt32().has_value());
    CHECK(doc["big"].TryUInt32() == 4294967295u);
    CHECK(doc["a"].Items().size() == 3);
    CHECK(doc["a"].Items()[2]["x"].IsNull());
    CHECK(doc["s"].GetString() == "\xC3\xA9\xF0\x9F\x98\x80");
    CHECK(doc["t"].GetBoolean());
    CHECK(doc.Find("missing") == nullptr);
}

TEST_CASE("Json rejects what JsonDocument rejects") {
    for (const char* bad : {"", "{", "[1,]", "{\"a\":1,}", "01", "1.", "-", "+1", "'a'", "[1 2]", "{\"a\" 1}",
                            "\"\\x\"", "\"\\ud800\"", "tru", "// c\n1", "[1] x", "\"a\nb\""})
        CHECK_THROWS_AS(Json::Parse(bad), Base::JsonException);
    std::string deep(65, '[');
    deep += std::string(65, ']');
    CHECK_THROWS_AS(Json::Parse(deep), Base::JsonException);
    std::string ok(64, '[');
    ok += std::string(64, ']');
    CHECK_NOTHROW(Json::Parse(ok));
}

TEST_CASE("Json writes objects in order, compact or indented") {
    Json object = Json::Object({{"b", 1}, {"a", Json::Array({Json(true), Json(), Json("x")})}, {"e", Json::Object()}});
    CHECK(object.ToString() == R"({"b":1,"a":[true,null,"x"],"e":{}})");
    CHECK(object.ToString(true) == "{\n  \"b\": 1,\n  \"a\": [\n    true,\n    null,\n    \"x\"\n  ],\n  \"e\": {}\n}");
}

#include "Base/Sha256.hpp"

TEST_CASE("Sha256 matches the standard test vectors") {
    const auto hex = [](std::string_view text) {
        Base::Sha256 hasher;
        hasher.Append(text);
        return Base::Sha256::ToHex(hasher.Finish());
    };
    CHECK(hex("") == "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855");
    CHECK(hex("abc") == "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
    CHECK(hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248D6A61D20638B8E5C026930C3E6039A33CE45964FF2167F6ECEDD419DB06C1");
    Base::Sha256 split;
    split.Append(std::string_view("abcdbcdecdefdefgefghfghighijhijk"));
    split.Append(std::string_view("ijkljklmklmnlmnomnopnopq"));
    CHECK(Base::Sha256::ToHex(split.Finish()) == "248D6A61D20638B8E5C026930C3E6039A33CE45964FF2167F6ECEDD419DB06C1");
    const std::string million(1000000, 'a');
    CHECK(hex(million) == "CDC76E5C9914FB9281A1C7E284D73E67F1809A48A497200E046D39CCC7112CD0");
}

#include "Base/Sha1.hpp"

TEST_CASE("Sha1 matches the standard test vectors") {
    const auto hex = [](std::string_view text) {
        return Base::Sha1::ToHex(Base::Sha1::Hash(Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size())));
    };
    CHECK(hex("") == "DA39A3EE5E6B4B0D3255BFEF95601890AFD80709");
    CHECK(hex("abc") == "A9993E364706816ABA3E25717850C26C9CD0D89D");
    CHECK(hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "84983E441C3BD26EBAAE4AA1F95129E5E54670F1");
    const std::string million(1000000, 'a');
    CHECK(hex(million) == "34AA973CD4C4DAA4F61EEB2BDBAD27316534016F");
    const std::string text = "abc";
    CHECK(Base::Sha1::ShortHex(Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(text.data()), text.size())) == "A9993E364706");
}
