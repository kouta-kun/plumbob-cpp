#include <doctest.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "Base/BinaryPrimitives.hpp"
#include "Base/File.hpp"
#include "ChunkBuilder.hpp"
#include "SimsEngine/Formats/FarArchive.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;
namespace BinaryPrimitives = Base::BinaryPrimitives;

namespace {
Base::Bytes Archive(const std::vector<std::pair<std::string, Base::Bytes>>& entries) {
    const std::size_t header = 16;
    std::size_t manifest = header, table = 4;
    for (const auto& [name, data] : entries) {
        manifest += data.size();
        table += 16 + name.size();
    }
    Base::Bytes bytes(manifest + table);
    const auto span = std::span(bytes);
    const auto signature = Ascii("FAR!byAZ");
    std::copy(signature.begin(), signature.end(), bytes.begin());
    BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(8), 1);
    BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(12), static_cast<std::uint32_t>(manifest));
    std::size_t dataOffset = header;
    for (const auto& [name, data] : entries) {
        std::copy(data.begin(), data.end(), bytes.begin() + dataOffset);
        dataOffset += data.size();
    }
    BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(manifest), static_cast<std::uint32_t>(entries.size()));
    std::size_t entryOffset = manifest + 4;
    dataOffset = header;
    for (const auto& [name, data] : entries) {
        const auto size = static_cast<std::uint32_t>(data.size());
        BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(entryOffset), size);
        BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(entryOffset + 4), size);
        BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(entryOffset + 8), static_cast<std::uint32_t>(dataOffset));
        BinaryPrimitives::WriteUInt32LittleEndian(span.subspan(entryOffset + 12), static_cast<std::uint32_t>(name.size()));
        std::copy(name.begin(), name.end(), bytes.begin() + entryOffset + 16);
        entryOffset += 16 + name.size();
        dataOffset += data.size();
    }
    return bytes;
}
}  // namespace

TEST_SUITE("FarArchiveTests") {
    TEST_CASE("EntriesReadBackTheirBytes") {
        const FarArchive archive(
            Archive({{"Outdoors\\sim_amb.fsc", B({1, 2, 3})}, {"Park\\hotdatepark_amb.fsc", B({4, 5})}}), "test.far");
        CHECK(archive.Entries().size() == 2);
        CHECK(archive.Read(archive.Entries()[0]).ToArray() == B({1, 2, 3}));
        CHECK(archive.Read(archive.Entries()[1]).ToArray() == B({4, 5}));
    }

    TEST_CASE("OpenThroughSymlinkReadsTheTargetArchive") {
        const TempDirectory folder("far-link");
        const auto real = folder.File("Global.far");
        Base::WriteAllBytes(real, Archive({{"Global.iff", B({7, 8, 9})}}));
        const auto link = folder.File("linked.far");
        std::filesystem::create_symlink(real, link);
        const auto archive = FarArchive::Open(link);
        CHECK(archive->Read(archive->Entries()[0]).ToArray() == B({7, 8, 9}));
    }

    TEST_CASE("FindIgnoresCaseAndSeparators") {
        const FarArchive archive(Archive({{"Outdoors\\sim_amb.fsc", B({9})}}), "test.far");
        REQUIRE(archive.Find("outdoors/sim_amb.FSC"));
        CHECK(archive.Find("outdoors/sim_amb.FSC")->Name == "Outdoors\\sim_amb.fsc");
        CHECK(archive.Find("missing.fsc") == nullptr);
    }

    TEST_CASE("BadSignatureThrows") {
        auto bytes = Archive({{"a", B({1})}});
        const auto signature = Ascii("XXXXbyAZ");
        std::copy(signature.begin(), signature.end(), bytes.begin());
        CHECK_THROWS_AS(FarArchive(bytes, "test.far"), ResourceFormatException);
    }

    TEST_CASE("BadVersionThrows") {
        auto bytes = Archive({{"a", B({1})}});
        BinaryPrimitives::WriteUInt32LittleEndian(std::span(bytes).subspan(8), 2);
        CHECK_THROWS_AS(FarArchive(bytes, "test.far"), ResourceFormatException);
    }

    TEST_CASE("ManifestOutsideTheFileThrows") {
        auto bytes = Archive({{"a", B({1})}});
        BinaryPrimitives::WriteUInt32LittleEndian(std::span(bytes).subspan(12), static_cast<std::uint32_t>(bytes.size()));
        CHECK_THROWS_AS(FarArchive(bytes, "test.far"), ResourceFormatException);
    }

    TEST_CASE("EntryOutsideTheFileThrows") {
        auto bytes = Archive({{"a", B({1})}});
        const auto manifest = BinaryPrimitives::ReadUInt32LittleEndian(std::span(bytes).subspan(12));
        BinaryPrimitives::WriteUInt32LittleEndian(std::span(bytes).subspan(manifest + 4 + 8),
                                                  static_cast<std::uint32_t>(bytes.size() + 1));
        CHECK_THROWS_AS(FarArchive(bytes, "test.far"), ResourceFormatException);
    }

    TEST_CASE("OpenReadsEntriesLazilyFromDiskAndAllowsDelete") {
        const TempDirectory temp("sims-far-test-");
        const auto path = temp.File("lazy.far");
        const auto payloadA = B({10, 20, 30, 40});
        const auto payloadB = B({1, 2, 3});
        Base::WriteAllBytes(path, Archive({{"Alpha\\one.iff", payloadA}, {"Beta\\two.iff", payloadB}, {"Empty\\zero.iff", {}}}));

        const auto archive = FarArchive::Open(path);
        const auto* entryA = archive->Find("alpha/one.iff");
        const auto* entryB = archive->Find("Beta\\two.iff");
        const auto* entryZero = archive->Find("empty/zero.iff");

        REQUIRE(entryA);
        REQUIRE(entryB);
        REQUIRE(entryZero);
        CHECK(archive->Find("missing.iff") == nullptr);
        CHECK(archive->Read(*entryA).ToArray() == payloadA);
        CHECK(archive->Read(*entryB).ToArray() == payloadB);
        CHECK(archive->Read(*entryZero).ToArray().empty());

        std::filesystem::remove(path);
        CHECK_FALSE(std::filesystem::exists(path));
    }

    TEST_CASE("ReadIff_KeepsMetadataAndLazilyReadsLargeAndArtChunksEquivalently") {
        const TempDirectory temp("sims-far-iff-test-");
        const auto path = temp.File("objects.far");
        const auto objdBody = B({1, 2, 3, 4, 5, 6, 7, 8});
        Base::Bytes spr2Body(8192);
        for (std::size_t i = 0; i < spr2Body.size(); i++) spr2Body[i] = static_cast<std::uint8_t>(i * 31 + 7);
        const auto iffBytes = ChunkBuilder::File({{"OBJD", 16384, objdBody}, {"SPR2", 100, spr2Body}});
        Base::WriteAllBytes(path, Archive({{"sofa.iff", iffBytes}}));

        const auto archive = FarArchive::Open(path);
        const auto* entry = archive->Find("sofa.iff");
        REQUIRE(entry);
        const IffFile eager(archive->Read(*entry), "eager");
        const auto lazy = archive->ReadIff(*entry, "lazy");

        CHECK(eager.Chunks().size() == lazy.Chunks().size());
        CHECK(lazy.Find(ResourceType::Objd, 16384)->Data().ToArray() == objdBody);
        CHECK(lazy.Find(ResourceType::Spr2, 100)->Data().ToArray() == spr2Body);
        CHECK(eager.Bytes().ToArray() == lazy.Bytes().ToArray());
    }
}
