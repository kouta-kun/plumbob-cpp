// C++ only: the object index made with the disc (ObjectRegistry::ArchiveIndex) against reading the archive.
#include <doctest.h>

#include <filesystem>

#include "Base/File.hpp"
#include "ChunkBuilder.hpp"
#include "SimsEngine/Content/ObjectRegistry.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Tests;
using SimsEngine::Content::ObjectRegistry;
using SimsEngine::Formats::ResourceType;

namespace {

void Le32(Base::Bytes& out, std::uint32_t value) {
    for (int i = 0; i < 4; i++) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}

// A FAR archive with one IFF entry.
Base::Bytes Far(const std::string& name, const Base::Bytes& data) {
    Base::Bytes out = Ascii("FAR!byAZ");
    Le32(out, 1);
    Le32(out, static_cast<std::uint32_t>(16 + data.size()));
    out.insert(out.end(), data.begin(), data.end());
    Le32(out, 1);
    Le32(out, static_cast<std::uint32_t>(data.size()));
    Le32(out, static_cast<std::uint32_t>(data.size()));
    Le32(out, 16);
    Le32(out, static_cast<std::uint32_t>(name.size()));
    out.insert(out.end(), name.begin(), name.end());
    return out;
}

Base::Bytes ObjectIff(std::uint32_t guid) {
    ChunkBuilder objd;
    for (int field = 0; field < 40; field++) {
        const std::uint32_t value = field == 14 ? guid & 0xffff : field == 15 ? guid >> 16 : static_cast<std::uint32_t>(field);
        objd.U16(static_cast<std::uint16_t>(value));
    }
    return ChunkBuilder::File({{"OBJD", 128, objd.ToArray()},
                               {"STR#", 129, Base::Bytes(100, 1)},
                               {"BHAV", 130, Base::Bytes(5000, 2)},
                               {"SPR2", 131, Base::Bytes(10, 3)},
                               {"BCON", 132, {}}});
}

struct Entry {
    std::uint32_t Guid;
    std::string Source;
    std::vector<std::uint16_t> Fields;
    std::vector<std::pair<std::string, Base::Bytes>> Chunks;
    bool operator==(const Entry&) const = default;
};

std::vector<Entry> Scan(const std::string& game) {
    const auto registry = ObjectRegistry::Scan(game);
    std::vector<Entry> result;
    for (const auto& entry : registry->Entries()) {
        Entry e{entry->Guid(), entry->Source, entry->Definition.Fields(), {}};
        for (const auto& chunk : entry->File->Chunks())
            e.Chunks.emplace_back(chunk.ToString() + " " + std::to_string(chunk.Offset) + " " + std::string(chunk.Label),
                                  chunk.Data().ToArray());
        result.push_back(std::move(e));
    }
    return result;
}

}  // namespace

TEST_SUITE("ObjectIndexTests") {
    TEST_CASE("IndexGivesTheScannedRegistryAndAStaleOneIsIgnored") {
        const TempDirectory folder("object-index");
        std::filesystem::create_directories(folder.Path / "GameData" / "Objects");
        const auto far = folder.File("GameData/Objects/Objects.far");
        auto bytes = Far("Chair.iff", ObjectIff(0x12345678));
        Base::WriteAllBytes(far, bytes);

        const auto scanned = Scan(folder.Path.string());
        REQUIRE(scanned.size() == 1);
        CHECK(scanned[0].Guid == 0x12345678);
        Base::WriteAllBytes(far + ".idx", ObjectRegistry::ArchiveIndex(far));
        CHECK(Scan(folder.Path.string()) == scanned);

        // The same length with another GUID in the OBJD: only a scan sees it, so the index is what is being read.
        Base::WriteAllBytes(far, Far("Chair.iff", ObjectIff(0x0BADCAFE)));
        CHECK(Scan(folder.Path.string()) == scanned);
        // Another length: the index is not about this file.
        bytes = Far("Chair2.iff", ObjectIff(0x0BADCAFE));
        Base::WriteAllBytes(far, bytes);
        const auto rescanned = Scan(folder.Path.string());
        REQUIRE(rescanned.size() == 1);
        CHECK(rescanned[0].Guid == 0x0BADCAFE);
        // A cut-off index.
        Base::WriteAllBytes(far + ".idx", Base::Bytes{'S', 'I', 'D', 'X', 1});
        CHECK(Scan(folder.Path.string()) == rescanned);
    }
}
