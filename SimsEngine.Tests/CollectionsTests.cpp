// No C# counterpart: the port's stand-ins for .NET collections and text.
#include <doctest.h>

#include <string>
#include <vector>

#include "Base/Collections.hpp"
#include "Base/CornerList.hpp"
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

    TEST_CASE("CornerListKeepsEachGridPointOnceAndReadsAsAllCorners") {
        // A 3x3 grid whose middle tile is raised and whose last tile is collapsed to its first corner.
        constexpr int Width = 3;
        std::vector<int> corners;
        for (int y = 0; y < Width; y++)
            for (int x = 0; x < Width; x++) {
                const auto at = [&](int cx, int cy) { return cy * 100 + cx + (x == 1 && y == 1 ? 10000 : 0); };
                const int top = at(x, y);
                if (x == 2 && y == 2)
                    for (int i = 0; i < 6; i++) corners.push_back(top);
                else
                    for (const int value : {top, at(x + 1, y), at(x + 1, y + 1), at(x + 1, y + 1), at(x, y + 1), top})
                        corners.push_back(value);
            }
        Base::CornerList<int> list(Width);
        for (const int value : corners) list.push_back(value);
        CHECK(std::vector<int>(list.begin(), list.end()) == corners);
        // 15 of the 16 grid points (the collapsed tile leaves one out), and the raised tile's four.
        CHECK(list.Points().size() == 19);
    }
}
