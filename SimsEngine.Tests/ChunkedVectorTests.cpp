#include <algorithm>
#include <string>
#include <vector>

#include "Base/ChunkedVector.hpp"
#include <doctest.h>

namespace {
// Large enough that a block holds 16.
struct Record {
    int Value = 0;
    std::string Name = "a name too long to be kept inside the string object";
    char Padding[460]{};
};
using List = Base::ChunkedVector<Record>;

std::vector<int> Values(const List& list) {
    std::vector<int> out;
    for (const auto& record : list) out.push_back(record.Value);
    return out;
}
std::vector<int> Range(int from, int to) {
    std::vector<int> out;
    for (int i = from; i < to; i++) out.push_back(i);
    return out;
}
List Numbered(int count) {
    List list;
    for (int i = 0; i < count; i++) list.push_back(Record{i});
    return list;
}
}  // namespace

TEST_SUITE("ChunkedVectorTests") {
    TEST_CASE("KeepsItsBlocksWhenEmptiedAndMoved") {
        List list = Numbered(100);
        CHECK(Values(list) == Range(0, 100));
        const Record* first = &list[0];
        const auto capacity = list.capacity();
        list.clear();
        CHECK(list.empty());
        List moved = std::move(list);
        for (int i = 0; i < 100; i++) moved.push_back(Record{i});
        CHECK(&moved[0] == first);
        CHECK(moved.capacity() == capacity);
        const List small = Numbered(3);
        moved = small;
        CHECK(&moved[0] == first);
        CHECK(Values(moved) == Range(0, 3));
    }

    TEST_CASE("InsertsErasesAndResizesAcrossBlocks") {
        List list = Numbered(50);
        list.erase(list.begin() + 10, list.begin() + 30);
        CHECK(list.size() == 30);
        CHECK(list[10].Value == 30);
        const auto middle = Range(10, 30);
        std::vector<Record> records;
        for (int value : middle) records.push_back(Record{value});
        list.insert(list.begin() + 10, records.begin(), records.end());
        CHECK(Values(list) == Range(0, 50));
        list.resize(20);
        CHECK(Values(list) == Range(0, 20));
        list.resize(22);
        CHECK(list.back().Value == 0);
    }

    TEST_CASE("PartitionsStablyWithoutABuffer") {
        for (int count : {0, 1, 2, 17, 100}) {
            List list = Numbered(count);
            std::vector<int> expected = Range(0, count);
            const auto third = [](int value) { return value % 3 == 0; };
            std::stable_partition(expected.begin(), expected.end(), third);
            const auto at = Base::StablePartitionInPlace(list.begin(), list.end(),
                                                         [&](const Record& r) { return third(r.Value); });
            CHECK(Values(list) == expected);
            CHECK(at - list.begin() == (count + 2) / 3);
        }
    }
}
