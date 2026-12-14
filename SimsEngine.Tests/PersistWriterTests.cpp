#include <doctest.h>

#include <climits>
#include <memory>

#include "ChunkBuilder.hpp"
#include "SimsEngine/Formats/PersistStream.hpp"
#include "SimsEngine/Formats/PersistWriter.hpp"
#include "TestSupport.hpp"

using namespace SimsEngine::Formats;
using namespace SimsEngine::Tests;

namespace {
PersistReader Reader(const Base::Bytes& body) {
    const IffFile file(ChunkBuilder::File({{"PST1", 1, body}}), "persist.iff");
    return PersistReader(file, *file.Find(ResourceType::Parse("PST1"), 1));
}
}  // namespace

TEST_SUITE("PersistWriterTests") {
    TEST_CASE("UnswappedUncodedValuesRoundTrip") {
        auto writer = PersistWriter::Start(false, 0x3e, "Mjbo");
        writer.WriteCodingFlag(false);
        writer.Int16(-2);
        writer.Int32(0x12345678);
        writer.String("Hi");

        auto reader = Reader(writer.ToArray());

        CHECK(reader.Version() == 0x3e);
        reader.ReadCodingFlag();
        CHECK_FALSE(reader.FieldCoded());
        CHECK(reader.Int16() == -2);
        CHECK(reader.Int32() == 0x12345678);
        CHECK(reader.String() == "Hi");
    }

    TEST_CASE("SwappedValuesAreBigEndian") {
        auto writer = PersistWriter::Start(true, 0x3e, "Mjbo");
        writer.WriteCodingFlag(false);
        writer.Int16(0x1234);
        writer.Int32(0x01020304);

        const auto bytes = writer.ToArray();
        CHECK(Base::Bytes(bytes.begin() + 13, bytes.begin() + 15) == B({0x12, 0x34}));
        CHECK(Base::Bytes(bytes.begin() + 15, bytes.begin() + 19) == B({1, 2, 3, 4}));
        auto reader = Reader(bytes);
        reader.ReadCodingFlag();
        CHECK(reader.Int16() == 0x1234);
        CHECK(reader.Int32() == 0x01020304);
    }

    TEST_CASE("CodedValuesRoundTripAtEveryWidth") {
        const std::int16_t shorts[] = {0, 1, -1, 31, 127, -128, 128, -129, 32767, -32768};
        const std::int32_t ints[] = {0, 1, 100000, -1, 0x7fffff, 0x800000, INT_MIN, INT_MAX};
        const std::uint8_t bytes[] = {0, 1, 63, 64, 200, 255};

        auto writer = PersistWriter::Start(false, 0x3e, "Mjbo");
        writer.WriteCodingFlag(true);
        for (const auto value : shorts) writer.Int16(value);
        for (const auto value : ints) writer.Int32(value);
        for (const auto value : bytes) writer.Byte(value);
        writer.Single(1.5f);
        writer.Bool(true);
        writer.String("Hi");

        auto reader = Reader(writer.ToArray());
        reader.ReadCodingFlag();

        CHECK(reader.FieldCoded());
        for (const auto value : shorts) CHECK(reader.Int16() == value);
        for (const auto value : ints) CHECK(reader.Int32() == value);
        for (const auto value : bytes) CHECK(reader.Byte() == value);
        CHECK(reader.Single() == 1.5f);
        CHECK(reader.Bool());
        CHECK(reader.String() == "Hi");
    }

    TEST_CASE("BlocksStoreTheOffsetToTheNextBlock") {
        auto writer = PersistWriter::Start(false, 0x3e, "Mjbo");
        writer.WriteCodingFlag(false);
        writer.BeginBlock();
        writer.Int32(5);
        writer.EndBlock();
        writer.BeginBlock();
        writer.Int32(6);
        writer.EndBlock();

        auto reader = Reader(writer.ToArray());
        reader.ReadCodingFlag();
        reader.BeginBlock();
        const auto firstEnd = reader.BlockEnd();
        CHECK(reader.Int32() == 5);
        reader.EndBlock();
        CHECK(reader.Position() == firstEnd);
        reader.BeginBlock();
        CHECK(reader.Int32() == 6);
        reader.EndBlock();
    }

    TEST_CASE("CodedValuesRoundTripInsideBlocks") {
        auto writer = PersistWriter::Start(false, 0x3e, "Mjbo");
        writer.WriteCodingFlag(true);
        writer.BeginBlock();
        writer.Int16(1234);
        writer.EndBlock();
        writer.BeginBlock();
        writer.Int16(-1234);
        writer.EndBlock();

        auto reader = Reader(writer.ToArray());
        reader.ReadCodingFlag();
        reader.BeginBlock();
        CHECK(reader.Int16() == 1234);
        reader.EndBlock();
        reader.BeginBlock();
        CHECK(reader.Int16() == -1234);
        reader.EndBlock();
    }
}
