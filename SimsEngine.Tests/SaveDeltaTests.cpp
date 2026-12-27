#include <doctest.h>

#include <random>

#include "Base/Exceptions.hpp"
#include "Base/SaveDelta.hpp"

using namespace Base::SaveDelta;

namespace {

Base::Bytes Random(std::size_t size, unsigned seed) {
    std::mt19937 random(seed);
    Base::Bytes bytes(size);
    for (auto& byte : bytes) byte = static_cast<std::uint8_t>(random());
    return bytes;
}

Base::Bytes Unpacked(const Packed& packed, const Base::Bytes& base) {
    std::vector<char> out;
    Unpack(packed.Blob, base, out);
    CHECK(out.size() == packed.Size);
    return Base::Bytes(out.begin(), out.end());
}

void Chunk(Base::Bytes& file, const char* type, const Base::Bytes& body) {
    const std::size_t size = body.size() + 76;
    file.insert(file.end(), type, type + 4);
    for (int shift = 24; shift >= 0; shift -= 8) file.push_back(static_cast<std::uint8_t>(size >> shift));
    file.insert(file.end(), 68, 0);
    file.insert(file.end(), body.begin(), body.end());
}

Base::Bytes Iff() {
    Base::Bytes file = {'I', 'F', 'F', ' ', 'F', 'I', 'L', 'E', ' ', '2', '.', '5'};
    file.resize(64);
    return file;
}

Base::Bytes Picture(int width, int height, unsigned seed) {
    const int stride = (width * 3 + 3) / 4 * 4;
    Base::Bytes bmp(54);
    bmp[0] = 'B';
    bmp[1] = 'M';
    bmp[10] = 54;
    bmp[18] = static_cast<std::uint8_t>(width);
    bmp[22] = static_cast<std::uint8_t>(height);
    bmp[28] = 24;
    const auto pixels = Random(static_cast<std::size_t>(stride) * height, seed);
    bmp.insert(bmp.end(), pixels.begin(), pixels.end());
    return bmp;
}

}  // namespace

TEST_CASE("SaveDelta keeps a changed file as little more than what changed") {
    const auto base = Random(200'000, 1);
    auto file = base;
    for (std::size_t at = 100; at < file.size(); at += 5000) file[at] ^= 0x55;
    file.insert(file.begin() + 40'000, {1, 2, 3, 4, 5});
    file.erase(file.begin() + 90'000, file.begin() + 90'700);
    const auto added = Random(1000, 2);
    file.insert(file.end(), added.begin(), added.end());
    const auto packed = Pack(file, base, "base");
    CHECK(packed.Blob.size() < 2000);
    CHECK(Unpacked(packed, base) == file);
    CHECK(ReadBase(packed.Blob).Path == "base");

    auto other = base;
    other[0]++;
    std::vector<char> out;
    CHECK_THROWS(Unpack(packed.Blob, other, out));
    auto damaged = packed.Blob;
    damaged[damaged.size() / 2]++;
    CHECK_THROWS(Unpack(damaged, base, out));
}

TEST_CASE("SaveDelta works without a base, and with tiny and empty files") {
    for (const std::size_t size : {0, 1, 7, 8, 9, 4000}) {
        const auto file = Random(size, static_cast<unsigned>(size));
        CHECK(Unpacked(Pack(file, {}, ""), {}) == file);
        CHECK(Unpacked(Pack(file, file, "same"), file) == file);
    }
}

TEST_CASE("SaveDelta keeps new pictures at 16 bits and others as they are") {
    auto base = Iff();
    Chunk(base, "BMP_", Picture(7, 5, 3));
    Chunk(base, "STR#", Random(100, 4));
    auto file = Iff();
    Chunk(file, "BMP_", Picture(7, 5, 3));   // the base's: exact
    Chunk(file, "BMP_", Picture(40, 40, 5));  // new: its low bits go
    Chunk(file, "STR#", Random(100, 6));
    const auto packed = Pack(file, base, "base");
    const auto back = Unpacked(packed, base);
    REQUIRE(back.size() == file.size());
    const std::size_t first = 64 + 76 + 54 + 24 * 5, second = first + 76 + 54;
    CHECK(Base::Bytes(back.begin(), back.begin() + first) == Base::Bytes(file.begin(), file.begin() + first));
    for (std::size_t y = 0; y < 40; y++)
        for (std::size_t x = 0; x < 120; x++) {
            const std::size_t at = second + y * 120 + x;
            CHECK((back[at] >> 3) == (file[at] >> 3));
        }
    CHECK(packed.Blob.size() < 40 * 40 * 2 + 300);
    // A second save of what was read back is the same.
    CHECK(Pack(back, base, "base").Blob == packed.Blob);
}

TEST_CASE("SaveDelta's container is read only whole") {
    const auto blob = Random(3000, 7);
    const std::vector<Entry> entries = {{"player/UserData/a", false, &blob, 5}, {"player/UserData/b", true, nullptr, 0}};
    Base::Bytes file;
    CHECK(Write({11, 3}, entries, [&](const void* data, std::size_t size) {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        file.insert(file.end(), bytes, bytes + size);
        return true;
    }));
    CHECK(file.size() == WrittenSize(entries));
    Header header;
    const auto read = Read(file, header);
    CHECK(header.Lineage == 11);
    CHECK(header.Sequence == 3);
    REQUIRE(read.size() == 2);
    CHECK(read[0].Blob == blob);
    CHECK(read[0].Size == 5);
    CHECK(read[1].Deleted);
    for (const std::size_t cut : {file.size() - 1, file.size() / 2, std::size_t{10}, std::size_t{0}})
        CHECK_THROWS(Read(Base::ByteSpan(file).first(cut), header));
    file[file.size() / 2]++;
    CHECK_THROWS(Read(file, header));
    int left = 1;
    CHECK_FALSE(Write({11, 4}, entries, [&](const void*, std::size_t) { return left-- > 0; }));
}
