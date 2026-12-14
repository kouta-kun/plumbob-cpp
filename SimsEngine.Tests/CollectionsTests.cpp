// No C# counterpart: the port's stand-ins for .NET collections and text.
#include <doctest.h>

#include <string>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/Text.hpp"

TEST_SUITE("BaseTests") {
    TEST_CASE("DictionaryEnumeratesAsDotNetDoes") {
        Base::Dictionary<int, int> map;
        for (const int key : {1, 2, 3, 4}) map.Add(key, key);
        map.Remove(1);
        map.Remove(3);
        map.Add(5, 5);
        map.Add(6, 6);
        map.Add(7, 7);
        std::vector<int> keys;
        for (const auto& [key, value] : map) keys.push_back(key);
        // .NET reuses the most recently freed slot first.
        CHECK(keys == std::vector<int>{6, 2, 5, 4, 7});
    }

    TEST_CASE("OrdinalIgnoreCaseFoldsBeyondAscii") {
        CHECK(Base::EqualsOrdinalIgnoreCase("Zażółć", "ZAŻÓŁĆ"));
        CHECK(Base::CompareOrdinalIgnoreCase("a_b", "AB") > 0);
        CHECK(Base::CompareOrdinal("\U00010000", "￿") < 0);
    }
}
